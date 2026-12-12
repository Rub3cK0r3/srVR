#ifndef SRVR_MEM_POOL_HPP
#define SRVR_MEM_POOL_HPP

#include "../core/buffer.hpp"

namespace srvr {

enum class connection_state : u32 {
  reading,
  writing,
  closing
};

struct connection_slot {
  i32 fd;
  buffer request;
  buffer response;
  size response_sent;
  u64 last_activity_ms;
  connection_state state;
  u32 generation;
};

struct connection_pool {
  connection_slot* slots = nullptr;
  u32* free_indices = nullptr;
  u32 capacity = 0;
  u32 used = 0;
  u32 free_head = ~u32(0);
};

void pool_init(connection_pool* pool) noexcept;
bool pool_create(connection_pool* pool, u32 capacity,
                 size request_capacity, size response_capacity) noexcept;
void pool_destroy(connection_pool* pool) noexcept;
bool pool_acquire(connection_pool* pool, i32 fd, u32* index) noexcept;
bool pool_release(connection_pool* pool, u32 index) noexcept;
bool pool_is_valid(const connection_pool* pool, u32 index,
                   u32 generation) noexcept;

}  // namespace srvr

#endif
