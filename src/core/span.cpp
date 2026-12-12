#include "../../include/core/span.hpp"

#include <cstring>

namespace srvr {

bool span_is_valid(const_span s) noexcept {
  return s.length == 0 || s.data != nullptr;
}

bool span_equals(const_span a, const_span b) noexcept {
  if (!span_is_valid(a) || !span_is_valid(b) || a.length != b.length) {
    return false;
  }
  if (a.length == 0) {
    return true;
  }
  return ::memcmp(a.data, b.data, a.length) == 0;
}

size span_find_byte(const_span s, byte value) noexcept {
  if (!span_is_valid(s)) {
    return s.length;
  }
  for (size i = 0; i < s.length; ++i) {
    if (s.data[i] == value) {
      return i;
    }
  }
  return s.length;
}

size span_find_sequence(const_span s, const_span seq) noexcept {
  if (!span_is_valid(s) || !span_is_valid(seq) || seq.length == 0) {
    return seq.length == 0 ? 0 : s.length;
  }
  if (seq.length > s.length) {
    return s.length;
  }
  const size last = s.length - seq.length;
  for (size i = 0; i <= last; ++i) {
    if (s.data[i] == seq.data[0] &&
        ::memcmp(s.data + i, seq.data, seq.length) == 0) {
      return i;
    }
  }
  return s.length;
}

bool span_slice(const_span s, size off, size len, const_span* out) noexcept {
  if (out == nullptr || !span_is_valid(s) || off > s.length ||
      len > s.length - off) {
    return false;
  }
  out->data = s.length == 0 ? s.data : s.data + off;
  out->length = len;
  return true;
}

}  // namespace srvr
