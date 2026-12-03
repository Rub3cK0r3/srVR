#ifndef SRVR_SERVER_H
#define SRVR_SERVER_H

#include <stdatomic.h>

#define SRVR_DEFAULT_PORT 8080

typedef struct server_config_srvr_s {
  int port;
} server_config_srvr;

typedef struct srvr_connection_s srvr_connection;

typedef struct srvr_ctx_s {
  server_config_srvr config;
  int server_fd;
  int epoll_fd;
  int signal_fd;
  int stop_fd;
  atomic_int running;
  srvr_connection *connections;
} srvr_ctx;

int load_server_config(const char *path, server_config_srvr *cfg);
int srvr_init(srvr_ctx *ctx, const char *config_path);
int srvr_run(srvr_ctx *ctx);
void srvr_stop(srvr_ctx *ctx);
void srvr_destroy(srvr_ctx *ctx);

#endif