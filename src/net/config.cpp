#include "../../include/net/config.hpp"

#include <cerrno>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../../include/core/types.hpp"

namespace srvr {

int load_config(const char* path, server_config* config) noexcept {
  if (path == nullptr || config == nullptr) {
    errno = EINVAL;
    return -1;
  }
  config->port = kDefaultPort;

  FILE* file = ::fopen(path, "r");
  if (file == nullptr) {
    return errno == ENOENT ? 0 : -1;
  }

  char line[256];
  bool port_seen = false;
  int error = 0;
  while (::fgets(line, sizeof(line), file) != nullptr) {
    size length = ::strlen(line);
    if (length != 0 && line[length - 1] == '\n') {
      --length;
    } else {
      const int next = ::fgetc(file);
      if (next != EOF) {
        error = EOVERFLOW;
        break;
      }
      if (::ferror(file) != 0) {
        error = errno == 0 ? EIO : errno;
        break;
      }
    }
    if (length != 0 && line[length - 1] == '\r') {
      --length;
    }
    line[length] = '\0';
    if (length == 0 || line[0] == '#') {
      continue;
    }

    char* equals = static_cast<char*>(::memchr(line, '=', length));
    if (equals == nullptr ||
        static_cast<size>(equals - line) != 4 ||
        ::memcmp(line, "port", 4) != 0 || port_seen) {
      error = EINVAL;
      break;
    }

    errno = 0;
    char* end = nullptr;
    const long port = ::strtol(equals + 1, &end, 10);
    while (end != nullptr && ::isspace(static_cast<unsigned char>(*end))) {
      ++end;
    }
    if (errno == ERANGE || end == equals + 1 || *end != '\0' ||
        port < 1 || port > 65535) {
      error = EINVAL;
      break;
    }
    config->port = static_cast<int>(port);
    port_seen = true;
  }

  if (error == 0 && ::ferror(file) != 0) {
    error = errno == 0 ? EIO : errno;
  }
  if (::fclose(file) != 0 && error == 0) {
    error = errno;
  }
  if (error != 0) {
    errno = error;
    return -1;
  }
  return 0;
}

}  // namespace srvr
