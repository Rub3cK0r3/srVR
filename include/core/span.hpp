#ifndef SRVR_CORE_SPAN_HPP
#define SRVR_CORE_SPAN_HPP

#include "types.hpp"

namespace srvr {

struct const_span {
  const byte* data;
  size length;
};

bool span_is_valid(const_span s) noexcept;
bool span_equals(const_span a, const_span b) noexcept;
size span_find_byte(const_span s, byte value) noexcept;
size span_find_sequence(const_span s, const_span seq) noexcept;
bool span_slice(const_span s, size off, size len, const_span* out) noexcept;

}  // namespace srvr

#endif
