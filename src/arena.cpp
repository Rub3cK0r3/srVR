#include <cerrno>
#include <new>

#include "../include/mem/arena.hpp"

namespace srvr {

bool Arena::create(std::size_t capacity) {
  memory_.reset();
  capacity_ = 0;
  offset_ = 0;
  if (capacity == 0) {
    errno = EINVAL;
    return false;
  }
  memory_.reset(new (std::nothrow) std::byte[capacity]);
  if (!memory_) {
    errno = ENOMEM;
    return false;
  }
  capacity_ = capacity;
  return true;
}

void* Arena::allocate(std::size_t size) {
  if (!memory_ || size == 0) {
    return nullptr;
  }
  constexpr std::size_t alignment = sizeof(void*);
  const std::size_t remainder = offset_ % alignment;
  const std::size_t padding = remainder == 0 ? 0 : alignment - remainder;
  if (offset_ > capacity_ || padding > capacity_ - offset_) {
    return nullptr;
  }
  const std::size_t aligned_offset = offset_ + padding;
  if (size > capacity_ - aligned_offset) {
    return nullptr;
  }
  void* result = memory_.get() + aligned_offset;
  offset_ = aligned_offset + size;
  return result;
}

void Arena::reset() noexcept {
  offset_ = 0;
}

}  // namespace srvr
