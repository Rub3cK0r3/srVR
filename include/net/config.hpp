#ifndef SRVR_NET_CONFIG_HPP
#define SRVR_NET_CONFIG_HPP

namespace srvr {

inline constexpr int kDefaultPort = 8080;

struct server_config {
  int port;
};

int load_config(const char* path, server_config* config) noexcept;

}  // namespace srvr

#endif
