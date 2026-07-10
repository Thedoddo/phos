/* libphos.h — phOS user-space syscall library (header-only)
 *
 * Syscall ABI (mirrors Linux x86_64):
 *   RAX = number,  RDI = arg0,  RSI = arg1,  RDX = arg2
 *   Return value in RAX (negative = error).
 */
#pragma once
#include <stdint.h>

/* Syscall numbers — must match kernel/include/syscall/syscall.h */
#define SYS_WRITE       1
#define SYS_YIELD       2
#define SYS_EXIT        60
#define SYS_WM_CREATE   10
#define SYS_WM_PRESENT  11
#define SYS_WM_DESTROY  12
#define SYS_WM_POLL     13
#define SYS_WM_GET_BUF  14
#define SYS_OPEN        20
#define SYS_READ        21
#define SYS_CLOSE       22
#define SYS_SEEK        23
#define SYS_CREAT       24
#define SYS_WRITE_FILE  25
#define SYS_UNLINK      26
#define SYS_STAT        27
#define SYS_SBRK        28
#define SYS_READDIR     29
#define SYS_GETTIME     30
#define SYS_MMAP        31
#define SYS_WAITPID     32   /* (tid, *exit_code) → tid or -1 */
#define SYS_GETTICKS    33
#define SYS_WM_MOUSE_SENS 15
#define SYS_SLEEP       34
#define SYS_SOCKET      35
#define SYS_CONNECT     36
#define SYS_SEND        37
#define SYS_RECV        38
#define SYS_GETHOSTBYNAME 39

#define AF_INET     2
#define SOCK_STREAM 1

typedef struct {
    uint16_t sin_family;
    uint16_t sin_port;
    uint32_t sin_addr;
} sockaddr_in_t;

/* Pixel buffer info filled by wm_get_buf() */
typedef struct {
    uint32_t *pixels;
    int       w;
    int       h;
} wm_buf_t;

/* Event types */
#define WM_EVENT_NONE   0
#define WM_EVENT_KEY    1
#define WM_EVENT_MOUSE  2

typedef struct {
    uint8_t  type;
    uint32_t key;
    int32_t  mx, my;
    uint8_t  btn;
} wm_event_t;

/* ── Raw inline syscall ──────────────────────────────────────────────────── */

static inline long __syscall(long num, long a0, long a1, long a2) {
    long ret;
    __asm__ volatile(
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "D"(a0), "S"(a1), "d"(a2)
        : "memory"
    );
    return ret;
}

/* ── Wrappers ─────────────────────────────────────────────────────────────── */

static inline long write(int fd, const void *buf, long len) {
    return __syscall(SYS_WRITE, (long)fd, (long)buf, len);
}

/* Simple puts using write() */
static inline void puts(const char *s) {
    long len = 0;
    while (s[len]) len++;
    write(1, s, len);
}

/* exit() — ring-3 step 3: SYS_EXIT kills the current task, so this is
 * truly noreturn from the caller's perspective. */
__attribute__((noreturn))
static inline void exit(int code) {
    __syscall(SYS_EXIT, (long)code, 0, 0);
    __builtin_unreachable();
}

/* Yield CPU to the scheduler */
static inline void yield(void) {
    __syscall(SYS_YIELD, 0, 0, 0);
}

/* Get system uptime in 10ms ticks. */
static inline long get_ticks(void) {
    return __syscall(SYS_GETTICKS, 0, 0, 0);
}

static inline void sleep_ticks(uint32_t ticks) {
    __syscall(SYS_SLEEP, ticks, 0, 0);
}

static inline int socket(int domain, int type, int protocol) {
    return (int)__syscall(SYS_SOCKET, domain, type, protocol);
}

static inline int connect(int sockfd, const sockaddr_in_t *addr, int addrlen) {
    return (int)__syscall(SYS_CONNECT, sockfd, (long)addr, addrlen);
}

static inline int send(int sockfd, const void *buf, int len, int flags) {
    return (int)__syscall(SYS_SEND, sockfd, (long)buf, len);
}

static inline int recv(int sockfd, void *buf, int len, int flags) {
    return (int)__syscall(SYS_RECV, sockfd, (long)buf, len);
}

static inline uint32_t gethostbyname(const char *name) {
    return (uint32_t)__syscall(SYS_GETHOSTBYNAME, (long)name, 0, 0);
}

/* ── Window Manager ──────────────────────────────────────────────────────── */

/* Create a window of size w×h at screen position (x,y).
 * Returns a window id (>= 1) on success, or -1 on failure.
 * After a successful call, WM_USER_BUF_BASE points to the pixel buffer
 * (ARGB8888, alpha 0 = transparent, alpha 0xFF = opaque). */
static inline long wm_create(int x, int y, int w, int h, const char *title) {
    long a0 = ((long)(x & 0xFFFF)) | ((long)(y & 0xFFFF) << 16);
    long a1 = ((long)(w & 0xFFFF)) | ((long)(h & 0xFFFF) << 16);
    return __syscall(SYS_WM_CREATE, a0, a1, (long)title);
}

/* Signal the compositor to blit this window's pixel buffer to the screen. */
static inline void wm_present(long win_id) {
    __syscall(SYS_WM_PRESENT, win_id, 0, 0);
}

/* Destroy a window. */
static inline void wm_destroy(long win_id) {
    __syscall(SYS_WM_DESTROY, win_id, 0, 0);
}

/* Poll for an input event.  Returns 1 if *ev was filled, 0 if no event. */
static inline int wm_poll(wm_event_t *ev) {
    return (int)__syscall(SYS_WM_POLL, (long)ev, 0, 0);
}

/* Get the pixel buffer address and content dimensions for a window.
 * Returns 0 on success, -1 if the window id is invalid. */
static inline int wm_get_buf(long win_id, wm_buf_t *out) {
    return (int)__syscall(SYS_WM_GET_BUF, win_id, (long)out, 0);
}

static inline void wm_set_mouse_sens(int sens) {
    __syscall(SYS_WM_MOUSE_SENS, 1, sens, 0);
}

static inline int wm_get_mouse_sens(void) {
    return (int)__syscall(SYS_WM_MOUSE_SENS, 0, 0, 0);
}

/* ── File I/O ────────────────────────────────────────────────────────────── */

/* Open a file for reading.  Returns a VFS fd >= 0, or -1 on error.
 * flags: 0 = read-only (currently ignored by kernel). */
static inline int fs_open(const char *path) {
    return (int)__syscall(SYS_OPEN, (long)path, 0, 0);
}

/* Read up to `len` bytes from `fd` at its current position into `buf`.
 * Returns bytes read (0 at EOF), or -1 on error. */
static inline int fs_read(int fd, void *buf, int len) {
    return (int)__syscall(SYS_READ, (long)fd, (long)buf, (long)len);
}

/* Write `len` bytes from `buf` to `fd` at its current position.
 * Returns bytes written, or -1 on error. */
static inline int fs_write(int fd, const void *buf, int len) {
    return (int)__syscall(SYS_WRITE_FILE, (long)fd, (long)buf, (long)len);
}

/* Close a file descriptor. */
static inline void fs_close(int fd) {
    __syscall(SYS_CLOSE, (long)fd, 0, 0);
}

/* Seek to an absolute byte offset in an open file. */
static inline int fs_seek(int fd, int offset) {
    return (int)__syscall(SYS_SEEK, (long)fd, (long)offset, 0);
}

/* Create (or truncate) a file for writing.  Returns a writable fd or -1. */
static inline int fs_creat(const char *path) {
    return (int)__syscall(SYS_CREAT, (long)path, 0, 0);
}

/* Delete a file. Returns 0 on success, -1 on error. */
static inline int fs_unlink(const char *path) {
    return (int)__syscall(SYS_UNLINK, (long)path, 0, 0);
}

static inline int fs_mkdir(const char *path) {
    return (int)__syscall(40, (long)path, 0, 0);
}

/* ── Minimal pixel drawing helpers ──────────────────────────────────────── */

/* Fill a rectangle in the pixel buffer with a solid opaque colour. */
static inline void px_fill_rect(uint32_t *buf, int buf_w,
                                 int x, int y, int w, int h,
                                 uint32_t rgba) {
    for (int row = y; row < y + h; row++)
        for (int col = x; col < x + w; col++)
            buf[row * buf_w + col] = rgba;
}

/* Draw a single horizontal line. */
static inline void px_hline(uint32_t *buf, int buf_w,
                             int x, int y, int len, uint32_t rgba) {
    uint32_t *p = buf + y * buf_w + x;
    for (int i = 0; i < len; i++) p[i] = rgba;
}

/* Draw a single vertical line. */
static inline void px_vline(uint32_t *buf, int buf_w,
                             int x, int y, int len, uint32_t rgba) {
    for (int i = 0; i < len; i++) buf[(y + i) * buf_w + x] = rgba;
}

/* Draw a hollow rectangle border (1 pixel thick). */
static inline void px_rect(uint32_t *buf, int buf_w,
                            int x, int y, int w, int h,
                            uint32_t rgba) {
    px_hline(buf, buf_w, x, y,         w, rgba);
    px_hline(buf, buf_w, x, y + h - 1, w, rgba);
    px_vline(buf, buf_w, x,         y, h, rgba);
    px_vline(buf, buf_w, x + w - 1, y, h, rgba);
}

/* Filled circle (Bresenham midpoint). */
static inline void px_circle(uint32_t *buf, int buf_w,
                              int cx, int cy, int r, uint32_t rgba) {
    for (int dy = -r; dy <= r; dy++) {
        int half = 0;
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r * r) half = dx;
        }
        /* Draw the horizontal span */
        for (int dx = -half; dx <= half; dx++) {
            int px = cx + dx, py = cy + dy;
            if (px >= 0 && py >= 0) buf[py * buf_w + px] = rgba;
        }
    }
}

/* ── Tiny 5×7 bitmap font for text rendering ─────────────────────────────── */

/* Each character: 5 columns × 7 rows, packed as 5 bytes (one per column,
 * LSB = top row).  Only printable ASCII 0x20-0x7E is covered. */
static const uint8_t s_font5x7[][5] = {
    {0x00,0x00,0x00,0x00,0x00}, /* 0x20 SPACE */
    {0x00,0x00,0x5F,0x00,0x00}, /* ! */
    {0x00,0x07,0x00,0x07,0x00}, /* " */
    {0x14,0x7F,0x14,0x7F,0x14}, /* # */
    {0x24,0x2A,0x7F,0x2A,0x12}, /* $ */
    {0x23,0x13,0x08,0x64,0x62}, /* % */
    {0x36,0x49,0x55,0x22,0x50}, /* & */
    {0x00,0x05,0x03,0x00,0x00}, /* ' */
    {0x00,0x1C,0x22,0x41,0x00}, /* ( */
    {0x00,0x41,0x22,0x1C,0x00}, /* ) */
    {0x14,0x08,0x3E,0x08,0x14}, /* * */
    {0x08,0x08,0x3E,0x08,0x08}, /* + */
    {0x00,0x50,0x30,0x00,0x00}, /* , */
    {0x08,0x08,0x08,0x08,0x08}, /* - */
    {0x00,0x60,0x60,0x00,0x00}, /* . */
    {0x20,0x10,0x08,0x04,0x02}, /* / */
    {0x3E,0x51,0x49,0x45,0x3E}, /* 0 */
    {0x00,0x42,0x7F,0x40,0x00}, /* 1 */
    {0x42,0x61,0x51,0x49,0x46}, /* 2 */
    {0x21,0x41,0x45,0x4B,0x31}, /* 3 */
    {0x18,0x14,0x12,0x7F,0x10}, /* 4 */
    {0x27,0x45,0x45,0x45,0x39}, /* 5 */
    {0x3C,0x4A,0x49,0x49,0x30}, /* 6 */
    {0x01,0x71,0x09,0x05,0x03}, /* 7 */
    {0x36,0x49,0x49,0x49,0x36}, /* 8 */
    {0x06,0x49,0x49,0x29,0x1E}, /* 9 */
    {0x00,0x36,0x36,0x00,0x00}, /* : */
    {0x00,0x56,0x36,0x00,0x00}, /* ; */
    {0x08,0x14,0x22,0x41,0x00}, /* < */
    {0x14,0x14,0x14,0x14,0x14}, /* = */
    {0x00,0x41,0x22,0x14,0x08}, /* > */
    {0x02,0x01,0x51,0x09,0x06}, /* ? */
    {0x32,0x49,0x79,0x41,0x3E}, /* @ */
    {0x7E,0x11,0x11,0x11,0x7E}, /* A */
    {0x7F,0x49,0x49,0x49,0x36}, /* B */
    {0x3E,0x41,0x41,0x41,0x22}, /* C */
    {0x7F,0x41,0x41,0x22,0x1C}, /* D */
    {0x7F,0x49,0x49,0x49,0x41}, /* E */
    {0x7F,0x09,0x09,0x09,0x01}, /* F */
    {0x3E,0x41,0x49,0x49,0x7A}, /* G */
    {0x7F,0x08,0x08,0x08,0x7F}, /* H */
    {0x00,0x41,0x7F,0x41,0x00}, /* I */
    {0x20,0x40,0x41,0x3F,0x01}, /* J */
    {0x7F,0x08,0x14,0x22,0x41}, /* K */
    {0x7F,0x40,0x40,0x40,0x40}, /* L */
    {0x7F,0x02,0x0C,0x02,0x7F}, /* M */
    {0x7F,0x04,0x08,0x10,0x7F}, /* N */
    {0x3E,0x41,0x41,0x41,0x3E}, /* O */
    {0x7F,0x09,0x09,0x09,0x06}, /* P */
    {0x3E,0x41,0x51,0x21,0x5E}, /* Q */
    {0x7F,0x09,0x19,0x29,0x46}, /* R */
    {0x46,0x49,0x49,0x49,0x31}, /* S */
    {0x01,0x01,0x7F,0x01,0x01}, /* T */
    {0x3F,0x40,0x40,0x40,0x3F}, /* U */
    {0x1F,0x20,0x40,0x20,0x1F}, /* V */
    {0x3F,0x40,0x38,0x40,0x3F}, /* W */
    {0x63,0x14,0x08,0x14,0x63}, /* X */
    {0x07,0x08,0x70,0x08,0x07}, /* Y */
    {0x61,0x51,0x49,0x45,0x43}, /* Z */
    {0x00,0x7F,0x41,0x41,0x00}, /* [ */
    {0x02,0x04,0x08,0x10,0x20}, /* \ */
    {0x00,0x41,0x41,0x7F,0x00}, /* ] */
    {0x04,0x02,0x01,0x02,0x04}, /* ^ */
    {0x40,0x40,0x40,0x40,0x40}, /* _ */
    {0x00,0x01,0x02,0x04,0x00}, /* ` */
    {0x20,0x54,0x54,0x54,0x78}, /* a */
    {0x7F,0x48,0x44,0x44,0x38}, /* b */
    {0x38,0x44,0x44,0x44,0x20}, /* c */
    {0x38,0x44,0x44,0x48,0x7F}, /* d */
    {0x38,0x54,0x54,0x54,0x18}, /* e */
    {0x08,0x7E,0x09,0x01,0x02}, /* f */
    {0x0C,0x52,0x52,0x52,0x3E}, /* g */
    {0x7F,0x08,0x04,0x04,0x78}, /* h */
    {0x00,0x44,0x7D,0x40,0x00}, /* i */
    {0x20,0x40,0x44,0x3D,0x00}, /* j */
    {0x7F,0x10,0x28,0x44,0x00}, /* k */
    {0x00,0x41,0x7F,0x40,0x00}, /* l */
    {0x7C,0x04,0x18,0x04,0x78}, /* m */
    {0x7C,0x08,0x04,0x04,0x78}, /* n */
    {0x38,0x44,0x44,0x44,0x38}, /* o */
    {0x7C,0x14,0x14,0x14,0x08}, /* p */
    {0x08,0x14,0x14,0x18,0x7C}, /* q */
    {0x7C,0x08,0x04,0x04,0x08}, /* r */
    {0x48,0x54,0x54,0x54,0x20}, /* s */
    {0x04,0x3F,0x44,0x40,0x20}, /* t */
    {0x3C,0x40,0x40,0x40,0x3C}, /* u */
    {0x1C,0x20,0x40,0x20,0x1C}, /* v */
    {0x3C,0x40,0x30,0x40,0x3C}, /* w */
    {0x44,0x28,0x10,0x28,0x44}, /* x */
    {0x0C,0x50,0x50,0x50,0x3C}, /* y */
    {0x44,0x64,0x54,0x4C,0x44}, /* z */
    {0x00,0x08,0x36,0x41,0x00}, /* { */
    {0x00,0x00,0x7F,0x00,0x00}, /* | */
    {0x00,0x41,0x36,0x08,0x00}, /* } */
    {0x10,0x08,0x08,0x10,0x08}, /* ~ */
};

/* Draw a character at pixel position (px,py) with scale 1..N.
 * scale=1 → 5×7px,  scale=2 → 10×14px, etc. */
static inline void px_char(uint32_t *buf, int buf_w, int buf_h,
                            int px_x, int px_y, char c, int scale,
                            uint32_t fg) {
    if (c < 0x20 || c > 0x7E) return;
    const uint8_t *glyph = s_font5x7[(int)(c - 0x20)];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = glyph[col];
        for (int row = 0; row < 7; row++) {
            if (bits & (1u << row)) {
                for (int sy = 0; sy < scale; sy++)
                for (int sx = 0; sx < scale; sx++) {
                    int fx = px_x + col * scale + sx;
                    int fy = px_y + row * scale + sy;
                    if (fx >= 0 && fy >= 0 && fx < buf_w && fy < buf_h)
                        buf[fy * buf_w + fx] = fg;
                }
            }
        }
    }
}

/* Draw a null-terminated string. Returns the x position after the last char. */
static inline int px_str(uint32_t *buf, int buf_w, int buf_h,
                          int x, int y, const char *s, int scale,
                          uint32_t fg) {
    int cx = x;
    for (; *s; s++) {
        px_char(buf, buf_w, buf_h, cx, y, *s, scale, fg);
        cx += (5 + 1) * scale;  /* 5-wide glyph + 1px kerning */
    }
    return cx;
}

/* ── Heap: sbrk / malloc / free ─────────────────────────────────────────── */

static inline void *sbrk(long increment) {
    long ret = __syscall(SYS_SBRK, increment, 0, 0);
    return (void *)ret;
}

#define _HEAP_MAGIC 0xFEEDF00DFEEDD00DUL

typedef struct _hblk {
    unsigned long   magic;  /* _HEAP_MAGIC — detects header corruption  */
    unsigned long   size;   /* usable bytes, not including header */
    int             free;
    struct _hblk   *next;
} _hblk_t;

static _hblk_t *_heap_head;  /* BSS-zeroed — NULL until first malloc */

static void *malloc(unsigned long n) {
    if (!n) return (void *)0;
    n = (n + 7UL) & ~7UL;  /* 8-byte align */
    /* First-fit search */
    for (_hblk_t *b = _heap_head; b; b = b->next) {
        if (b->free && b->size >= n) {
            b->free = 0;
            return (void *)(b + 1);
        }
    }
    /* Extend heap */
    _hblk_t *nb = (_hblk_t *)sbrk((long)(sizeof(_hblk_t) + n));
    if ((long)nb == -1L) return (void *)0;
    nb->magic = _HEAP_MAGIC;
    nb->size  = n;
    nb->free  = 0;
    nb->next  = (void *)0;
    if (!_heap_head) {
        _heap_head = nb;
    } else {
        _hblk_t *tail = _heap_head;
        while (tail->next) tail = tail->next;
        tail->next = nb;
    }
    return (void *)(nb + 1);
}

static void free(void *p) {
    if (!p) return;
    _hblk_t *b = (_hblk_t *)p - 1;
    if (b->magic != _HEAP_MAGIC) exit(-1);  /* corrupted block header */
    b->free = 1;
    /* Coalesce contiguous free blocks */
    while (b->next && b->next->free) {
        b->size += sizeof(_hblk_t) + b->next->size;
        b->next  = b->next->next;
    }
}

static void *calloc(unsigned long count, unsigned long size) {
    unsigned long total = count * size;
    void *p = malloc(total);
    if (p) { char *b = (char *)p; for (unsigned long i = 0; i < total; i++) b[i] = 0; }
    return p;
}

static void *realloc(void *p, unsigned long n) {
    if (!p) return malloc(n);
    if (!n) { free(p); return (void *)0; }
    _hblk_t *b = (_hblk_t *)p - 1;
    if (b->size >= n) return p;
    void *np = malloc(n);
    if (!np) return (void *)0;
    unsigned long copy = b->size < n ? b->size : n;
    char *src = (char *)p, *dst = (char *)np;
    for (unsigned long i = 0; i < copy; i++) dst[i] = src[i];
    free(p);
    return np;
}

/* ── printf ─────────────────────────────────────────────────────────────── */

typedef __builtin_va_list _va_list;
#define _va_start(v,l)  __builtin_va_start(v,l)
#define _va_end(v)      __builtin_va_end(v)
#define _va_arg(v,t)    __builtin_va_arg(v,t)

static int _ph_fmt(char *buf, int sz, const char *fmt, _va_list ap) {
    int pos = 0;
#define _PC(c) do { if (pos < sz - 1) buf[pos++] = (char)(c); } while (0)
    while (*fmt) {
        if (*fmt != '%') { _PC(*fmt++); continue; }
        fmt++;
        if (*fmt == '%') { _PC('%'); fmt++; continue; }
        if (*fmt == 'c') { _PC(_va_arg(ap, int)); fmt++; continue; }
        if (*fmt == 's') {
            const char *s = _va_arg(ap, const char *);
            if (!s) s = "(null)";
            while (*s) _PC(*s++);
            fmt++; continue;
        }
        /* Skip flag chars */
        while (*fmt == '-' || *fmt == '+' || *fmt == ' ' || *fmt == '#' || *fmt == '0') fmt++;
        /* Skip width digits */
        while (*fmt >= '1' && *fmt <= '9') fmt++;
        /* Skip precision */
        if (*fmt == '.') { fmt++; while (*fmt >= '0' && *fmt <= '9') fmt++; }
        /* Skip length modifiers: l, ll, h, hh, z, t, j */
        while (*fmt == 'l' || *fmt == 'h' || *fmt == 'z' || *fmt == 't' || *fmt == 'j') fmt++;
        if (*fmt == 'd' || *fmt == 'i') {
            long v = _va_arg(ap, long);
            if (v < 0) { _PC('-'); v = -v; }
            char tmp[20]; int ti = 0;
            if (v == 0) tmp[ti++] = '0';
            else while (v > 0) { tmp[ti++] = '0' + (int)(v % 10); v /= 10; }
            while (ti--) _PC(tmp[ti]);
            fmt++; continue;
        }
        if (*fmt == 'u') {
            unsigned long v = _va_arg(ap, unsigned long);
            char tmp[20]; int ti = 0;
            if (v == 0) tmp[ti++] = '0';
            else while (v > 0) { tmp[ti++] = '0' + (int)(v % 10); v /= 10; }
            while (ti--) _PC(tmp[ti]);
            fmt++; continue;
        }
        if (*fmt == 'x' || *fmt == 'X') {
            unsigned long v = _va_arg(ap, unsigned long);
            const char *hex = (*fmt == 'x') ? "0123456789abcdef"
                                             : "0123456789ABCDEF";
            char tmp[16]; int ti = 0;
            if (v == 0) tmp[ti++] = '0';
            else while (v > 0) { tmp[ti++] = hex[v & 15]; v >>= 4; }
            while (ti--) _PC(tmp[ti]);
            fmt++; continue;
        }
        if (*fmt == 'p') {
            unsigned long v = (unsigned long)_va_arg(ap, void *);
            _PC('0'); _PC('x');
            char tmp[16]; int ti = 0;
            if (v == 0) tmp[ti++] = '0';
            else while (v > 0) { tmp[ti++] = "0123456789abcdef"[v & 15]; v >>= 4; }
            while (ti--) _PC(tmp[ti]);
            fmt++; continue;
        }
        fmt++; /* unknown specifier — skip */
    }
    buf[pos] = '\0';
    return pos;
#undef _PC
}

static int printf(const char *fmt, ...) {
    static char _pbuf[65536];
    _va_list ap;
    _va_start(ap, fmt);
    int len = _ph_fmt(_pbuf, (int)sizeof(_pbuf), fmt, ap);
    _va_end(ap);
    write(1, _pbuf, (long)len);
    return len;
}

static int sprintf(char *buf, int sz, const char *fmt, ...) {
    _va_list ap;
    _va_start(ap, fmt);
    int len = _ph_fmt(buf, sz, fmt, ap);
    _va_end(ap);
    return len;
}

static int snprintf(char *buf, int sz, const char *fmt, ...) {
    _va_list ap;
    _va_start(ap, fmt);
    int len = _ph_fmt(buf, sz, fmt, ap);
    _va_end(ap);
    return len;
}

static int vsnprintf(char *buf, int sz, const char *fmt, _va_list ap) {
    return _ph_fmt(buf, sz, fmt, ap);
}

static int vsprintf(char *buf, const char *fmt, _va_list ap) {
    return _ph_fmt(buf, 65536, fmt, ap);
}

static int vprintf(const char *fmt, _va_list ap) {
    static char _vpbuf[65536];
    int len = _ph_fmt(_vpbuf, (int)sizeof(_vpbuf), fmt, ap);
    write(1, _vpbuf, (long)len);
    return len;
}

static void putchar(int c) {
    char ch = (char)c;
    write(1, &ch, 1);
}

/* ── String functions ────────────────────────────────────────────────────── */

static inline unsigned long strlen(const char *s) {
    unsigned long n = 0; while (s[n]) n++; return n;
}
static inline char *strcpy(char *d, const char *s) {
    char *r = d; while ((*d++ = *s++)) {} return r;
}
static inline char *strncpy(char *d, const char *s, unsigned long n) {
    unsigned long i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = '\0';
    return d;
}
static inline int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
static inline int strncmp(const char *a, const char *b, unsigned long n) {
    for (unsigned long i = 0; i < n; i++) {
        if (!a[i] || a[i] != b[i])
            return (unsigned char)a[i] - (unsigned char)b[i];
    }
    return 0;
}
static inline char *strcat(char *d, const char *s) {
    char *r = d; while (*d) d++; while ((*d++ = *s++)) {} return r;
}
static inline char *strncat(char *d, const char *s, unsigned long n) {
    char *r = d; while (*d) d++;
    for (unsigned long i = 0; i < n && s[i]; i++) *d++ = s[i];
    *d = '\0'; return r;
}
static inline char *strchr(const char *s, int c) {
    for (; *s; s++)
        if ((unsigned char)*s == (unsigned char)c) return (char *)s;
    return (c == '\0') ? (char *)s : (char *)0;
}
static inline char *strrchr(const char *s, int c) {
    char *r = (char *)0;
    for (; *s; s++)
        if ((unsigned char)*s == (unsigned char)c) r = (char *)s;
    return (c == '\0') ? (char *)s : r;
}
static inline char *strstr(const char *h, const char *n) {
    if (!*n) return (char *)h;
    for (; *h; h++) {
        const char *a = h, *b = n;
        while (*a && *b && *a == *b) { a++; b++; }
        if (!*b) return (char *)h;
    }
    return (char *)0;
}
static inline void *memset(void *p, int c, unsigned long n) {
    void *ret = p;
    __asm__ volatile (
        "rep stosb"
        : "+D"(p), "+c"(n)
        : "a"(c)
        : "memory"
    );
    return ret;
}
static inline void *memcpy(void *d, const void *s, unsigned long n) {
    void *ret = d;
    __asm__ volatile (
        "rep movsb"
        : "+D"(d), "+S"(s), "+c"(n)
        :
        : "memory"
    );
    return ret;
}
static inline void *memmove(void *d, const void *s, unsigned long n) {
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    if (dd < ss) {
        __asm__ volatile ("rep movsb" : "+D"(dd), "+S"(ss), "+c"(n) :: "memory");
    } else if (dd > ss) {
        dd += n - 1; ss += n - 1;
        __asm__ volatile ("std; rep movsb; cld" : "+D"(dd), "+S"(ss), "+c"(n) :: "memory");
    }
    return d;
}
static inline int memcmp(const void *a, const void *b, unsigned long n) {
    const unsigned char *ua = (const unsigned char *)a;
    const unsigned char *ub = (const unsigned char *)b;
    for (unsigned long i = 0; i < n; i++)
        if (ua[i] != ub[i]) return (int)ua[i] - (int)ub[i];
    return 0;
}
static inline long atol(const char *s) {
    while (*s == ' ') s++;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    long v = 0;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}
static inline int atoi(const char *s) { return (int)atol(s); }
static inline long strtol(const char *s, char **end, int base) {
    while (*s == ' ') s++;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    if (base == 0) {
        if (s[0]=='0' && (s[1]=='x'||s[1]=='X')) { base = 16; s += 2; }
        else if (s[0] == '0') { base = 8; s++; }
        else base = 10;
    } else if (base == 16 && s[0]=='0' && (s[1]=='x'||s[1]=='X')) s += 2;
    long v = 0;
    for (; *s; s++) {
        int d;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'z') d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'Z') d = *s - 'A' + 10;
        else break;
        if (d >= base) break;
        v = v * base + d;
    }
    if (end) *end = (char *)s;
    return neg ? -v : v;
}

/* ── ctype ───────────────────────────────────────────────────────────────── */

static inline int isdigit(int c)  { return c >= '0' && c <= '9'; }
static inline int isxdigit(int c) {
    return (c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F');
}
static inline int islower(int c)  { return c >= 'a' && c <= 'z'; }
static inline int isupper(int c)  { return c >= 'A' && c <= 'Z'; }
static inline int isalpha(int c)  { return islower(c) || isupper(c); }
static inline int isalnum(int c)  { return isalpha(c) || isdigit(c); }
static inline int isspace(int c)  {
    return c==' '||c=='\t'||c=='\n'||c=='\r'||c=='\f'||c=='\v';
}
static inline int isprint(int c)  { return c >= 0x20 && c < 0x7F; }
static inline int iscntrl(int c)  { return (unsigned)c < 0x20 || c == 0x7F; }
static inline int tolower(int c)  { return isupper(c) ? c + 32 : c; }
static inline int toupper(int c)  { return islower(c) ? c - 32 : c; }

/* ── User-space C++ runtime stubs ────────────────────────────────────────── */
/* Implemented in crt0.c; declared here so C++ translation units can find them */
extern int  __cxa_atexit(void (*fn)(void *), void *arg, void *dso);
extern void *__dso_handle;
/* Plain C atexit — implemented in crt0.c */
extern int  atexit(void (*fn)(void));

/* ── stdlib: utility macros & arithmetic ─────────────────────────────────── */

#ifndef MIN
#  define MIN(a,b)       ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#  define MAX(a,b)       ((a) > (b) ? (a) : (b))
#endif
#ifndef CLAMP
#  define CLAMP(v,lo,hi) ((v)<(lo)?(lo):(v)>(hi)?(hi):(v))
#endif

static inline int       abs  (int       v) { return v < 0 ? -v : v; }
static inline long      labs (long      v) { return v < 0 ? -v : v; }
static inline long long llabs(long long v) { return v < 0 ? -v : v; }

/* Unsigned / 64-bit variants of the strtol already in libphos */
static inline unsigned long strtoul(const char *s, char **end, int base) {
    return (unsigned long)strtol(s, end, base);
}
static inline long long strtoll(const char *s, char **end, int base) {
    return (long long)strtol(s, end, base);   /* long == 64-bit on x86_64 */
}
static inline unsigned long long strtoull(const char *s, char **end, int base) {
    return (unsigned long long)strtol(s, end, base);
}

/* strtok — static state (not reentrant), standard behaviour */
static inline char *strtok(char *s, const char *delim) {
    static char *_pos;
    if (s) _pos = s;
    if (!_pos) return (char *)0;
    /* skip leading delimiters */
    while (*_pos) {
        const char *d = delim;
        int hit = 0; while (*d) if (*d++ == *_pos) { hit = 1; break; }
        if (!hit) break;
        _pos++;
    }
    if (!*_pos) { _pos = (char *)0; return (char *)0; }
    char *start = _pos;
    while (*_pos) {
        const char *d = delim;
        while (*d) {
            if (*d++ == *_pos) { *_pos++ = '\0'; return start; }
        }
        _pos++;
    }
    return start;
}

static inline char *strdup(const char *s) {
    unsigned long n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}
static inline char *strndup(const char *s, unsigned long n) {
    unsigned long len = 0;
    while (len < n && s[len]) len++;
    char *p = (char *)malloc(len + 1);
    if (p) { memcpy(p, s, len); p[len] = '\0'; }
    return p;
}

/* rand / srand — Knuth multiplicative LCG, period 2^64 */
static unsigned long _ph_rand_state = 12345UL;
static inline void srand(unsigned int seed) {
    _ph_rand_state = (unsigned long)seed | 1UL;
}
static inline int rand(void) {
    _ph_rand_state = _ph_rand_state * 6364136223846793005ULL
                   + 1442695040888963407ULL;
    return (int)((_ph_rand_state >> 33) & 0x7FFFFFFF);
}
#define RAND_MAX 0x7FFFFFFF

/* qsort — iterative Lomuto quicksort with insertion-sort fallback */
static inline void qsort(void *base, unsigned long n, unsigned long sz,
                          int (*cmp)(const void *, const void *)) {
    if (n < 2 || sz == 0 || sz > 256) return;
    char *b = (char *)base;
    char  ta[256], tb[256];          /* swap temporaries               */
    long  stk[128]; int top = 0;     /* explicit recursion stack       */
    stk[top++] = 0;
    stk[top++] = (long)n - 1;
    while (top >= 2) {
        long hi = stk[--top], lo = stk[--top];
        if (lo >= hi) continue;
        /* Insertion sort for small partitions */
        if (hi - lo < 8) {
            for (long i = lo + 1; i <= hi; i++) {
                memcpy(ta, b + (unsigned long)i  * sz, sz);
                long j = i - 1;
                while (j >= lo && cmp(b + (unsigned long)j * sz, ta) > 0) {
                    memcpy(b + (unsigned long)(j+1) * sz,
                           b + (unsigned long)j    * sz, sz);
                    j--;
                }
                memcpy(b + (unsigned long)(j+1) * sz, ta, sz);
            }
            continue;
        }
        /* Median-of-3 pivot selection */
        long mid = lo + (hi - lo) / 2;
#define _QS_SW(i,j) do { memcpy(ta,b+(unsigned long)(i)*sz,sz);\
    memcpy(b+(unsigned long)(i)*sz,b+(unsigned long)(j)*sz,sz);\
    memcpy(b+(unsigned long)(j)*sz,ta,sz); } while(0)
        if (cmp(b+(unsigned long)lo*sz, b+(unsigned long)mid*sz) > 0) _QS_SW(lo,mid);
        if (cmp(b+(unsigned long)lo*sz, b+(unsigned long)hi*sz)  > 0) _QS_SW(lo,hi);
        if (cmp(b+(unsigned long)mid*sz,b+(unsigned long)hi*sz)  > 0) _QS_SW(mid,hi);
        _QS_SW(mid, hi - 1);                          /* move pivot to hi-1 */
#undef _QS_SW
        memcpy(tb, b + (unsigned long)(hi-1)*sz, sz); /* tb = pivot         */
        long i = lo - 1;
        for (long j = lo; j < hi - 1; j++) {
            if (cmp(b + (unsigned long)j * sz, tb) <= 0) {
                i++;
                if (i != j) {
                    char tc[256];
                    memcpy(tc, b+(unsigned long)i*sz, sz);
                    memcpy(b+(unsigned long)i*sz, b+(unsigned long)j*sz, sz);
                    memcpy(b+(unsigned long)j*sz, tc, sz);
                }
            }
        }
        i++;
        /* Place pivot at final position i */
        memcpy(b+(unsigned long)(hi-1)*sz, b+(unsigned long)i*sz, sz);
        memcpy(b+(unsigned long)i*sz, tb, sz);
        if (top + 4 <= 128) {
            stk[top++] = lo;    stk[top++] = i - 1;
            stk[top++] = i + 1; stk[top++] = hi;
        }
    }
}

/* bsearch — standard binary search */
static inline void *bsearch(const void *key, const void *base,
                              unsigned long n, unsigned long sz,
                              int (*cmp)(const void *, const void *)) {
    const char *b = (const char *)base;
    long lo = 0, hi = (long)n - 1;
    while (lo <= hi) {
        long mid = lo + (hi - lo) / 2;
        int c = cmp(key, b + (unsigned long)mid * sz);
        if (c == 0) return (void *)(b + (unsigned long)mid * sz);
        if (c < 0) hi = mid - 1; else lo = mid + 1;
    }
    return (void *)0;
}

/* ── errno + strerror ────────────────────────────────────────────────────── */

static int errno;

#define EPERM     1
#define ENOENT    2
#define EINTR     4
#define ENOMEM   12
#define EACCES   13
#define EEXIST   17
#define ENODEV   19
#define ENOTDIR  20
#define EISDIR   21
#define EINVAL   22
#define EMFILE   24
#define ENOSPC   28
#define ENOSYS   38

static inline const char *strerror(int e) {
    switch (e) {
    case 0:       return "Success";
    case EPERM:   return "Operation not permitted";
    case ENOENT:  return "No such file or directory";
    case EINTR:   return "Interrupted system call";
    case ENOMEM:  return "Out of memory";
    case EACCES:  return "Permission denied";
    case EEXIST:  return "File exists";
    case ENODEV:  return "No such device";
    case ENOTDIR: return "Not a directory";
    case EISDIR:  return "Is a directory";
    case EINVAL:  return "Invalid argument";
    case EMFILE:  return "Too many open files";
    case ENOSPC:  return "No space left on device";
    case ENOSYS:  return "Function not implemented";
    default:      return "Unknown error";
    }
}

/* ── setjmp / longjmp ────────────────────────────────────────────────────── */
/* Saves: rbx, rbp, r12, r13, r14, r15, rsp, return-address (8 × 8 = 64 B) */

typedef unsigned long long jmp_buf[8];

__attribute__((returns_twice))
extern int  setjmp (jmp_buf env);
__attribute__((noreturn))
extern void longjmp(jmp_buf env, int val);

/* ── FILE* buffered I/O ──────────────────────────────────────────────────── */

#define EOF       (-1)
#define BUFSIZ    256
#define FOPEN_MAX 8
#define SEEK_SET  0
#define SEEK_CUR  1
#define SEEK_END  2

typedef struct _ph_FILE {
    int  used;
    int  fd;        /* vfs fd, or -1=stdout, -2=stderr, -3=stdin(not impl) */
    int  writable;
    int  eof;
    int  err;
    char rbuf[BUFSIZ];
    int  rpos;
    int  rlen;
} FILE;

static FILE _ph_stdin_s  = {1, -3, 0, 0, 0, {0}, 0, 0};
static FILE _ph_stdout_s = {1, -1, 1, 0, 0, {0}, 0, 0};
static FILE _ph_stderr_s = {1, -2, 1, 0, 0, {0}, 0, 0};
static FILE _ph_fpool[FOPEN_MAX];   /* user-opened files */

#define stdin  (&_ph_stdin_s)
#define stdout (&_ph_stdout_s)
#define stderr (&_ph_stderr_s)

static FILE *fopen(const char *path, const char *mode) {
    FILE *fp = (FILE *)0;
    for (int i = 0; i < FOPEN_MAX; i++) {
        if (!_ph_fpool[i].used) { fp = &_ph_fpool[i]; break; }
    }
    if (!fp) { errno = EMFILE; return (FILE *)0; }
    fp->eof = 0; fp->err = 0; fp->rpos = 0; fp->rlen = 0;
    if (mode[0] == 'r') {
        fp->fd = fs_open(path); fp->writable = 0;
    } else if (mode[0] == 'w') {
        fp->fd = fs_creat(path); fp->writable = 1;
    } else if (mode[0] == 'a') {
        fp->fd = fs_open(path);
        if (fp->fd < 0) fp->fd = fs_creat(path);
        fp->writable = 1;
    } else { errno = EINVAL; return (FILE *)0; }
    if (fp->fd < 0) { errno = ENOENT; return (FILE *)0; }
    fp->used = 1;
    return fp;
}

static int fclose(FILE *fp) {
    if (!fp || !fp->used) return EOF;
    if (fp->fd >= 0) fs_close(fp->fd);
    fp->used = 0; fp->fd = -99;
    return 0;
}

static int fgetc(FILE *fp) {
    if (!fp || fp->eof || fp->err) return EOF;
    /* stdin: read one char from task's kernel stdin buffer via SYS_READ(fd=0) */
    if (fp->fd == -3) {
        unsigned char c = 0;
        long n = __syscall(SYS_READ, 0, (long)&c, 1);
        return (n == 1) ? (int)c : EOF;
    }
    if (fp->rpos >= fp->rlen) {
        fp->rpos = 0;
        fp->rlen = fs_read(fp->fd, fp->rbuf, BUFSIZ);
        if (fp->rlen <= 0) { fp->rlen = 0; fp->eof = 1; return EOF; }
    }
    return (unsigned char)fp->rbuf[fp->rpos++];
}

static int fputc(int c, FILE *fp) {
    if (!fp || !fp->writable) return EOF;
    char ch = (char)c;
    if      (fp->fd == -1) write(1, &ch, 1);
    else if (fp->fd == -2) write(2, &ch, 1);
    else fs_write(fp->fd, &ch, 1);
    return (unsigned char)ch;
}

static char *fgets(char *buf, int n, FILE *fp) {
    if (!buf || n <= 0 || !fp) return (char *)0;
    int i = 0;
    while (i < n - 1) {
        int c = fgetc(fp);
        if (c == EOF) { if (i == 0) return (char *)0; break; }
        buf[i++] = (char)c;
        if ((char)c == '\n') break;
    }
    buf[i] = '\0';
    return buf;
}

static int fputs(const char *s, FILE *fp) {
    if (!fp || !s) return EOF;
    while (*s) if (fputc((unsigned char)*s++, fp) == EOF) return EOF;
    return 0;
}

static inline int getchar(void) { return fgetc(stdin); }

static unsigned long fread(void *ptr, unsigned long sz, unsigned long cnt, FILE *fp) {
    if (!fp || !ptr || sz == 0) return 0;
    unsigned long total = sz * cnt;
    unsigned char *dst = (unsigned char *)ptr;
    unsigned long got = 0;
    while (got < total) {
        int c = fgetc(fp);
        if (c == EOF) break;
        dst[got++] = (unsigned char)c;
    }
    return sz ? got / sz : 0;
}

static unsigned long fwrite(const void *ptr, unsigned long sz,
                             unsigned long cnt, FILE *fp) {
    if (!fp || !ptr || sz == 0) return 0;
    unsigned long total = sz * cnt;
    const char *src = (const char *)ptr;
    if (fp->fd == -1) { write(1, src, (long)total); return cnt; }
    if (fp->fd == -2) { write(2, src, (long)total); return cnt; }
    int w = fs_write(fp->fd, src, (int)total);
    return (w > 0) ? (unsigned long)w / sz : 0;
}

static int fprintf(FILE *fp, const char *fmt, ...) {
    static char _fbuf[512];
    _va_list ap; _va_start(ap, fmt);
    int len = _ph_fmt(_fbuf, (int)sizeof(_fbuf), fmt, ap);
    _va_end(ap);
    if      (fp->fd == -1) write(1, _fbuf, (long)len);
    else if (fp->fd == -2) write(2, _fbuf, (long)len);
    else fs_write(fp->fd, _fbuf, len);
    return len;
}

static int  feof   (FILE *fp) { return fp ? fp->eof : 1; }
static int  ferror (FILE *fp) { return fp ? fp->err : 1; }
static void clearerr(FILE *fp) { if (fp) { fp->eof = 0; fp->err = 0; } }

static int fseek(FILE *fp, long offset, int whence) {
    if (!fp || fp->fd < 0) return -1;
    fp->rpos = fp->rlen = 0; fp->eof = 0;
    if (whence == SEEK_SET) return fs_seek(fp->fd, (int)offset);
    return -1;   /* SEEK_CUR / SEEK_END not implemented */
}

static long ftell(FILE *fp) {
    /* Approximate: only works for files not using the read buffer */
    (void)fp;
    return -1L;
}

static void rewind(FILE *fp) {
    if (fp && fp->fd >= 0) {
        fs_seek(fp->fd, 0);
        fp->rpos = fp->rlen = fp->eof = fp->err = 0;
    }
}

/* ── New syscalls: readdir / gettime / mmap ──────────────────────────────── */

#define SYS_READDIR 29
#define SYS_GETTIME 30
#define SYS_MMAP    31

/* Directory entry returned by fs_readdir() */
typedef struct {
    char     name[128];
    int      type;       /* 0 = file, 1 = directory */
    uint32_t size;       /* file size in bytes (0 for dirs) */
} phos_dirent_t;

/* List directory at `path` into `buf` (up to `max` entries).
 * Returns number of entries filled, or -1 on error. */
static inline int fs_readdir(const char *path, phos_dirent_t *buf, int max) {
    return (int)__syscall(SYS_READDIR, (long)path, (long)buf, (long)max);
}

/* Seconds elapsed since 2000-01-01 00:00:00 UTC (from CMOS RTC). */
static inline uint32_t phos_gettime(void) {
    return (uint32_t)(unsigned long long)__syscall(SYS_GETTIME, 0, 0, 0);
}

/* Allocate `size` bytes of anonymous RW memory outside the heap.
 * Returns the mapped user-space address, or NULL on failure. */
static inline void *phos_mmap(unsigned long size) {
    long ret = __syscall(SYS_MMAP, (long)size, 0, 0);
    return (ret < 0) ? (void *)0 : (void *)(unsigned long)ret;
}

/* Wait for a task to exit and retrieve its exit code.
 * tid = task ID returned by exec/spawn.  exit_code may be NULL.
 * Returns tid on success, -1 if not found. */
static inline int waitpid(int tid, int *exit_code) {
    return (int)__syscall(SYS_WAITPID, (long)tid,
                          exit_code ? (long)exit_code : 0, 0);
}

/* stat() wrapper — fills a vfs_stat_t-compatible struct (path/type/size/modified).
 * Using the same layout as kernel vfs_stat_t (128+4+4+4 = 140 bytes). */
typedef struct {
    char     path[128];
    int      type;       /* 0=file 1=dir */
    uint32_t size;
    uint32_t modified;   /* seconds since 2000-01-01 */
} phos_stat_t;

static inline int stat(const char *path, phos_stat_t *st) {
    return (int)__syscall(SYS_STAT, (long)path, (long)st, 0);
}


