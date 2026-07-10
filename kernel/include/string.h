/*
 * Freestanding string.h stub — satisfies #include <string.h> for LVGL.
 * All functions resolve to compiler built-ins (no libc required).
 */
#pragma once
#include <stddef.h>

static __inline__ void *memcpy (void *d, const void *s, size_t n)
    { return __builtin_memcpy(d, s, n); }
static __inline__ void *memmove(void *d, const void *s, size_t n)
    { return __builtin_memmove(d, s, n); }
static __inline__ void *memset (void *d, int c, size_t n)
    { return __builtin_memset(d, c, n); }
static __inline__ int   memcmp (const void *a, const void *b, size_t n)
    { return __builtin_memcmp(a, b, n); }
static __inline__ size_t strlen(const char *s)
    { return __builtin_strlen(s); }
static __inline__ char  *strcpy(char *d, const char *s)
    { return __builtin_strcpy(d, s); }
static __inline__ char  *strncpy(char *d, const char *s, size_t n)
    { return __builtin_strncpy(d, s, n); }
static __inline__ int    strcmp(const char *a, const char *b)
    { return __builtin_strcmp(a, b); }
static __inline__ int    strncmp(const char *a, const char *b, size_t n)
    { return __builtin_strncmp(a, b, n); }
static __inline__ char  *strchr(const char *s, int c)
    { return __builtin_strchr(s, c); }
static __inline__ char  *strrchr(const char *s, int c)
    { return __builtin_strrchr(s, c); }
static __inline__ char  *strcat(char *d, const char *s)
    { return __builtin_strcat(d, s); }
static __inline__ char  *strncat(char *d, const char *s, size_t n)
    { return __builtin_strncat(d, s, n); }
static __inline__ char  *strstr(const char *h, const char *n)
    { return __builtin_strstr(h, n); }

/* strnlen is not a builtin in all clang versions — provide a simple version */
static __inline__ size_t strnlen(const char *s, size_t max)
{
    size_t i = 0;
    while (i < max && s[i]) i++;
    return i;
}
