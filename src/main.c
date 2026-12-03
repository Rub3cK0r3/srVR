#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>

#include "../include/net/server.h"

int main(int argc, char **argv) {
  sigset_t signals;
  sigemptyset(&signals);
  sigaddset(&signals, SIGINT);
  if (sigprocmask(SIG_BLOCK, &signals, nullptr) == -1) {
    perror("sigprocmask");
    return EXIT_FAILURE;
  }
  if (argc > 2) {
    fprintf(stderr, "usage: %s [config-path]\n", argv[0]);
    return EXIT_FAILURE;
  }
  const char *config_path = argc == 2 ? argv[1] : "config/server.conf";
  srvr_ctx ctx;
  if (srvr_init(&ctx, config_path) == -1) {
    perror("srvr_init");
    srvr_destroy(&ctx);
    return EXIT_FAILURE;
  }

  int run_result = srvr_run(&ctx);
  srvr_destroy(&ctx);
  return run_result == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}