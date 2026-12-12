#include "../../include/mem/pool.hpp"

#include <cerrno>
#include <cstdlib>

namespace srvr {
namespace {

constexpr u32 no_index = ~u32(0);

bool size_mul(size a, size b, size* result) noexcept {
  if (result == nullptr || (b != 0 && a > ~size(0) / b)) {
    return false;
  }
  *result = a * b;
  return true;
}

bool size_add(size a, size b, size* result) noexcept {
  if (result == nullptr || a > ~size(0) - b) {
    return false;
  }
  *result = a + b;
  return true;
}

bool pool_is_consistent(const connection_pool* pool) noexcept {
  return pool != nullptr && pool->slots != nullptr &&
         pool->free_indices != nullptr && pool->capacity != 0 &&
         pool->used <= pool->capacity &&
         ((pool->used == pool->capacity) ==
          (pool->free_head == no_index)) &&
         (pool->free_head == no_index || pool->free_head < pool->capacity);
}

}  // namespace

void pool_init(connection_pool* pool) noexcept {
  if (pool != nullptr) {
    *pool = {};
    pool->free_head = no_index;
  }
}

bool pool_create(connection_pool* pool, u32 capacity,
                 size request_capacity, size response_capacity) noexcept {
  if (pool == nullptr || capacity == 0 || pool->slots != nullptr ||
      pool->free_indices != nullptr || request_capacity == 0 ||
      response_capacity == 0) {
    errno = EINVAL;
    return false;
  }

  static_assert(alignof(connection_slot) >= alignof(u32));
  const size count = capacity;
  size slots_size = 0;
  size indices_size = 0;
  size requests_size = 0;
  size responses_size = 0;
  size requests_offset = 0;
  size responses_offset = 0;
  size total = 0;
  if (!size_mul(count, sizeof(connection_slot), &slots_size) ||
      !size_mul(count, sizeof(u32), &indices_size) ||
      !size_mul(count, request_capacity, &requests_size) ||
      !size_mul(count, response_capacity, &responses_size) ||
      !size_add(slots_size, indices_size, &requests_offset) ||
      !size_add(requests_offset, requests_size, &responses_offset) ||
      !size_add(responses_offset, responses_size, &total)) {
    errno = EOVERFLOW;
    return false;
  }

  void* mem = ::malloc(total);
  if (mem == nullptr) {
    errno = ENOMEM;
    return false;
  }

  pool->slots = static_cast<connection_slot*>(mem);
  pool->free_indices = reinterpret_cast<u32*>(
      static_cast<byte*>(mem) + slots_size);
  pool->capacity = capacity;
  pool->used = 0;
  pool->free_head = 0;

  byte* req = static_cast<byte*>(mem) + requests_offset;
  byte* res = static_cast<byte*>(mem) + responses_offset;
  for (u32 i = 0; i < capacity; ++i) {
    pool->free_indices[i] = i + 1 < capacity ? i + 1 : no_index;
    connection_slot* slot = &pool->slots[i];
    slot->fd = -1;
    slot->request = {req + i * request_capacity, 0, request_capacity};
    slot->response = {res + i * response_capacity, 0, response_capacity};
    slot->response_sent = 0;
    slot->last_activity_ms = 0;
    slot->state = connection_state::reading;
    slot->generation = 1;
  }
  return true;
}

void pool_destroy(connection_pool* pool) noexcept {
  if (pool == nullptr) {
    return;
  }
  ::free(pool->slots);
  pool_init(pool);
}

bool pool_acquire(connection_pool* pool, i32 fd, u32* idx) noexcept {
  if (idx == nullptr || fd < 0 || !pool_is_consistent(pool)) {
    errno = EINVAL;
    return false;
  }
  if (pool->used == pool->capacity) {
    errno = ENOSPC;
    return false;
  }
  const u32 i = pool->free_head;
  if (pool->slots[i].fd != -1 ||
      (pool->free_indices[i] != no_index &&
       pool->free_indices[i] >= pool->capacity)) {
    errno = EINVAL;
    return false;
  }
  pool->free_head = pool->free_indices[i];
  ++pool->used;

  connection_slot* slot = &pool->slots[i];
  slot->fd = fd;
  slot->request.length = 0;
  slot->response.length = 0;
  slot->response_sent = 0;
  slot->last_activity_ms = 0;
  slot->state = connection_state::reading;
  *idx = i;
  return true;
}

bool pool_release(connection_pool* pool, u32 index) noexcept {
  if (!pool_is_consistent(pool) || index >= pool->capacity) {
    errno = EINVAL;
    return false;
  }
  if (pool->used == 0) {
    errno = EINVAL;
    return false;
  }
  connection_slot* slot = &pool->slots[index];
  if (slot->fd < 0) {
    errno = EINVAL;
    return false;
  }
  slot->fd = -1;
  slot->request.length = 0;
  slot->response.length = 0;
  slot->response_sent = 0;
  slot->last_activity_ms = 0;
  slot->state = connection_state::reading;
  slot->generation = slot->generation == ~u32(0) ? 1 : slot->generation + 1;
  pool->free_indices[index] = pool->free_head;
  pool->free_head = index;
  --pool->used;
  return true;
}

bool pool_is_valid(const connection_pool* pool, u32 index,
                   u32 generation) noexcept {
  return pool != nullptr && pool->slots != nullptr && index < pool->capacity &&
         pool->slots[index].fd >= 0 &&
         pool->slots[index].generation == generation;
}

}  // namespace srvr
