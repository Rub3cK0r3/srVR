/* server.c
* Copyright (c) 2026 Rub3ck0r3
* Licensed under the MIT License.
*/

#define _GNU_SOURCE

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include <stdatomic.h>
#include <poll.h>

#include "../include/net/router.h"
#include "../include/net/server.h"
#include "../include/event_loop/ev.h"

extern volatile sig_atomic_t srvr_running;

static const char *LOG_PATH = "bin/server.log";

static void log_with_level(const char *level, const char *fmt, va_list ap) {
    FILE *fp = fopen(LOG_PATH, "a");
    if (!fp) {
        return;
    }

  time_t now = time(NULL);
  struct tm tm_now;
  localtime_r(&now, &tm_now);

  // Creation of a temporal buffer where i store custom log data
  char tbuf[32];
  strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", &tm_now);

  // Now i place the log on the file
  fprintf(fp, "[%s] %s: ", tbuf, level);
  vfprintf(fp, fmt, ap);
  fputc('\n', fp);

  // Finally close the file...
  fclose(fp);
}

/**
* @brief Log an informational message.
*
* Formats and writes a message with the "INFO" level to the log file.
*
* @param fmt printf-style format string.
* @param ... Additional arguments corresponding to the format string.
*/

void log_info(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  log_with_level("INFO", fmt, ap);
  va_end(ap);
}

/**
* @brief Log a warning message.
*
* Formats and writes a message with the "WARN" level to the log file.
*
* @param fmt printf-style format string.
* @param ... Additional arguments corresponding to the format string.
*/
void log_warn(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  log_with_level("WARN", fmt, ap);
  va_end(ap);
}

/**
* @brief Log an error message.
*
* Formats and writes a message with the "ERROR" level to the log file.
*
* @param fmt printf-style format string.
* @param ... Additional arguments corresponding to the format string.
*/
void log_error(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  log_with_level("ERROR", fmt, ap);
  va_end(ap);
}

/**
* @brief Load server configuration from a file.
*
* Reads a configuration file containing simple key=value pairs and
* populates the provided server_config structure. If the file cannot
* be opened, default values are used and the function still succeeds.
*
* Supported configuration keys:
*   - port        : Server listening port (integer)
*   - root        : Document root directory (string)
*   - use_epoll   : Enable epoll (0 or non-zero)
*
* Lines beginning with '#' or blank lines are ignored.
*
* @param path Path to the configuration file.
* @param cfg Pointer to a server_config structure to populate.
*
* @return 0 on success (including when file is missing).
*
* @note The configuration structure is initialized with default values
*       before parsing the file.
* @note Parsing is simple and does not handle whitespace trimming or
*       malformed input robustly.
*/
int load_server_config(const char *path, server_config_srvr *cfg) {
  // Load server_config from included data config file.. (include)
  cfg->port = SRVR_DEFAULT_PORT;
  strncpy(cfg->document_root, SRVR_DEFAULT_ROOT, sizeof(cfg->document_root));
  cfg->document_root[sizeof(cfg->document_root) - 1] = '\0';
  cfg->use_epoll = 0; // For now we are going to be testing the server_run_threaded version
  //
  //

  FILE *fp = fopen(path, "r");
  if (!fp) {
    /* No config file is not fatal: we keep defaults. */
    return 0;
  }

  char line[512];
  while (fgets(line, sizeof(line), fp)) {
    /* Very simple key=value parsing, skipping comments and blank lines. */
    if (line[0] == '#' || line[0] == '\n') {
      continue;
    }
    char *eq = strchr(line, '=');
    if (!eq) {
      continue;
    }
    // We apply this little trick to terminate the key string at the '=' character, so we can easily compare it later.
    *eq = '\0';
    char *key = line;
    char *value = eq + 1; 

    /* Strip trailing newline from the value. */
    char *nl = strchr(value, '\n');
    if (nl) {
      *nl = '\0';
    }

    // Little switch to set the values of the server_config struct based on the key-value pairs read from the config file.
    if (strcmp(key, "port") == 0) {
      cfg->port = atoi(value);
    } else if (strcmp(key, "root") == 0) {
      strncpy(cfg->document_root, value, sizeof(cfg->document_root));
      cfg->document_root[sizeof(cfg->document_root) - 1] = '\0';
    } else if (strcmp(key, "use_epoll") == 0) {
      cfg->use_epoll = atoi(value) != 0;
    }
  }

  fclose(fp);
  return 0;
}

/**
* @brief Set up a listening TCP socket for the server.
*
* Creates an IPv4 TCP socket, enables address reuse, binds it to
* INADDR_ANY and the configured port, and begins listening for
* incoming connections.
*
* @param cfg Pointer to server configuration.
*
* @return Socket file descriptor on success, -1 on error.
*
* @note On failure, an error message is printed using perror().
* @note The socket listens on all available network interfaces.
* @note The backlog is set to SOMAXCONN for maximum queue capacity.
*/
int server_listen(const server_config_srvr *cfg) {
  int serverfd = socket(AF_INET, SOCK_STREAM, 0);
  if (serverfd == -1) {
    perror("socket");
    return -1;
  }

  int opt = 1;
  // The setsockopt() function provides an application program with the
  // means to control socket behavior. An application program can use
  // setsockopt() to allocate buffer space, control timeouts, or permit
  // socket data broadcasts. The <sys/socket.h> header defines the
  // socket-level options available to setsockopt().
  //
  // Options may exist at multiple protocol levels. The SO_ options are
  // always present at the uppermost socket level.
  setsockopt(serverfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = INADDR_ANY;
  addr.sin_port = htons(cfg->port);

  if (bind(serverfd, (struct sockaddr *)&addr, sizeof(addr)) == -1) {
    perror("bind");
    close(serverfd);
    return -1;
  }

  /*
   * The second argument to listen() is the "backlog": the maximum number
   * of pending connections that can wait in the queue before accept()
   * picks them up. Using 1 here, as educational examples sometimes do,
   * would mean only a single connection can wait; any burst of clients
   * would quickly see connection failures. SOMAXCONN asks the kernel to
   * use its maximum reasonable queue length for a production-style
   * server.
   */
  if (listen(serverfd, SOMAXCONN) == -1) {
    perror("listen");
    close(serverfd);
    return -1;
  }

  return serverfd;
}

/**
* @brief Arguments passed to a client handler thread.
*
* Contains the client socket file descriptor and a copy of the
* server configuration needed to handle the connection.
*/
typedef struct client_thread_args_srvr_s {
  int clientfd;
    server_config_srvr cfg;
} client_thread_args_srvr;

/**
* @brief Entry point for handling a client connection in a separate thread.
*
* This function is intended to be used as the start routine for a thread.
* It processes a single client connection, logs the event, invokes the
* request handler, and performs cleanup.
*
* @param arg Pointer to a dynamically allocated client_thread_args structure.
*
* @return NULL on completion.
*
* @note The function takes ownership of the argument pointer and frees it.
* @note The client socket is closed before the thread exits.
* @note Not safe to reuse the argument after passing it to this function.
*/
static void *client_thread_main(void *arg) {
    client_thread_args_srvr *cta = (client_thread_args_srvr *)arg;
  log_info("Accepted client fd=%d", cta->clientfd);
  handle_client_connection(cta->clientfd, &cta->cfg);
  close(cta->clientfd);
  // REMEMBER:
  // The free() function shall cause the space pointed to by ptr to be
  // deallocated; that is, made available for further allocation. If
  // ptr is a null pointer, no action shall occur. Otherwise, if the
  // argument does not match a pointer earlier returned by a function
  // in POSIX.1‐2008 that allocates memory as if by malloc(), or if the
  // space has been deallocated by a call to free() or realloc(), the
  // behavior is undefined.
  //
  // Any use of a pointer that refers to freed space results in
  // undefined behavior.
  free(cta);
  return NULL;
}

/**
* @brief Run the server using a thread-per-connection model.
*
* Continuously accepts incoming client connections on the given
* listening socket and spawns a new detached thread to handle
* each connection.
*
* @param serverfd Listening socket file descriptor.
* @param cfg Pointer to server configuration.
*
* @note Each client connection is handled in its own thread.
* @note Threads are detached and clean up their own resources.
* @note The server loop runs until the global srvr_running flag is cleared.
* @note The listening socket is closed before the function returns.
*/
void server_run_threaded(int serverfd, const server_config_srvr *cfg) {
  struct sockaddr_in clientaddr;
  socklen_t client_len = sizeof(clientaddr);

  // REMEMBER (srvr_running):
  // This directs the compiler not to do certain common optimizations 
  // on use of the variable lock. All the reads and writes for a volatile 
  // variable or field are really done, and done in the order specified by 
  // the source code. With this flag we are making mandatory that the server 
  // loop will be interrupted when the signal handler sets srvr_running to 0.
  // making that the server loop will exit gracefully.
  // As we are using poll() to wait for incoming connections, we can set a timeout
  // to periodically check the srvr_running flag and exit the loop if it has been cleared.
  // also note that srvr_running is declared as volatile sig_atomic_t
  //
  while (srvr_running) 
  {
    // This is a simple example of using poll() to wait for incoming connections on the server socket.
    struct pollfd pfd = {.fd = serverfd, .events = POLLIN};

    // The poll() function waits for one of a set of file descriptors to become ready to perform I/O.
    int ret = poll(&pfd, 1, 1000);

    if (ret < 0) {
        if (errno == EINTR) continue; // Interrumped by signal, check srvr_running and continue
        perror("poll");
        log_error("poll() failed, exiting server loop");
        break; // 
    }
    
    if (ret == 0) continue; // Timeout, no incoming connection, check srvr_running and continue
    
    // NOW it is safe to accept the incoming connection, as poll() has indicated that the 
    // server socket is ready for reading (i.e., a new connection is pending).
    if (pfd.revents & POLLIN) {
        int clientfd = accept(serverfd, (struct sockaddr *)&clientaddr, &client_len);
        
        if (clientfd < 0) 
        {
            if (errno == EINTR) continue; // Interrupted by signal, check srvr_running and continue
            perror("accept");
            log_error("accept() failed to accept incoming connection");
            continue;
        }
        
        client_thread_args_srvr *cta = malloc(sizeof(*cta));
        if (!cta) 
        {
          log_error("Out of memory for client_thread_args");
          close(clientfd);
          continue;
        }
        cta->clientfd = clientfd;
        cta->cfg = *cfg;

        // The pthread_create() function starts a new thread in the calling
        // process.The new thread starts execution by invoking
        // start_routine(); arg is passed as the sole argument of
        // start_routine().
        pthread_t tid;
        if (pthread_create(&tid, NULL, client_thread_main, cta) != 0) 
        {
          log_error("Failed to create client thread");
          close(clientfd);
          free(cta);
          continue;
        } // The pthread_detach() function marks the thread identified by
        // thread as detached.  When a detached thread terminates
        pthread_detach(tid);
      }
  }

  close(serverfd);
}

static int epoll_set_response(epoll_client_srvr *client, const char *status,
                                                            const char *content_type, const char *body,
                                                            size_t body_size, size_t content_length) {
    char header[512];
    int header_size = snprintf(header, sizeof(header),
                                                         "HTTP/1.1 %s\r\n"
                                                         "Content-Type: %s\r\n"
                                                         "Content-Length: %zu\r\n"
                                                         "Connection: close\r\n\r\n",
                                                         status, content_type, content_length);
    if (header_size < 0 || (size_t)header_size >= sizeof(header) ||
            body_size > SIZE_MAX - (size_t)header_size) {
        return -1;
    }

    client->response_body = malloc((size_t)header_size + body_size);
    if (!client->response_body) {
        return -1;
    }
    memcpy(client->response_body, header, (size_t)header_size);
    if (body_size > 0) {
        memcpy(client->response_body + header_size, body, body_size);
    }
    client->response_size = (size_t)header_size + body_size;
    client->response_written = 0;
    client->state = SRVR_EPOLL_CLIENT_WRITING;
    return 0;
}

static void epoll_set_error_response(epoll_client_srvr *client, int status,
                                                                         const char *reason) {
    char body[128];
    int body_size = snprintf(body, sizeof(body), "%d %s\r\n", status, reason);
    char status_line[64];
    int status_size = snprintf(status_line, sizeof(status_line), "%d %s", status,
                                                         reason);
    if (body_size < 0 || (size_t)body_size >= sizeof(body) || status_size < 0 ||
            (size_t)status_size >= sizeof(status_line) ||
            epoll_set_response(client, status_line, "text/plain; charset=utf-8", body,
                                                 (size_t)body_size, (size_t)body_size) == -1) {
        client->state = SRVR_EPOLL_CLIENT_CLOSING;
    }
}

static int epoll_send_response(epoll_client_srvr *client) {
    while (client->response_written < client->response_size) {
        ssize_t sent = send(client->clientfd,
                                                client->response_body + client->response_written,
                                                client->response_size - client->response_written, 0);
        if (sent == -1) {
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
        client->response_written += (size_t)sent;
    }

    client->state = SRVR_EPOLL_CLIENT_CLOSING;
    return 0;
}

static void epoll_serve_file(epoll_client_srvr *client,
                                                            const server_config_srvr *cfg) {
    const char *path = client->req.path;
    if (strcmp(path, "/") == 0) {
        path = "/index.html";
    }
    if (strstr(path, "..")) {
        epoll_set_error_response(client, 403, "Forbidden");
        return;
    }

    char resolved[1024];
    int path_size = snprintf(resolved, sizeof(resolved), "%s%s",
                                                     cfg->document_root, path);
    if (path_size < 0 || (size_t)path_size >= sizeof(resolved)) {
        epoll_set_error_response(client, 404, "Not Found");
        return;
    }

    struct stat file_info;
    if (stat(resolved, &file_info) == -1 || !S_ISREG(file_info.st_mode)) {
        epoll_set_error_response(client, 404, "Not Found");
        return;
    }
    if (file_info.st_size < 0 || file_info.st_size > 1048576) {
        epoll_set_error_response(client, 413, "Payload Too Large");
        return;
    }

    int filefd = open(resolved, O_RDONLY);
    if (filefd == -1) {
        epoll_set_error_response(client, 500, "Internal Server Error");
        return;
    }

    size_t content_length = (size_t)file_info.st_size;
    size_t body_size = 0;
    char *body = NULL;
    if (strcmp(client->req.method, "HEAD") != 0 && content_length > 0) {
        body = malloc(content_length);
        if (!body) {
            close(filefd);
            epoll_set_error_response(client, 500, "Internal Server Error");
            return;
        }
        while (body_size < content_length) {
            ssize_t bytes = read(filefd, body + body_size, content_length - body_size);
            if (bytes < 0 && errno == EINTR) {
                continue;
            }
            if (bytes <= 0) {
                break;
            }
            body_size += (size_t)bytes;
        }
        content_length = body_size;
    }
    close(filefd);

    if (epoll_set_response(client, "200 OK", get_mime_type(resolved), body,
                                                 body_size, content_length) == -1) {
        client->state = SRVR_EPOLL_CLIENT_CLOSING;
    }
    free(body);
}

static void epoll_handle_request(epoll_client_srvr *client,
                                                                         const server_config_srvr *cfg) {
    if (http_parse_request(client->buff, (size_t)client->buffer_len,
                                                 &client->req) == -1) {
        epoll_set_error_response(client, 400, "Bad Request");
        return;
    }

    log_info("Request: %s %s %s", client->req.method, client->req.path,
                     client->req.version);
    if (strcmp(client->req.method, "GET") == 0 ||
            strcmp(client->req.method, "HEAD") == 0) {
        epoll_serve_file(client, cfg);
    } else if (strcmp(client->req.method, "POST") == 0) {
        if (client->req.body && client->req.body_length > 0) {
            log_info("POST body: %.*s", (int)client->req.body_length,
                             client->req.body);
        }
        static const char body[] = "POST received.";
        if (epoll_set_response(client, "200 OK", "text/plain; charset=utf-8",
                                                     body, sizeof(body) - 1, sizeof(body) - 1) == -1) {
            client->state = SRVR_EPOLL_CLIENT_CLOSING;
        }
    } else {
        epoll_set_error_response(client, 405, "Method Not Allowed");
    }
}

static void epoll_accept_clients(ev_loop_srvr *loop, int serverfd) {
    while (srvr_running) {
        struct sockaddr_in clientaddr;
        socklen_t client_len = sizeof(clientaddr);
        int clientfd = accept(serverfd, (struct sockaddr *)&clientaddr, &client_len);
        if (clientfd == -1) {
            if (errno == EINTR) {
                continue;
            }
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                perror("accept");
            }
            return;
    }

        if (ev_set_nonblocking(clientfd) == -1) {
            close(clientfd);
            continue;
        }
        epoll_client_srvr *client = calloc(1, sizeof(*client));
        if (!client) {
            close(clientfd);
            continue;
        }
        client->clientfd = clientfd;
        client->state = SRVR_EPOLL_CLIENT_READING;
        if (ev_loop_add(loop, clientfd, EPOLLIN | EPOLLET, client) == -1) {
            close(clientfd);
            free(client);
            continue;
        }
        log_info("Accepted client fd=%d", clientfd);
    }
}

static void epoll_read_client(epoll_client_srvr *client,
                                                                            const server_config_srvr *cfg) {
    for (;;) {
        size_t available = sizeof(client->buff) - (size_t)client->buffer_len - 1;
        if (available == 0) {
            log_warn("Request buffer overflow on fd=%d", client->clientfd);
            client->state = SRVR_EPOLL_CLIENT_CLOSING;
            return;
    }

        ssize_t bytes = read(client->clientfd,
                                                 client->buff + client->buffer_len, available);
        if (bytes < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return;
            }
            client->state = SRVR_EPOLL_CLIENT_CLOSING;
            return;
        }
        if (bytes == 0) {
            client->state = SRVR_EPOLL_CLIENT_CLOSING;
            return;
        }

        client->buffer_len += (int)bytes;
        client->buff[client->buffer_len] = '\0';
        if (is_http_request_complete(client->buff,
                                                                 (size_t)client->buffer_len)) {
            epoll_handle_request(client, cfg);
            client->request_parsed = 1;
            return;
        }
    }
}

static void epoll_close_client(ev_loop_srvr *loop,
                                                             epoll_client_srvr *client) {
    if (ev_loop_remove(loop, client->clientfd) == -1 && errno != ENOENT) {
        perror("epoll_ctl DEL");
    }
    free(client->response_body);
    close(client->clientfd);
    free(client);
}

static void epoll_handle_client_event(ev_loop_srvr *loop,
                                                                            const ev_event_srvr *event,
                                                                            const server_config_srvr *cfg) {
    epoll_client_srvr *client = event->data;
    if (event->events & (EPOLLERR | EPOLLHUP | EPOLLRDHUP)) {
        client->state = SRVR_EPOLL_CLIENT_CLOSING;
    } else if (client->state == SRVR_EPOLL_CLIENT_READING &&
                         (event->events & EPOLLIN)) {
        epoll_read_client(client, cfg);
    } else if (client->state == SRVR_EPOLL_CLIENT_WRITING &&
                         (event->events & EPOLLOUT) && epoll_send_response(client) == -1) {
        client->state = SRVR_EPOLL_CLIENT_CLOSING;
    }

    if (client->state == SRVR_EPOLL_CLIENT_WRITING &&
            ev_loop_modify(loop, client->clientfd, EPOLLOUT | EPOLLET, client) == -1) {
        client->state = SRVR_EPOLL_CLIENT_CLOSING;
    }
    if (client->state == SRVR_EPOLL_CLIENT_CLOSING) {
        epoll_close_client(loop, client);
    }
}

void server_run_epoll(int serverfd, const server_config_srvr *cfg) {
    ev_loop_srvr loop;
    if (ev_set_nonblocking(serverfd) == -1 || ev_loop_init(&loop) == -1) {
        perror("initialize epoll");
        close(serverfd);
        return;
    }
    if (ev_loop_add(&loop, serverfd, EPOLLIN, NULL) == -1) {
        perror("register listening socket");
        ev_loop_close(&loop);
        close(serverfd);
        return;
    }

    while (srvr_running) {
        int event_count = ev_loop_wait(&loop, 1000);
        if (event_count == -1) {
            if (errno == EINTR) {
                continue;
            }
            perror("epoll_wait");
            break;
        }
        for (int i = 0; i < event_count; ++i) {
            const ev_event_srvr *event = ev_loop_event(&loop, i);
            if (event->data == NULL) {
                epoll_accept_clients(&loop, serverfd);
            } else {
                epoll_handle_client_event(&loop, event, cfg);
            }
        }
    }

    ev_loop_close(&loop);
    close(serverfd);
}
