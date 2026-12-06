#include <arpa/inet.h>
#include <atomic>
#include <charconv>
#include <cerrno>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <list>
#include <memory>
#include <new>
#include <string_view>
#include <system_error>
#include <utility>

#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include "../include/mem/arena.hpp"
#include "../include/net/server.hpp"

namespace srvr {
namespace {

constexpr std::size_t kRequestCapacity = 8192;
constexpr std::size_t kArenaCapacity = 12288;
constexpr std::size_t kResponseCapacity = 512;

class UniqueFd final {
 public:
  explicit UniqueFd(int fd = -1) noexcept : fd_(fd) {}
  ~UniqueFd() { reset(); }

  UniqueFd(const UniqueFd&) = delete;
  UniqueFd& operator=(const UniqueFd&) = delete;

  UniqueFd(UniqueFd&& other) noexcept : fd_(other.release()) {}
  UniqueFd& operator=(UniqueFd&& other) noexcept {
    if (this != &other) {
      reset(other.release());
    }
    return *this;
  }

  int get() const noexcept { return fd_; }
  int release() noexcept {
    const int fd = fd_;
    fd_ = -1;
    return fd;
  }

  void reset(int fd = -1) noexcept {
    if (fd_ >= 0) {
      const int saved_errno = errno;
      close(fd_);
      errno = saved_errno;
    }
    fd_ = fd;
  }

 private:
  int fd_;
};

struct ServerConfig {
  int port = kDefaultPort;
};

struct FileCloser {
  void operator()(FILE* file) const noexcept {
    if (file != nullptr) {
      const int saved_errno = errno;
      std::fclose(file);
      errno = saved_errno;
    }
  }
};

bool parse_config_value(std::string_view text, long minimum, long maximum,
                        long& value) {
  while (!text.empty() &&
         std::isspace(static_cast<unsigned char>(text.front())) != 0) {
    text.remove_prefix(1);
  }
  if (!text.empty() && text.front() == '+') {
    text.remove_prefix(1);
  }
  long parsed = 0;
  const auto result =
      std::from_chars(text.data(), text.data() + text.size(), parsed, 10);
  if (text.empty() || result.ec != std::errc{} ||
      result.ptr != text.data() + text.size() || parsed < minimum ||
      parsed > maximum) {
    return false;
  }
  value = parsed;
  return true;
}

int load_server_config(const char* path, ServerConfig& config) {
  if (path == nullptr) {
    errno = EINVAL;
    return -1;
  }
  config.port = kDefaultPort;
  std::unique_ptr<FILE, FileCloser> file(std::fopen(path, "r"));
  if (!file) {
    return errno == ENOENT ? 0 : -1;
  }

  char buffer[256];
  while (std::fgets(buffer, sizeof(buffer), file.get()) != nullptr) {
    std::string_view line(buffer);
    if (!line.empty() && line.back() == '\n') {
      line.remove_suffix(1);
    }
    if (line.empty() || line.front() == '#') {
      continue;
    }
    const std::size_t equals = line.find('=');
    if (equals == std::string_view::npos) {
      continue;
    }
    if (line.substr(0, equals) == "port") {
      long value = 0;
      if (!parse_config_value(line.substr(equals + 1), 1, 65535, value)) {
        errno = EINVAL;
        return -1;
      }
      config.port = static_cast<int>(value);
    }
  }
  if (std::ferror(file.get()) != 0) {
    return -1;
  }
  return std::fclose(file.release()) == 0 ? 0 : -1;
}

int server_listen(const ServerConfig& config) {
  UniqueFd fd(socket(AF_INET, SOCK_STREAM, 0));
  if (fd.get() == -1) {
    return -1;
  }
  const int flags = fcntl(fd.get(), F_GETFL, 0);
  if (flags == -1 || fcntl(fd.get(), F_SETFL, flags | O_NONBLOCK) == -1) {
    return -1;
  }
  int enabled = 1;
  if (setsockopt(fd.get(), SOL_SOCKET, SO_REUSEADDR, &enabled,
                 sizeof(enabled)) == -1) {
    return -1;
  }
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  address.sin_port = htons(static_cast<std::uint16_t>(config.port));
  if (bind(fd.get(), reinterpret_cast<sockaddr*>(&address), sizeof(address)) ==
          -1 ||
      listen(fd.get(), SOMAXCONN) == -1) {
    return -1;
  }
  return fd.release();
}

enum class ConnectionState {
  Reading,
  Writing,
  Closing,
};

class Connection final {
 public:
  explicit Connection(UniqueFd fd) noexcept : fd_(std::move(fd)) {}
  Connection(const Connection&) = delete;
  Connection& operator=(const Connection&) = delete;
  Connection(Connection&&) = delete;
  Connection& operator=(Connection&&) = delete;

  bool initialize() {
    if (!arena_.create(kArenaCapacity)) {
      return false;
    }
    request_ = static_cast<char*>(arena_.allocate(kRequestCapacity));
    return request_ != nullptr;
  }

  int fd() const noexcept { return fd_.get(); }

  UniqueFd fd_;
  Arena arena_;
  char* request_ = nullptr;
  std::size_t request_size_ = 0;
  char* response_ = nullptr;
  std::size_t response_size_ = 0;
  std::size_t response_sent_ = 0;
  ConnectionState state_ = ConnectionState::Reading;
};

bool request_is_complete(std::string_view request) {
  return request.find("\r\n\r\n") != std::string_view::npos;
}

int route_request(std::string_view request) {
  const std::size_t line_end = request.find("\r\n");
  if (line_end == std::string_view::npos) {
    return -1;
  }
  const std::string_view request_line = request.substr(0, line_end);
  const std::size_t first_space = request_line.find(' ');
  if (first_space == std::string_view::npos || first_space == 0) {
    return -1;
  }
  const std::size_t second_space = request_line.find(' ', first_space + 1);
  if (second_space == std::string_view::npos ||
      second_space == first_space + 1) {
    return -1;
  }
  return request_line.substr(0, first_space) == "GET" &&
                 request_line.substr(first_space + 1,
                                     second_space - first_space - 1) ==
                     "/health"
             ? 200
             : 404;
}

int prepare_response(Connection& connection) {
  int status = route_request(
      std::string_view(connection.request_, connection.request_size_));
  if (status == -1) {
    status = 400;
  }
  const char* reason =
      status == 200 ? "OK" : (status == 404 ? "Not Found" : "Bad Request");
  const char* body = status == 200
                         ? "{\"status\":\"ok\",\"message\":\"pong\"}"
                         : "{\"status\":\"not_found\"}";
  connection.response_ =
      static_cast<char*>(connection.arena_.allocate(kResponseCapacity));
  if (connection.response_ == nullptr) {
    return -1;
  }
  const int formatted =
      std::snprintf(connection.response_, kResponseCapacity,
                    "HTTP/1.1 %d %s\r\n"
                    "Content-Type: application/json\r\n"
                    "Content-Length: %zu\r\n"
                    "Connection: close\r\n\r\n%s",
                    status, reason, std::strlen(body), body);
  if (formatted < 0 ||
      static_cast<std::size_t>(formatted) >= kResponseCapacity) {
    return -1;
  }
  connection.response_size_ = static_cast<std::size_t>(formatted);
  connection.response_sent_ = 0;
  connection.state_ = ConnectionState::Writing;
  return 0;
}

int set_nonblocking(int fd) {
  const int flags = fcntl(fd, F_GETFL, 0);
  return flags == -1 ? -1 : fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

}  // namespace

struct Server::Impl final {
  int initialize(const char* config_path) {
    if (initialized_) {
      errno = EALREADY;
      return -1;
    }
    if (config_path == nullptr) {
      errno = EINVAL;
      return -1;
    }
    ServerConfig config;
    if (load_server_config(config_path, config) == -1) {
      return -1;
    }
    server_fd_.reset(server_listen(config));
    if (server_fd_.get() == -1) {
      return -1;
    }

    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    signal_fd_.reset(
        signalfd(-1, &signals, SFD_NONBLOCK | SFD_CLOEXEC));
    if (signal_fd_.get() == -1) {
      return -1;
    }
    stop_fd_.reset(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC));
    if (stop_fd_.get() == -1) {
      return -1;
    }
    initialized_ = true;
    return 0;
  }

  int run() {
    if (!initialized_) {
      errno = EINVAL;
      return -1;
    }
    bool expected = false;
    if (!running_.compare_exchange_strong(expected, true)) {
      errno = EALREADY;
      return -1;
    }
    const int result = run_epoll();
    running_.store(false);
    return result;
  }

  void stop() noexcept {
    if (running_.exchange(false) && stop_fd_.get() >= 0) {
      const std::uint64_t value = 1;
      const ssize_t result = write(stop_fd_.get(), &value, sizeof(value));
      (void)result;
    }
  }

 private:
  int run_epoll() {
    epoll_fd_.reset(epoll_create1(EPOLL_CLOEXEC));
    if (epoll_fd_.get() == -1) {
      return -1;
    }

    epoll_event listener_event{};
    listener_event.events = EPOLLIN | EPOLLET;
    listener_event.data.ptr = &server_fd_;
    epoll_event signal_event{};
    signal_event.events = EPOLLIN;
    signal_event.data.ptr = &signal_fd_;
    epoll_event stop_event{};
    stop_event.events = EPOLLIN;
    stop_event.data.ptr = &stop_fd_;
    if (epoll_ctl(epoll_fd_.get(), EPOLL_CTL_ADD, server_fd_.get(),
                  &listener_event) == -1 ||
        epoll_ctl(epoll_fd_.get(), EPOLL_CTL_ADD, signal_fd_.get(),
                  &signal_event) == -1 ||
        epoll_ctl(epoll_fd_.get(), EPOLL_CTL_ADD, stop_fd_.get(),
                  &stop_event) == -1) {
      epoll_fd_.reset();
      return -1;
    }

    int result = 0;
    epoll_event events[64];
    while (running_.load()) {
      const int count =
          epoll_wait(epoll_fd_.get(), events, 64, -1);
      if (count < 0) {
        if (errno == EINTR) {
          continue;
        }
        result = -1;
        break;
      }
      for (int index = 0; index < count; ++index) {
        void* data = events[index].data.ptr;
        const std::uint32_t ready = events[index].events;
        if (data == &server_fd_) {
          if (accept_connections() == -1) {
            result = -1;
            stop();
          }
          continue;
        }
        if (data == &signal_fd_) {
          signalfd_siginfo signal_info{};
          while (read(signal_fd_.get(), &signal_info, sizeof(signal_info)) >
                 0) {
          }
          stop();
          continue;
        }
        if (data == &stop_fd_) {
          std::uint64_t stop_value = 0;
          while (read(stop_fd_.get(), &stop_value, sizeof(stop_value)) > 0) {
          }
          continue;
        }

        auto* connection = static_cast<Connection*>(data);
        if ((ready & (EPOLLERR | EPOLLHUP)) != 0) {
          connection->state_ = ConnectionState::Closing;
        }
        const bool was_reading =
            connection->state_ == ConnectionState::Reading;
        if (was_reading && (ready & (EPOLLIN | EPOLLRDHUP)) != 0) {
          read_connection(*connection);
        }
        if (connection->state_ == ConnectionState::Writing &&
            (ready & EPOLLOUT) != 0) {
          const int sent = write_connection(*connection);
          if (sent != 0) {
            connection->state_ = ConnectionState::Closing;
          }
        }
        if (was_reading && connection->state_ == ConnectionState::Writing) {
          epoll_event write_event{};
          write_event.events = EPOLLOUT | EPOLLET | EPOLLRDHUP;
          write_event.data.ptr = connection;
          if (epoll_ctl(epoll_fd_.get(), EPOLL_CTL_MOD, connection->fd(),
                        &write_event) == -1) {
            connection->state_ = ConnectionState::Closing;
          }
        }
        if (connection->state_ == ConnectionState::Closing) {
          close_connection(*connection);
        }
        if (!running_.load()) {
          break;
        }
      }
    }
    connections_.clear();
    epoll_fd_.reset();
    return result;
  }

  int accept_connections() {
    for (;;) {
      sockaddr_in address{};
      socklen_t address_size = sizeof(address);
      UniqueFd client_fd(
          accept(server_fd_.get(), reinterpret_cast<sockaddr*>(&address),
                 &address_size));
      if (client_fd.get() < 0) {
        if (errno == EINTR) {
          continue;
        }
        return errno == EAGAIN || errno == EWOULDBLOCK ? 0 : -1;
      }
      if (set_nonblocking(client_fd.get()) == -1) {
        continue;
      }

      connections_.emplace_back(std::move(client_fd));
      Connection& connection = connections_.back();
      if (!connection.initialize()) {
        connections_.pop_back();
        continue;
      }
      epoll_event event{};
      event.events = EPOLLIN | EPOLLET | EPOLLRDHUP;
      event.data.ptr = &connection;
      if (epoll_ctl(epoll_fd_.get(), EPOLL_CTL_ADD, connection.fd(), &event) ==
          -1) {
        close_connection(connection);
      }
    }
  }

  void read_connection(Connection& connection) {
    for (;;) {
      const std::size_t available =
          kRequestCapacity - 1 - connection.request_size_;
      if (available == 0) {
        connection.state_ = ConnectionState::Closing;
        return;
      }
      const ssize_t received =
          recv(connection.fd(),
               connection.request_ + connection.request_size_, available, 0);
      if (received < 0) {
        if (errno == EINTR) {
          continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
          return;
        }
        connection.state_ = ConnectionState::Closing;
        return;
      }
      if (received == 0) {
        connection.state_ = ConnectionState::Closing;
        return;
      }
      connection.request_size_ += static_cast<std::size_t>(received);
      if (request_is_complete(std::string_view(connection.request_,
                                               connection.request_size_))) {
        if (prepare_response(connection) == -1) {
          connection.state_ = ConnectionState::Closing;
        }
        return;
      }
    }
  }

  int write_connection(Connection& connection) {
    while (connection.response_sent_ < connection.response_size_) {
      const ssize_t sent =
          send(connection.fd(),
               connection.response_ + connection.response_sent_,
               connection.response_size_ - connection.response_sent_,
               MSG_NOSIGNAL);
      if (sent < 0) {
        if (errno == EINTR) {
          continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
          return 0;
        }
        return -1;
      }
      if (sent == 0) {
        return -1;
      }
      connection.response_sent_ += static_cast<std::size_t>(sent);
    }
    connection.arena_.reset();
    return 1;
  }

  void close_connection(Connection& connection) {
    if (epoll_fd_.get() >= 0) {
      epoll_ctl(epoll_fd_.get(), EPOLL_CTL_DEL, connection.fd(), nullptr);
    }
    for (auto iterator = connections_.begin(); iterator != connections_.end();
         ++iterator) {
      if (&*iterator == &connection) {
        connections_.erase(iterator);
        return;
      }
    }
  }

  UniqueFd server_fd_;
  UniqueFd epoll_fd_;
  UniqueFd signal_fd_;
  UniqueFd stop_fd_;
  std::atomic_bool running_{false};
  bool initialized_ = false;
  std::list<Connection> connections_;
};

Server::Server() noexcept : impl_(new (std::nothrow) Impl) {}

Server::~Server() = default;

int Server::initialize(const char* config_path) {
  if (!impl_) {
    errno = ENOMEM;
    return -1;
  }
  return impl_->initialize(config_path);
}

int Server::run() {
  if (!impl_) {
    errno = ENOMEM;
    return -1;
  }
  return impl_->run();
}

void Server::stop() noexcept {
  if (impl_) {
    impl_->stop();
  }
}

}  // namespace srvr
