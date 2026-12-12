#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <signal.h>

#include "../include/net/server.hpp"

int main(int argc, char** argv) {
  sigset_t signals;
  sigemptyset(&signals);
  sigaddset(&signals, SIGINT);
  sigaddset(&signals, SIGTERM);
  if (sigprocmask(SIG_BLOCK, &signals, nullptr) == -1) {
    std::perror("sigprocmask");
    return EXIT_FAILURE;
  }
  if (argc > 2) {
    std::fprintf(stderr, "usage: %s [config-path]\n", argv[0]);
    return EXIT_FAILURE;
  }
  const char* config_path = argc == 2 ? argv[1] : "config/server.conf";
  srvr::Server server;
  if (server.initialize(config_path) == -1) {
    std::perror("srvr::Server::initialize");
    return EXIT_FAILURE;
  }

  const int run_result = server.run();
  if (run_result == -1) {
    std::perror("srvr::Server::run");
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
