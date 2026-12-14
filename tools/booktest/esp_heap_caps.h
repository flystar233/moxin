#pragma once
#include <cstdlib>
enum { MALLOC_CAP_INTERNAL = 1, MALLOC_CAP_8BIT = 2, MALLOC_CAP_DMA = 4 };
inline size_t heap_caps_get_free_size(int) { return 128 * 1024; }
inline void *heap_caps_malloc(size_t n, int) { return malloc(n); }
