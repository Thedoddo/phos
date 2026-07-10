#include <kernel.h>
#include <drivers/vga.h>
#include <drivers/serial.h>
#include <fb/fb.h>
#include <stdarg.h>

/* Write one character to VGA text, serial, and the framebuffer console */
void kputchar(char c) {
    vga_putchar(c);
    serial_putchar(c);
    fbcon_putchar(c);
}

/* Write a NUL-terminated string */
static void kputs(const char *s) {
    while (*s) kputchar(*s++);
}

/* Convert unsigned 64-bit integer to string in given base (2–16) */
static void kprint_uint(uint64_t val, int base, int width, char pad,
                        int uppercase, int left_align) {
    static const char digits_lower[] = "0123456789abcdef";
    static const char digits_upper[] = "0123456789ABCDEF";
    const char *digits = uppercase ? digits_upper : digits_lower;
    char   buf[65];
    int    len = 0;

    if (val == 0) {
        buf[len++] = '0';
    } else {
        while (val) {
            buf[len++] = digits[val % (unsigned)base];
            val /= (unsigned)base;
        }
    }

    if (!left_align) {
        for (int i = len; i < width; i++)
            kputchar(pad);
    }

    for (int i = len - 1; i >= 0; i--)
        kputchar(buf[i]);

    if (left_align) {
        for (int i = len; i < width; i++)
            kputchar(' ');
    }
}

static void kprint_int(int64_t val, int width, char pad, int left_align) {
    if (val < 0) {
        kputchar('-');
        kprint_uint((uint64_t)(-val), 10, width - 1, pad, 0, left_align);
    } else {
        kprint_uint((uint64_t)val, 10, width, pad, 0, left_align);
    }
}

int kvprintf(const char *fmt, va_list args) {
    int count = 0;

    for (const char *p = fmt; *p; p++) {
        if (*p != '%') {
            kputchar(*p);
            count++;
            continue;
        }

        p++;

        /* Flags / width */
        char pad   = ' ';
        int  width = 0;
        int  left_align = 0;

        if (*p == '-') { left_align = 1; p++; }
        if (*p == '0') { pad = '0'; p++; }
        
        while (*p >= '0' && *p <= '9') {
            width = width * 10 + (*p - '0');
            p++;
        }

        /* Length modifier */
        int is_long = 0;
        if (*p == 'l') {
            is_long++;
            p++;
            if (*p == 'l') { is_long++; p++; }
        }

        switch (*p) {
            case 'd':
            case 'i': {
                int64_t v = is_long >= 2 ? (int64_t)va_arg(args, long long)
                          : is_long == 1 ? (int64_t)va_arg(args, long)
                                         : (int64_t)va_arg(args, int);
                kprint_int(v, width, pad, left_align);
                break;
            }
            case 'u': {
                uint64_t v = is_long >= 2 ? (uint64_t)va_arg(args, unsigned long long)
                           : is_long == 1 ? (uint64_t)va_arg(args, unsigned long)
                                          : (uint64_t)va_arg(args, unsigned int);
                kprint_uint(v, 10, width, pad, 0, left_align);
                break;
            }
            case 'x': {
                uint64_t v = is_long >= 2 ? (uint64_t)va_arg(args, unsigned long long)
                           : is_long == 1 ? (uint64_t)va_arg(args, unsigned long)
                                          : (uint64_t)va_arg(args, unsigned int);
                kprint_uint(v, 16, width, pad, 0, left_align);
                break;
            }
            case 'X': {
                uint64_t v = is_long >= 2 ? (uint64_t)va_arg(args, unsigned long long)
                           : is_long == 1 ? (uint64_t)va_arg(args, unsigned long)
                                          : (uint64_t)va_arg(args, unsigned int);
                kprint_uint(v, 16, width, pad, 1, left_align);
                break;
            }
            case 'p': {
                kputs("0x");
                kprint_uint((uint64_t)va_arg(args, void *), 16, 16, '0', 0, 0);
                break;
            }
            case 's': {
                const char *s = va_arg(args, const char *);
                if (!s) s = "(null)";
                int len = 0;
                while (s[len]) len++;
                if (!left_align) {
                    for (int i = len; i < width; i++) kputchar(pad);
                }
                kputs(s);
                if (left_align) {
                    for (int i = len; i < width; i++) kputchar(' ');
                }
                break;
            }
            case 'c':
                kputchar((char)va_arg(args, int));
                break;
            case '%':
                kputchar('%');
                break;
            default:
                kputchar('%');
                kputchar(*p);
                break;
        }
        count++;
    }

    return count;
}

int kprintf(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int r = kvprintf(fmt, args);
    va_end(args);
    return r;
}
