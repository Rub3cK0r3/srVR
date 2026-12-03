#ifndef SRVR_ARENA_H
#define SRVR_ARENA_H

#include <stddef.h>

typedef struct Arena {
  unsigned char *memory;
  size_t capacity;
  size_t offset;
} Arena;

int arena_create(Arena *arena, size_t capacity);
void *arena_alloc(Arena *arena, size_t size);
void arena_reset(Arena *arena);
void arena_destroy(Arena *arena);

#endif