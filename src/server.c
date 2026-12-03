#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/epoll.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include "../include/mem/arena.h"
#include "../include/net/server.h"

#define SRVR_REQUEST_CAPACITY 8192
#define SRVR_ARENA_CAPACITY 12288
#define SRVR_RESPONSE_CAPACITY 512

typedef struct srvr_connection_s {
  int fd;
  Arena arena;
  char *request;
  size_t request_size;
  char *response;
  size_t response_size;
  size_t response_sent;
  int state;
  struct srvr_connection_s *next;
} srvr_connection;

enum {
  CONNECTION_READING,
  CONNECTION_WRITING,
  CONNECTION_CLOSING
};

static int parse_config_value(const char *text, long min, long max, long *value) {
  char *end = nullptr;
  errno = 0;
  long parsed = strtol(text, &end, 10);
  if (errno != 0 || end == text || *end != '\0' || parsed < min || parsed > max) {
    return -1;
  }
  *value = parsed;
  return 0;
}

int load_server_config(const char *path, server_config_srvr *cfg) {
  if (path == nullptr || cfg == nullptr) {
    errno = EINVAL;
    return -1;
  }
  cfg->port = SRVR_DEFAULT_PORT;
  FILE *file = fopen(path, "r");
  if (file == nullptr) {
    return errno == ENOENT ? 0 : -1;
  }
  char line[256];
  while (fgets(line, sizeof(line), file) != nullptr) {
    char *newline = strchr(line, '\n');
    if (newline != nullptr) {
      *newline = '\0';
    }
    if (line[0] == '#' || line[0] == '\0') {
      continue;
    }
    char *equals = strchr(line, '=');
    if (equals == nullptr) {
      continue;
    }
    *equals = '\0';
    long value;
    if (strcmp(line, "port") == 0) {
      if (parse_config_value(equals + 1, 1, 65535, &value) == -1) {
        fclose(file);
        errno = EINVAL;
        return -1;
      }
      cfg->port = (int)value;
    }
  }
  if (ferror(file)) {
    fclose(file);
    return -1;
  }
  return fclose(file) == 0 ? 0 : -1;
}

static int server_listen(const server_config_srvr *cfg) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd == -1) {
    return -1;
  }
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags == -1 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1) {
    close(fd);
    return -1;
  }
  int enabled = 1;
  if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enabled, sizeof(enabled)) == -1) {
    close(fd);
    return -1;
  }
  struct sockaddr_in address;
  memset(&address, 0, sizeof(address));
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  address.sin_port = htons((uint16_t)cfg->port);
  if (bind(fd, (struct sockaddr *)&address, sizeof(address)) == -1 ||
      listen(fd, SOMAXCONN) == -1) {
    int saved_errno = errno;
    close(fd);
    errno = saved_errno;
    return -1;
  }
  return fd;
}

static int request_is_complete(const char *buffer, size_t length) {
  if (length < 4) {
    return 0;
  }
  for (size_t index = 0; index <= length - 4; ++index) {
    if (memcmp(buffer + index, "\r\n\r\n", 4) == 0) {
      return 1;
    }
  }
  return 0;
}

static int route_request(const char *request, size_t request_size) {
  const char *line_end = nullptr;
  for (size_t index = 0; index + 1 < request_size; ++index) {
    if (request[index] == '\r' && request[index + 1] == '\n') {
      line_end = request + index;
      break;
    }
  }
  if (line_end == nullptr) {
    return -1;
  }
  const char *first_space = memchr(request, ' ', (size_t)(line_end - request));
  if (first_space == nullptr || first_space == request) {
    return -1;
  }
  const char *second_space = memchr(first_space + 1, ' ',
                                    (size_t)(line_end - first_space - 1));
  if (second_space == nullptr || second_space == first_space + 1) {
    return -1;
  }
  size_t method_size = (size_t)(first_space - request);
  size_t path_size = (size_t)(second_space - first_space - 1);
  return method_size == 3 && memcmp(request, "GET", 3) == 0 &&
                 path_size == 7 && memcmp(first_space + 1, "/health", 7) == 0
             ? 200
             : 404;
}

static int prepare_response(srvr_connection *connection) {
  int route_status = route_request(connection->request, connection->request_size);
  if (route_status == -1) {
    route_status = 400;
  }
  const char *reason = route_status == 200 ? "OK" :
                       route_status == 404 ? "Not Found" : "Bad Request";
  const char *body = route_status == 200
                         ? "{\"status\":\"ok\",\"message\":\"pong\"}"
                         : "{\"status\":\"not_found\"}";
  size_t body_size = strlen(body);
  connection->response = arena_alloc(&connection->arena, SRVR_RESPONSE_CAPACITY);
  if (connection->response == nullptr) {
    return -1;
  }
  int formatted = snprintf(connection->response, SRVR_RESPONSE_CAPACITY,
                           "HTTP/1.1 %d %s\r\n"
                           "Content-Type: application/json\r\n"
                           "Content-Length: %zu\r\n"
                           "Connection: close\r\n\r\n%s",
                           route_status, reason, body_size, body);
  if (formatted < 0 || (size_t)formatted >= SRVR_RESPONSE_CAPACITY) {
    return -1;
  }
  connection->response_size = (size_t)formatted;
  connection->response_sent = 0;
  connection->state = CONNECTION_WRITING;
  return 0;
}

static srvr_connection *connection_create(int fd) {
  srvr_connection *connection = calloc(1, sizeof(*connection));
  if (connection == nullptr) {
    return nullptr;
  }
  connection->fd = fd;
  connection->state = CONNECTION_READING;
  if (arena_create(&connection->arena, SRVR_ARENA_CAPACITY) == -1) {
    free(connection);
    return nullptr;
  }
  connection->request = arena_alloc(&connection->arena, SRVR_REQUEST_CAPACITY);
  if (connection->request == nullptr) {
    arena_destroy(&connection->arena);
    free(connection);
    return nullptr;
  }
  return connection;
}

static void connection_register(srvr_ctx *ctx, srvr_connection *connection) {
  connection->next = ctx->connections;
  ctx->connections = connection;
}

static void connection_unregister(srvr_ctx *ctx, srvr_connection *connection) {
  srvr_connection **cursor = &ctx->connections;
  while (*cursor != nullptr && *cursor != connection) {
    cursor = &(*cursor)->next;
  }
  if (*cursor == connection) {
    *cursor = connection->next;
  }
}

static void connection_destroy(srvr_ctx *ctx, srvr_connection *connection) {
  if (ctx->epoll_fd >= 0) {
    epoll_ctl(ctx->epoll_fd, EPOLL_CTL_DEL, connection->fd, nullptr);
  }
  connection_unregister(ctx, connection);
  close(connection->fd);
  arena_reset(&connection->arena);
  arena_destroy(&connection->arena);
  free(connection);
}

static int set_nonblocking(int fd) {
  int flags = fcntl(fd, F_GETFL, 0);
  return flags == -1 ? -1 : fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void epoll_close_connection(srvr_ctx *ctx, srvr_connection *connection) {
  connection_destroy(ctx, connection);
}

static void epoll_read_connection(srvr_connection *connection) {
  for (;;) {
    size_t available = SRVR_REQUEST_CAPACITY - 1 - connection->request_size;
    if (available == 0) {
      connection->state = CONNECTION_CLOSING;
      return;
    }
    ssize_t received = recv(connection->fd,
                            connection->request + connection->request_size,
                            available, 0);
    if (received < 0) {
      if (errno == EINTR) {
        continue;
      }
      if (errno == EAGAIN || errno == EWOULDBLOCK) {
        return;
      }
      connection->state = CONNECTION_CLOSING;
      return;
    }
    if (received == 0) {
      connection->state = CONNECTION_CLOSING;
      return;
    }
    connection->request_size += (size_t)received;
    if (request_is_complete(connection->request, connection->request_size)) {
      connection->state = prepare_response(connection) == 0
                              ? CONNECTION_WRITING
                              : CONNECTION_CLOSING;
      return;
    }
  }
}

static int epoll_write_connection(srvr_connection *connection) {
  while (connection->response_sent < connection->response_size) {
    ssize_t sent = send(connection->fd,
                        connection->response + connection->response_sent,
                        connection->response_size - connection->response_sent,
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
    connection->response_sent += (size_t)sent;
  }
  arena_reset(&connection->arena);
  return 1;
}

static int accept_epoll_connections(srvr_ctx *ctx) {
  for (;;) {
    struct sockaddr_in address;
    socklen_t address_size = sizeof(address);
    int client_fd = accept(ctx->server_fd, (struct sockaddr *)&address, &address_size);
    if (client_fd < 0) {
      if (errno == EINTR) {
        continue;
      }
      return errno == EAGAIN || errno == EWOULDBLOCK ? 0 : -1;
    }
    if (set_nonblocking(client_fd) == -1) {
      close(client_fd);
      continue;
    }
    srvr_connection *connection = connection_create(client_fd);
    if (connection == nullptr) {
      close(client_fd);
      continue;
    }
    connection_register(ctx, connection);
    struct epoll_event event = {
        .events = EPOLLIN | EPOLLET | EPOLLRDHUP,
        .data.ptr = connection,
    };
    if (epoll_ctl(ctx->epoll_fd, EPOLL_CTL_ADD, client_fd, &event) == -1) {
      connection_destroy(ctx, connection);
    }
  }
}

static int run_epoll(srvr_ctx *ctx) {
  ctx->epoll_fd = epoll_create1(EPOLL_CLOEXEC);
  if (ctx->epoll_fd == -1) {
    return -1;
  }
  struct epoll_event listener_event = {
      .events = EPOLLIN | EPOLLET,
      .data.ptr = &ctx->server_fd,
  };
  struct epoll_event signal_event = {
      .events = EPOLLIN,
      .data.ptr = &ctx->signal_fd,
  };
  struct epoll_event stop_event = {
      .events = EPOLLIN,
      .data.ptr = &ctx->stop_fd,
  };
  if (epoll_ctl(ctx->epoll_fd, EPOLL_CTL_ADD, ctx->server_fd,
                &listener_event) == -1 ||
      epoll_ctl(ctx->epoll_fd, EPOLL_CTL_ADD, ctx->signal_fd,
                &signal_event) == -1 ||
      epoll_ctl(ctx->epoll_fd, EPOLL_CTL_ADD, ctx->stop_fd,
                &stop_event) == -1) {
    close(ctx->epoll_fd);
    ctx->epoll_fd = -1;
    return -1;
  }
  int result = 0;
  struct epoll_event events[64];
  while (atomic_load(&ctx->running)) {
    int count = epoll_wait(ctx->epoll_fd, events, 64, -1);
    if (count < 0) {
      if (errno == EINTR) {
        continue;
      }
      result = -1;
      break;
    }
    for (int index = 0; index < count; ++index) {
      void *data = events[index].data.ptr;
      uint32_t ready = events[index].events;
      if (data == &ctx->server_fd) {
        if (accept_epoll_connections(ctx) == -1) {
          result = -1;
          srvr_stop(ctx);
        }
        continue;
      }
      if (data == &ctx->signal_fd) {
        struct signalfd_siginfo signal_info;
        while (read(ctx->signal_fd, &signal_info, sizeof(signal_info)) > 0) {
        }
        srvr_stop(ctx);
        continue;
      }
      if (data == &ctx->stop_fd) {
        uint64_t stop_value;
        while (read(ctx->stop_fd, &stop_value, sizeof(stop_value)) > 0) {
        }
        continue;
      }
      srvr_connection *connection = data;
      if (ready & (EPOLLERR | EPOLLHUP)) {
        connection->state = CONNECTION_CLOSING;
      }
      if (connection->state == CONNECTION_READING && (ready & EPOLLIN)) {
        epoll_read_connection(connection);
      }
      if (connection->state == CONNECTION_WRITING &&
          (ready & EPOLLOUT)) {
        int sent = epoll_write_connection(connection);
        if (sent != 0) {
          connection->state = CONNECTION_CLOSING;
        }
      }
      if (connection->state == CONNECTION_WRITING &&
          (ready & EPOLLIN) &&
          epoll_ctl(ctx->epoll_fd, EPOLL_CTL_MOD, connection->fd,
                    &(struct epoll_event){
                        .events = EPOLLOUT | EPOLLET | EPOLLRDHUP,
                        .data.ptr = connection,
                    }) == -1) {
        connection->state = CONNECTION_CLOSING;
      }
      if (connection->state == CONNECTION_CLOSING) {
        epoll_close_connection(ctx, connection);
      }
      if (!atomic_load(&ctx->running)) {
        break;
      }
    }
  }
  while (ctx->connections != nullptr) {
    connection_destroy(ctx, ctx->connections);
  }
  close(ctx->epoll_fd);
  ctx->epoll_fd = -1;
  return result;
}

int srvr_init(srvr_ctx *ctx, const char *config_path) {
  if (ctx == nullptr) {
    errno = EINVAL;
    return -1;
  }
  memset(ctx, 0, sizeof(*ctx));
  ctx->server_fd = -1;
  ctx->epoll_fd = -1;
  ctx->signal_fd = -1;
  ctx->stop_fd = -1;
  atomic_init(&ctx->running, 1);
  if (config_path == nullptr) {
    errno = EINVAL;
    return -1;
  }
  if (load_server_config(config_path, &ctx->config) == -1) {
    return -1;
  }
  ctx->server_fd = server_listen(&ctx->config);
  if (ctx->server_fd == -1) {
    return -1;
  }
  sigset_t signals;
  sigemptyset(&signals);
  sigaddset(&signals, SIGINT);
  ctx->signal_fd = signalfd(-1, &signals, SFD_NONBLOCK | SFD_CLOEXEC);
  if (ctx->signal_fd == -1) {
    return -1;
  }
  ctx->stop_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  return ctx->stop_fd == -1 ? -1 : 0;
}

int srvr_run(srvr_ctx *ctx) {
  if (ctx == nullptr || ctx->server_fd < 0 || ctx->signal_fd < 0 ||
      ctx->stop_fd < 0) {
    errno = EINVAL;
    return -1;
  }
  int result = run_epoll(ctx);
  atomic_store(&ctx->running, 0);
  return result;
}

void srvr_stop(srvr_ctx *ctx) {
  if (ctx == nullptr) {
    return;
  }
  atomic_store(&ctx->running, 0);
  if (ctx->stop_fd >= 0) {
    uint64_t stop_value = 1;
    ssize_t ignored = write(ctx->stop_fd, &stop_value, sizeof(stop_value));
    (void)ignored;
  }
}

void srvr_destroy(srvr_ctx *ctx) {
  if (ctx == nullptr) {
    return;
  }
  srvr_stop(ctx);
  while (ctx->connections != nullptr) {
    connection_destroy(ctx, ctx->connections);
  }
  if (ctx->server_fd >= 0) {
    close(ctx->server_fd);
    ctx->server_fd = -1;
  }
  if (ctx->epoll_fd >= 0) {
    close(ctx->epoll_fd);
    ctx->epoll_fd = -1;
  }
  if (ctx->signal_fd >= 0) {
    close(ctx->signal_fd);
    ctx->signal_fd = -1;
  }
  if (ctx->stop_fd >= 0) {
    close(ctx->stop_fd);
    ctx->stop_fd = -1;
  }
}