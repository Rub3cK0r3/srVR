#include <errno.h>
#include <stdlib.h>

#include "../include/mem/arena.h"

int arena_create(Arena *arena, size_t capacity) {
  if (arena == nullptr) {
    errno = EINVAL;
    return -1;
  }
  arena->memory = nullptr;
  arena->capacity = 0;
  arena->offset = 0;
  if (capacity == 0) {
    errno = EINVAL;
    return -1;
  }
  arena->memory = malloc(capacity);
  if (arena->memory == nullptr) {
    return -1;
  }
  arena->capacity = capacity;
  arena->offset = 0;
  return 0;
}

void *arena_alloc(Arena *arena, size_t size) {
  if (arena == nullptr || arena->memory == nullptr || size == 0) {
    return nullptr;
  }
  const size_t alignment = sizeof(void *);
  size_t remainder = arena->offset % alignment;
  size_t padding = remainder == 0 ? 0 : alignment - remainder;
  if (arena->offset > arena->capacity || padding > arena->capacity - arena->offset) {
    return nullptr;
  }
  size_t aligned_offset = arena->offset + padding;
  if (size > arena->capacity - aligned_offset) {
    return nullptr;
  }
  void *result = arena->memory + aligned_offset;
  arena->offset = aligned_offset + size;
  return result;
}

void arena_reset(Arena *arena) {
  if (arena != nullptr) {
    arena->offset = 0;
  }
}

void arena_destroy(Arena *arena) {
  if (arena != nullptr) {
    free(arena->memory);
    arena->memory = nullptr;
    arena->capacity = 0;
    arena->offset = 0;
  }
}