#ifndef SRVR_ARENA_HPP
#define SRVR_ARENA_HPP

#include <cstddef>
#include <memory>

namespace srvr {

class Arena final {
 public:
  Arena() = default;
  ~Arena() = default;

  Arena(const Arena&) = delete;
  Arena& operator=(const Arena&) = delete;
  Arena(Arena&&) = delete;
  Arena& operator=(Arena&&) = delete;

  bool create(std::size_t capacity);
  void* allocate(std::size_t size);
  void reset() noexcept;

 private:
  std::unique_ptr<std::byte[]> memory_;
  std::size_t capacity_ = 0;
  std::size_t offset_ = 0;
};

}  // namespace srvr

#endif
