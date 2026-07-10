/*
 * Freestanding stdlib.h stub — satisfies #include <stdlib.h> for LVGL.
 * LVGL with LV_USE_STDLIB_MALLOC=LV_STDLIB_BUILTIN never calls these,
 * but some headers include <stdlib.h> for NULL / size_t.
 */
#pragma once
#include <stddef.h>

void *malloc (size_t size);
void  free   (void *ptr);
void *realloc(void *ptr, size_t size);
void  abort  (void) __attribute__((noreturn));

static __inline__ int  abs (int  x) { return x < 0 ? -x : x; }
static __inline__ long labs(long x) { return x < 0 ? -x : x; }
