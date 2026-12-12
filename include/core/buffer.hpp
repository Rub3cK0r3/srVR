#ifndef SRVR_CORE_BUFFER_HPP
#define SRVR_CORE_BUFFER_HPP

#include "span.hpp"

namespace srvr {

struct buffer {
  byte* data = nullptr;
  size length = 0;
  size capacity = 0;
};

}  // namespace srvr

#endif
