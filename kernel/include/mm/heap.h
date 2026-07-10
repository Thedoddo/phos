#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Kernel heap — backed by liballoc (adapted for x86_64) + the PMM. */

void  heap_init(void);

void *kmalloc(size_t size);
void *kcalloc(size_t n, size_t size);
void *krealloc(void *ptr, size_t size);
void  kfree(void *ptr);

#ifdef __cplusplus
}
#endif
