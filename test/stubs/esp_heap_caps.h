// Host stand-in for the ESP-IDF capability allocator.
#pragma once

#include <stddef.h>
#include <stdlib.h>

#define MALLOC_CAP_DMA      (1u << 3)
#define MALLOC_CAP_INTERNAL (1u << 11)

// The host has memory to spare; a test that wants the board's limit sets this.
extern size_t g_hostHeapLimit;

inline void* heap_caps_malloc(size_t n, unsigned) {
  if (g_hostHeapLimit) {
    if (n > g_hostHeapLimit) return nullptr;
    g_hostHeapLimit -= n;
  }
  return malloc(n);
}
inline void heap_caps_free(void* p) { free(p); }
inline size_t heap_caps_get_free_size(unsigned) {
  return g_hostHeapLimit ? g_hostHeapLimit : (size_t)1 << 20;
}
inline size_t heap_caps_get_largest_free_block(unsigned c) {
  return heap_caps_get_free_size(c);
}
