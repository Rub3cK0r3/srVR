#include <arpa/inet.h>
#include <cerrno>
#include <new>

#include <netinet/in.h>
#include <signal.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "../include/http/http.hpp"
#include "../include/mem/pool.hpp"
#include "../include/net/config.hpp"
#include "../include/net/fd.hpp"
#include "../include/net/server.hpp"

namespace srvr {
namespace {

constexpr size request_capacity = 8192;
constexpr size response_capacity = 512;
constexpr u32 max_connections = 1024;
constexpr u64 connection_timeout_ms = 10000;
constexpr int poll_timeout_ms = 1000;
constexpr u32 listener_index = ~u32(0);
constexpr u32 signal_index = listener_index - 1;
constexpr u32 stop_index = listener_index - 2;

u64 event_data(u32 idx, u32 generation) noexcept {
  return (static_cast<u64>(generation) << 32) | idx;
}

bool monotonic_ms(u64* ms) noexcept {
  if (ms == nullptr) {
    errno = EINVAL;
    return false;
  }
  timespec now{};
  if (::clock_gettime(CLOCK_MONOTONIC, &now) == -1) {
    return false;
  }
  const u64 sec = static_cast<u64>(now.tv_sec);
  const u64 msec = static_cast<u64>(now.tv_nsec / 1000000);
  if (sec > (~u64(0) - msec) / 1000) {
    errno = EOVERFLOW;
    return false;
  }
  *ms = sec * 1000 + msec;
  return true;
}

int srvr_listen(const server_config* config) noexcept {
  fd sock(::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
  if (sock.get() < 0) {
    return -1;
  }

  int enabled = 1;
  if (::setsockopt(sock.get(), SOL_SOCKET, SO_REUSEADDR, &enabled,
                   sizeof(enabled)) == -1) {
    return -1;
  }

  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = ::htonl(INADDR_ANY);
  address.sin_port = ::htons(static_cast<unsigned short>(config->port));
  if (::bind(sock.get(), reinterpret_cast<sockaddr*>(&address),
             sizeof(address)) == -1 ||
      ::listen(sock.get(), SOMAXCONN) == -1) {
    return -1;
  }
  return sock.release();
}

}  // namespace

struct Server::Impl {
  Impl() noexcept : initialized(false), pool{} {
    pool_init(&pool);
  }

  ~Impl() noexcept {
    pool_destroy(&pool);
  }

  int initialize(const char* config_path) noexcept {
    if (initialized) {
      errno = EALREADY;
      return -1;
    }
    server_config config{.port = kDefaultPort};
    if (load_config(config_path, &config) == -1) {
      return -1;
    }

    fd listener(srvr_listen(&config));
    if (listener.get() < 0) {
      return -1;
    }

    sigset_t signals{};
    ::sigemptyset(&signals);
    ::sigaddset(&signals, SIGINT);
    ::sigaddset(&signals, SIGTERM);
    fd signal(::signalfd(-1, &signals, SFD_NONBLOCK | SFD_CLOEXEC));
    if (signal.get() < 0) {
      return -1;
    }

    fd stop(::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC));
    if (stop.get() < 0) {
      return -1;
    }

    if (!pool_create(&pool, max_connections, request_capacity,
                     response_capacity)) {
      return -1;
    }

    server_fd.reset(listener.release());
    signal_fd.reset(signal.release());
    stop_fd.reset(stop.release());
    initialized = true;
    return 0;
  }

  int run() noexcept {
    if (!initialized) {
      errno = EINVAL;
      return -1;
    }

    epoll_fd.reset(::epoll_create1(EPOLL_CLOEXEC));
    if (epoll_fd.get() < 0) {
      return -1;
    }

    epoll_event listener_event{};
    listener_event.events = EPOLLIN | EPOLLET;
    listener_event.data.u64 = event_data(listener_index, 0);
    epoll_event signal_event{};
    signal_event.events = EPOLLIN;
    signal_event.data.u64 = event_data(signal_index, 0);
    epoll_event stop_event{};
    stop_event.events = EPOLLIN;
    stop_event.data.u64 = event_data(stop_index, 0);

    if (::epoll_ctl(epoll_fd.get(), EPOLL_CTL_ADD, server_fd.get(),
                    &listener_event) == -1 ||
        ::epoll_ctl(epoll_fd.get(), EPOLL_CTL_ADD, signal_fd.get(),
                    &signal_event) == -1 ||
        ::epoll_ctl(epoll_fd.get(), EPOLL_CTL_ADD, stop_fd.get(),
                    &stop_event) == -1) {
      epoll_fd.reset();
      return -1;
    }

    bool keep_running = true;
    int result = 0;
    epoll_event events[64];
    while (keep_running) {
      const int count =
          ::epoll_wait(epoll_fd.get(), events, 64, poll_timeout_ms);
      if (count < 0) {
        if (errno == EINTR) {
          continue;
        }
        result = -1;
        break;
      }

      for (int index = 0; index < count && keep_running; ++index) {
        const u64 data = events[index].data.u64;
        const u32 special = static_cast<u32>(data);
        const u32 ready = events[index].events;

        if (data == event_data(listener_index, 0)) {
          if (accept_connections() == -1) {
            result = -1;
            keep_running = false;
          }
          continue;
        }
        if (data == event_data(signal_index, 0)) {
          signalfd_siginfo signal_info{};
          while (::read(signal_fd.get(), &signal_info, sizeof(signal_info)) > 0) {}
          keep_running = false;
          continue;
        }
        if (data == event_data(stop_index, 0)) {
          u64 stop_value = 0;
          while (::read(stop_fd.get(), &stop_value, sizeof(stop_value)) > 0) {}
          keep_running = false;
          continue;
        }

        const u32 generation = static_cast<u32>(data >> 32);
        if (!pool_is_valid(&pool, special, generation)) {
          continue;
        }
        handle_connection_event(special, &pool.slots[special], ready);
      }

      u64 now = 0;
      if (!monotonic_ms(&now)) {
        result = -1;
        keep_running = false;
      } else {
        expire_inactive_connections(now);
      }
    }

    close_connections();
    epoll_fd.reset();
    return result;
  }

  void handle_connection_event(u32 idx, connection_slot* slot,
                               u32 events) noexcept {
    const bool hangup = (events & EPOLLHUP) != 0;
    if ((events & EPOLLERR) != 0) {
      slot->state = connection_state::closing;
    }

    if (slot->state == connection_state::reading &&
        (events & (EPOLLIN | EPOLLRDHUP | EPOLLHUP)) != 0) {
      read_connection(slot);
    }
    if (slot->state == connection_state::writing &&
        ((events & EPOLLOUT) != 0 || hangup)) {
      const int result = write_connection(slot);
      if (result != 0 || hangup) {
        slot->state = connection_state::closing;
      }
    }
    if (hangup && slot->state == connection_state::reading) {
      slot->state = connection_state::closing;
    }

    if (slot->state == connection_state::closing) {
      close_connection(idx, slot);
    } else if (slot->state == connection_state::writing) {
      watch_writable(idx, slot);
    }
  }

  void watch_writable(u32 idx, connection_slot* slot) noexcept {
    epoll_event event{};
    event.events = EPOLLOUT | EPOLLET | EPOLLRDHUP;
    event.data.u64 = event_data(idx, slot->generation);
    if (::epoll_ctl(epoll_fd.get(), EPOLL_CTL_MOD, slot->fd, &event) == -1) {
      close_connection(idx, slot);
    }
  }

  void close_connections() noexcept {
    for (u32 idx = 0; idx < pool.capacity; ++idx) {
      connection_slot* slot = &pool.slots[idx];
      if (slot->fd >= 0) {
        close_connection(idx, slot);
      }
    }
  }

  void expire_inactive_connections(u64 now) noexcept {
    for (u32 idx = 0; idx < pool.capacity; ++idx) {
      connection_slot* slot = &pool.slots[idx];
      if (slot->fd >= 0 && slot->state != connection_state::closing &&
          now >= slot->last_activity_ms &&
          now - slot->last_activity_ms >= connection_timeout_ms) {
        close_connection(idx, slot);
      }
    }
  }

  void stop() noexcept {
    if (stop_fd.get() < 0) {
      return;
    }

    const u64 value = 1;
    ssize written = 0;
    do {
      written = ::write(stop_fd.get(), &value, sizeof(value));
    } while (written < 0 && errno == EINTR);
    if (written < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
      return;
    }
  }

  int accept_connections() noexcept {
    for (;;) {
      sockaddr_in address{};
      socklen_t address_size = sizeof(address);
      fd accepted(::accept4(server_fd.get(),
                            reinterpret_cast<sockaddr*>(&address),
                            &address_size, SOCK_NONBLOCK | SOCK_CLOEXEC));
      if (accepted.get() < 0) {
        if (errno == EINTR) {
          continue;
        }
        return errno == EAGAIN || errno == EWOULDBLOCK ? 0 : -1;
      }
      u64 accepted_at = 0;
      if (!monotonic_ms(&accepted_at)) {
        return -1;
      }

      u32 index = 0;
      if (!pool_acquire(&pool, accepted.get(), &index)) {
        continue;
      }
      accepted.release();
      connection_slot* slot = &pool.slots[index];
      slot->last_activity_ms = accepted_at;

      epoll_event event{};
      event.events = EPOLLIN | EPOLLET | EPOLLRDHUP;
      event.data.u64 = event_data(index, slot->generation);
      if (::epoll_ctl(epoll_fd.get(), EPOLL_CTL_ADD, slot->fd, &event) == -1) {
        close_connection(index, slot);
      }
    }
  }

  void read_connection(connection_slot* slot) noexcept {
    for (;;) {
      const size available = slot->request.capacity - slot->request.length;
      if (available == 0) {
        slot->state = connection_state::closing;
        return;
      }

      const ssize received = ::recv(
          slot->fd, slot->request.data + slot->request.length,
          available, 0);
      if (received < 0) {
        if (errno == EINTR) {
          continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
          return;
        }
        slot->state = connection_state::closing;
        return;
      }
      if (received == 0) {
        slot->state = connection_state::closing;
        return;
      }

      slot->request.length += static_cast<size>(received);

      if (!monotonic_ms(&slot->last_activity_ms)) {
        slot->state = connection_state::closing;
        return;
      }
      if (request_complete(&slot->request)) {
        if (!prepare_response(&slot->request, &slot->response)) {
          slot->state = connection_state::closing;
        } else {
          slot->response_sent = 0;
          slot->state = connection_state::writing;
        }
        return;
      }
    }
  }

  int write_connection(connection_slot* slot) noexcept {
    while (slot->response_sent < slot->response.length) {
      const size remaining = slot->response.length - slot->response_sent;
      const ssize sent = ::send(
          slot->fd, slot->response.data + slot->response_sent,
          remaining, MSG_NOSIGNAL);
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
      slot->response_sent += static_cast<size>(sent);
      if (!monotonic_ms(&slot->last_activity_ms)) {
        return -1;
      }
    }
    return 1;
  }

  void close_connection(u32 index, connection_slot* slot) noexcept {
    const int fd = slot->fd;
    if (epoll_fd.get() >= 0) {
      ::epoll_ctl(epoll_fd.get(), EPOLL_CTL_DEL, fd, nullptr);
    }
    pool_release(&pool, index);
    srvr::fd owner(fd);
  }

  fd server_fd;
  fd epoll_fd;
  fd signal_fd;
  fd stop_fd;
  bool initialized;
  connection_pool pool;
};

Server::Server() noexcept : impl_(nullptr) {
  impl_ = new (std::nothrow) Impl;
}

Server::~Server() { delete impl_; }

int Server::initialize(const char* config_path) {
  if (impl_ == nullptr) {
    errno = ENOMEM;
    return -1;
  }
  return impl_->initialize(config_path);
}

int Server::run() {
  if (impl_ == nullptr) {
    errno = ENOMEM;
    return -1;
  }
  return impl_->run();
}

void Server::stop() noexcept {
  if (impl_ != nullptr) {
    impl_->stop();
  }
}

}  // namespace srvr
