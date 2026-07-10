/*
 * Freestanding stdio.h stub — satisfies #include <stdio.h> for LVGL.
 * LVGL with LV_USE_STDLIB_SPRINTF=LV_STDLIB_BUILTIN never calls these.
 */
#pragma once
#include <stddef.h>
#include <stdarg.h>

int printf  (const char *fmt, ...);
int sprintf (char *buf, const char *fmt, ...);
int snprintf(char *buf, size_t n, const char *fmt, ...);
int vprintf (const char *fmt, va_list ap);
int vsprintf(char *buf, const char *fmt, va_list ap);
int vsnprintf(char *buf, size_t n, const char *fmt, va_list ap);
