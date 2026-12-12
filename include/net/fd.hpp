#ifndef SRVR_NET_FD_HPP
#define SRVR_NET_FD_HPP

#include <cerrno>
#include <unistd.h>

namespace srvr {

class fd final {
 public:
  explicit fd(int value = -1) noexcept : value_(value) {}
  ~fd() noexcept { reset(); }

  fd(const fd&) = delete;
  fd& operator=(const fd&) = delete;

  int get() const noexcept { return value_; }

  int release() noexcept {
    const int value = value_;
    value_ = -1;
    return value;
  }

  void reset(int value = -1) noexcept {
    if (value_ >= 0) {
      const int saved_errno = errno;
      ::close(value_);
      errno = saved_errno;
    }
    value_ = value;
  }

 private:
  int value_;
};

}  // namespace srvr

#endif
