#include <fb/fb.h>
#include <fb/fb_rect.h>
#include <stdint.h>
#include <stddef.h>
#include <kernel.h>    /* inb() */
#include <mm/pmm.h>    /* pmm_alloc_pages() */

#include <limine.h>

extern volatile struct limine_framebuffer_request framebuffer_request;

/* ── Module state ──────────────────────────────────────────────────────── */
static uint32_t *g_addr;
static uint32_t  g_w;
static uint32_t  g_h;
static uint32_t  g_pitch;
static int       g_ready;
static uint32_t *g_shadow = NULL;   /* full-screen RAM shadow; NULL = write direct to VRAM */

/* ── Optional fbcon backing buffer ──────────────────────────────────────── */
/* When set, fbcon writes to this RAM buffer instead of VRAM.  The WM blits  */
/* it to the real framebuffer at the window's current position each tick.    */
static uint32_t *g_fc_base   = NULL; /* NULL → write directly to VRAM      */
static uint32_t  g_fc_bpitch = 0;    /* bytes per row of backing buffer     */
static uint32_t  g_fc_bw     = 0;    /* backing buffer width  in pixels     */
static uint32_t  g_fc_bh     = 0;    /* backing buffer height in pixels     */
static int       g_fc_dirty  = 0;    /* set when buffer written; cleared by fbcon_take_dirty() */

/* ── Init ──────────────────────────────────────────────────────────────── */

void fb_init(void)
{
    if (framebuffer_request.response == NULL || framebuffer_request.response->framebuffer_count < 1) {
        return;
    }
    
    struct limine_framebuffer *fb = framebuffer_request.response->framebuffers[0];

    g_addr  = (uint32_t *)fb->address;
    g_w     = fb->width;
    g_h     = fb->height;
    g_pitch = fb->pitch;
    g_ready = 1;
}

/* ── Accessors ─────────────────────────────────────────────────────────── */

int      fb_ready (void) { return g_ready; }
uint32_t fb_width (void) { return g_w;     }
uint32_t fb_height(void) { return g_h;     }
uint32_t fb_pitch (void) { return g_pitch; }
void    *fb_addr  (void) { return g_addr;  }

/* Shadow accessors: return shadow buffer (packed w*4 pitch) when active,
/* Shadow accessors: return shadow buffer (packed w*4 pitch) when active,
 * otherwise fall back to the real VRAM base/pitch.                        */
void    *fb_render_buf  (void) { return g_shadow ? (void *)g_shadow : (void *)g_addr; }
uint32_t fb_render_pitch(void) { return g_shadow ? g_w * 4u : g_pitch; }

/* Allocate a full-screen RAM shadow.  Must be called after pmm_init().
 * Seeds the shadow by copying current VRAM content so the initial display
 * state is preserved.                                                     */
void fb_init_shadow(void)
{
    if (!g_ready || g_shadow) return;
    uint32_t pixels = g_w * g_h;
    uint32_t pages  = (pixels * 4u + 4095u) / 4096u;
    g_shadow = (uint32_t *)PHYS_TO_VIRT(pmm_alloc_pages((int)pages));
    if (!g_shadow) return;
    /* Seed shadow from current VRAM */
    for (uint32_t y = 0; y < g_h; y++) {
        const uint32_t *src = (const uint32_t *)((const uint8_t *)g_addr + y * g_pitch);
        uint32_t       *dst = g_shadow + y * g_w;
        for (uint32_t x = 0; x < g_w; x++) dst[x] = src[x];
    }
}

/* Copy shadow -> VRAM (optionally after waiting for vertical blank).
 * Does nothing when no shadow buffer has been allocated.                  */
void fb_flush(void)
{
    if (!g_shadow || !g_ready) return;
    /* Wait out current vsync, then wait for the next one to start */
    /* Wait out current vsync, then wait for the next one to start */
    /* Removed: VGA port 0x3DA vsync polling is invalid on UEFI GOP and hangs the OS */
    /* Transfer shadow -> VRAM one row at a time */
    for (uint32_t y = 0; y < g_h; y++) {
        const uint32_t *src = g_shadow + y * g_w;
        uint32_t       *dst = (uint32_t *)((uint8_t *)g_addr + y * g_pitch);
        uint32_t        w   = g_w;
        __asm__ volatile (
            "rep movsd"
            : "+D"(dst), "+S"(src), "+c"(w)
            :
            : "memory"
        );
    }
}

void fb_flush_rect(int x, int y, int w, int h)
{
    if (!g_shadow || !g_ready) return;
    if (!fb_clip_rect((int)g_w, (int)g_h, &x, &y, &w, &h)) return;

    for (int row = 0; row < h; row++) {
        uint32_t yy = (uint32_t)(y + row);
        const uint32_t *src = g_shadow + yy * g_w + (uint32_t)x;
        uint32_t *dst = (uint32_t *)((uint8_t *)g_addr + yy * g_pitch) + (uint32_t)x;
        uint32_t num = (uint32_t)w;
        __asm__ volatile (
            "rep movsd"
            : "+D"(dst), "+S"(src), "+c"(num)
            :
            : "memory"
        );
    }
}

/* ── Drawing ───────────────────────────────────────────────────────────── */

void fb_put_pixel(int x, int y, uint32_t color)
{
    if (!g_ready) return;
    if (x < 0 || y < 0 || (uint32_t)x >= g_w || (uint32_t)y >= g_h) return;
    if (g_shadow)
        g_shadow[(uint32_t)y * g_w + (uint32_t)x] = color;
    else
        *(uint32_t *)((uint8_t *)g_addr + (uint32_t)y * g_pitch + (uint32_t)x * 4) = color;
}

uint32_t fb_get_pixel(int x, int y)
{
    if (!g_ready || x < 0 || y < 0 || (uint32_t)x >= g_w || (uint32_t)y >= g_h)
        return 0;
    if (g_shadow)
        return g_shadow[(uint32_t)y * g_w + (uint32_t)x];
    return *(const uint32_t *)((const uint8_t *)g_addr + (uint32_t)y * g_pitch + (uint32_t)x * 4);
}

void fb_fill(uint32_t color)
{
    if (!g_ready) return;
    if (g_shadow) {
        uint32_t n = g_w * g_h;
        for (uint32_t i = 0; i < n; i++) g_shadow[i] = color;
    } else {
        for (uint32_t y = 0; y < g_h; y++) {
            uint32_t *row = (uint32_t *)((uint8_t *)g_addr + y * g_pitch);
            for (uint32_t x = 0; x < g_w; x++) row[x] = color;
        }
    }
}

void fb_fill_rect(int x, int y, int w, int h, uint32_t color)
{
    if (!g_ready) return;
    for (int ry = y; ry < y + h; ry++) {
        if (ry < 0 || (uint32_t)ry >= g_h) continue;
        uint32_t *row = g_shadow
            ? g_shadow + (uint32_t)ry * g_w
            : (uint32_t *)((uint8_t *)g_addr + (uint32_t)ry * g_pitch);
        for (int rx = x; rx < x + w; rx++) {
            if (rx < 0 || (uint32_t)rx >= g_w) continue;
            row[rx] = color;
        }
    }
}

void fb_draw_rect(int x, int y, int w, int h, uint32_t color)
{
    if (!g_ready) return;
    fb_fill_rect(x,       y,       w, 1, color);   /* top    */
    fb_fill_rect(x,       y+h-1,   w, 1, color);   /* bottom */
    fb_fill_rect(x,       y,       1, h, color);   /* left   */
    fb_fill_rect(x+w-1,   y,       1, h, color);   /* right  */
}

/* ── Framebuffer console (fbcon) ─────────────────────────────────────────── */
/*
 * Renders kprintf output directly to the VBE framebuffer as a scrolling
 * text console. Glyphs are drawn with the embedded 5×7 pixel bitmap font at
 * 2× scale (12×14 px per cell, 16 px line height) in Catppuccin Mocha colours.
 */

#define FC_SCALE   2
#define FC_CW      ((5 + 1) * FC_SCALE)   /* 12 px wide per cell  */
#define FC_CH      (7 * FC_SCALE)          /* 14 px tall per cell  */
#define FC_LH      (FC_CH + 2 * FC_SCALE)  /* 16 px per line       */

static uint32_t s_fc_fg = 0xFFCDD6F4U;   /* Catppuccin text (runtime) */
static uint32_t s_fc_bg = 0xFF1E1E2EU;   /* Catppuccin base (runtime) */

/* 5×7 bitmap font, ASCII 0x20–0x7E.  Each entry: 5 column bytes,
 * bit 0 of each byte = top row.                                    */
static const uint8_t s_fc_font[][5] = {
    {0x00,0x00,0x00,0x00,0x00}, /* ' ' */
    {0x00,0x00,0x5F,0x00,0x00}, /* !   */ {0x00,0x07,0x00,0x07,0x00}, /* "   */
    {0x14,0x7F,0x14,0x7F,0x14}, /* #   */ {0x24,0x2A,0x7F,0x2A,0x12}, /* $   */
    {0x23,0x13,0x08,0x64,0x62}, /* %   */ {0x36,0x49,0x55,0x22,0x50}, /* &   */
    {0x00,0x05,0x03,0x00,0x00}, /* '   */ {0x00,0x1C,0x22,0x41,0x00}, /* (   */
    {0x00,0x41,0x22,0x1C,0x00}, /* )   */ {0x14,0x08,0x3E,0x08,0x14}, /* *   */
    {0x08,0x08,0x3E,0x08,0x08}, /* +   */ {0x00,0x50,0x30,0x00,0x00}, /* ,   */
    {0x08,0x08,0x08,0x08,0x08}, /* -   */ {0x00,0x60,0x60,0x00,0x00}, /* .   */
    {0x20,0x10,0x08,0x04,0x02}, /* /   */ {0x3E,0x51,0x49,0x45,0x3E}, /* 0   */
    {0x00,0x42,0x7F,0x40,0x00}, /* 1   */ {0x42,0x61,0x51,0x49,0x46}, /* 2   */
    {0x21,0x41,0x45,0x4B,0x31}, /* 3   */ {0x18,0x14,0x12,0x7F,0x10}, /* 4   */
    {0x27,0x45,0x45,0x45,0x39}, /* 5   */ {0x3C,0x4A,0x49,0x49,0x30}, /* 6   */
    {0x01,0x71,0x09,0x05,0x03}, /* 7   */ {0x36,0x49,0x49,0x49,0x36}, /* 8   */
    {0x06,0x49,0x49,0x29,0x1E}, /* 9   */ {0x00,0x36,0x36,0x00,0x00}, /* :   */
    {0x00,0x56,0x36,0x00,0x00}, /* ;   */ {0x08,0x14,0x22,0x41,0x00}, /* <   */
    {0x14,0x14,0x14,0x14,0x14}, /* =   */ {0x00,0x41,0x22,0x14,0x08}, /* >   */
    {0x02,0x01,0x51,0x09,0x06}, /* ?   */ {0x32,0x49,0x79,0x41,0x3E}, /* @   */
    {0x7E,0x11,0x11,0x11,0x7E}, /* A   */ {0x7F,0x49,0x49,0x49,0x36}, /* B   */
    {0x3E,0x41,0x41,0x41,0x22}, /* C   */ {0x7F,0x41,0x41,0x22,0x1C}, /* D   */
    {0x7F,0x49,0x49,0x49,0x41}, /* E   */ {0x7F,0x09,0x09,0x09,0x01}, /* F   */
    {0x3E,0x41,0x49,0x49,0x7A}, /* G   */ {0x7F,0x08,0x08,0x08,0x7F}, /* H   */
    {0x00,0x41,0x7F,0x41,0x00}, /* I   */ {0x20,0x40,0x41,0x3F,0x01}, /* J   */
    {0x7F,0x08,0x14,0x22,0x41}, /* K   */ {0x7F,0x40,0x40,0x40,0x40}, /* L   */
    {0x7F,0x02,0x0C,0x02,0x7F}, /* M   */ {0x7F,0x04,0x08,0x10,0x7F}, /* N   */
    {0x3E,0x41,0x41,0x41,0x3E}, /* O   */ {0x7F,0x09,0x09,0x09,0x06}, /* P   */
    {0x3E,0x41,0x51,0x21,0x5E}, /* Q   */ {0x7F,0x09,0x19,0x29,0x46}, /* R   */
    {0x46,0x49,0x49,0x49,0x31}, /* S   */ {0x01,0x01,0x7F,0x01,0x01}, /* T   */
    {0x3F,0x40,0x40,0x40,0x3F}, /* U   */ {0x1F,0x20,0x40,0x20,0x1F}, /* V   */
    {0x3F,0x40,0x38,0x40,0x3F}, /* W   */ {0x63,0x14,0x08,0x14,0x63}, /* X   */
    {0x07,0x08,0x70,0x08,0x07}, /* Y   */ {0x61,0x51,0x49,0x45,0x43}, /* Z   */
    {0x00,0x7F,0x41,0x41,0x00}, /* [   */ {0x02,0x04,0x08,0x10,0x20}, /* \   */
    {0x00,0x41,0x41,0x7F,0x00}, /* ]   */ {0x04,0x02,0x01,0x02,0x04}, /* ^   */
    {0x40,0x40,0x40,0x40,0x40}, /* _   */ {0x00,0x01,0x02,0x04,0x00}, /* `   */
    {0x20,0x54,0x54,0x54,0x78}, /* a   */ {0x7F,0x48,0x44,0x44,0x38}, /* b   */
    {0x38,0x44,0x44,0x44,0x20}, /* c   */ {0x38,0x44,0x44,0x48,0x7F}, /* d   */
    {0x38,0x54,0x54,0x54,0x18}, /* e   */ {0x08,0x7E,0x09,0x01,0x02}, /* f   */
    {0x0C,0x52,0x52,0x52,0x3E}, /* g   */ {0x7F,0x08,0x04,0x04,0x78}, /* h   */
    {0x00,0x44,0x7D,0x40,0x00}, /* i   */ {0x20,0x40,0x44,0x3D,0x00}, /* j   */
    {0x7F,0x10,0x28,0x44,0x00}, /* k   */ {0x00,0x41,0x7F,0x40,0x00}, /* l   */
    {0x7C,0x04,0x18,0x04,0x78}, /* m   */ {0x7C,0x08,0x04,0x04,0x78}, /* n   */
    {0x38,0x44,0x44,0x44,0x38}, /* o   */ {0x7C,0x14,0x14,0x14,0x08}, /* p   */
    {0x08,0x14,0x14,0x18,0x7C}, /* q   */ {0x7C,0x08,0x04,0x04,0x08}, /* r   */
    {0x48,0x54,0x54,0x54,0x20}, /* s   */ {0x04,0x3F,0x44,0x40,0x20}, /* t   */
    {0x3C,0x40,0x40,0x40,0x3C}, /* u   */ {0x1C,0x20,0x40,0x20,0x1C}, /* v   */
    {0x3C,0x40,0x30,0x40,0x3C}, /* w   */ {0x44,0x28,0x10,0x28,0x44}, /* x   */
    {0x0C,0x50,0x50,0x50,0x3C}, /* y   */ {0x44,0x64,0x54,0x4C,0x44}, /* z   */
    {0x00,0x08,0x36,0x41,0x00}, /* {   */ {0x00,0x00,0x7F,0x00,0x00}, /* |   */
    {0x00,0x41,0x36,0x08,0x00}, /* }   */ {0x10,0x08,0x08,0x10,0x08}, /* ~   */
};

static int s_fc_col   = 0;
static int s_fc_row   = 0;
static int s_fc_y_off = 0;   /* pixel Y where the terminal panel starts */
static int s_fc_x_off = 0;   /* pixel X where the terminal panel starts */
static int s_fc_vw    = 0;   /* viewport width  (0 = full screen width)  */
static int s_fc_vh    = 0;   /* viewport height (0 = full height - y_off) */
static int s_fc_cursor_vis = 0;

static int fc_term_w(void) { return (s_fc_vw > 0) ? s_fc_vw : (int)g_w; }
static int fc_term_h(void) { return (s_fc_vh > 0) ? s_fc_vh : (int)g_h - s_fc_y_off; }
static int fc_cols(void)   { return g_ready ? fc_term_w() / FC_CW : 0; }
static int fc_rows(void)   { return g_ready ? fc_term_h() / FC_LH : 0; }

static void fc_put_pixel(int x, int y, uint32_t col) {
    uint32_t *base  = g_fc_base ? g_fc_base   : (g_shadow ? g_shadow : g_addr);
    uint32_t  pitch = g_fc_base ? g_fc_bpitch : (g_shadow ? g_w * 4 : g_pitch);
    uint32_t  bw    = g_fc_base ? g_fc_bw     : g_w;
    uint32_t  bh    = g_fc_base ? g_fc_bh     : g_h;
    if ((uint32_t)x < bw && (uint32_t)y < bh) {
        *(uint32_t *)((uint8_t *)base + (uint32_t)y * pitch + (uint32_t)x * 4) = col;
        if (g_fc_base) g_fc_dirty = 1;
    }
}

static void fc_draw_char(int col, int row, char c) {
    int px = s_fc_x_off + col * FC_CW;
    int py = s_fc_y_off + row * FC_LH;
    /* Clear cell */
    for (int dy = 0; dy < FC_LH; dy++)
        for (int dx = 0; dx < FC_CW; dx++)
            fc_put_pixel(px + dx, py + dy, s_fc_bg);
    if (c < 0x20 || c > 0x7E) return;
    const uint8_t *glyph = s_fc_font[(uint8_t)(c - 0x20)];
    for (int ci = 0; ci < 5; ci++) {
        uint8_t bits = glyph[ci];
        for (int ri = 0; ri < 7; ri++) {
            if (!(bits & (1u << ri))) continue;
            for (int sy = 0; sy < FC_SCALE; sy++)
            for (int sx = 0; sx < FC_SCALE; sx++)
                fc_put_pixel(px + ci * FC_SCALE + sx,
                             py + ri * FC_SCALE + sy, s_fc_fg);
        }
    }
}

/* Forward declaration for use inside fc_scroll */
void fbcon_draw_cursor(int show);

static void fc_scroll(void) {
    if (s_fc_cursor_vis) fbcon_draw_cursor(0);  /* erase cursor before scroll */
    if (g_fc_base) g_fc_dirty = 1;
    uint32_t *base  = g_fc_base ? g_fc_base   : (g_shadow ? g_shadow : g_addr);
    uint32_t  pitch = g_fc_base ? g_fc_bpitch : (g_shadow ? g_w * 4 : g_pitch);
    uint32_t  bw    = g_fc_base ? g_fc_bw     : g_w;
    uint32_t  bh    = g_fc_base ? g_fc_bh     : g_h;
    uint32_t row_h  = (uint32_t)FC_LH;
    uint32_t copy_h = (uint32_t)((fc_rows() - 1) * FC_LH);
    uint32_t ybase  = (uint32_t)s_fc_y_off;
    uint32_t xstart = (uint32_t)s_fc_x_off;
    uint32_t xend   = xstart + (uint32_t)fc_term_w();
    for (uint32_t y = 0; y < copy_h; y++) {
        uint32_t *dst = (uint32_t *)((uint8_t *)base + (ybase + y)          * pitch);
        uint32_t *src = (uint32_t *)((uint8_t *)base + (ybase + y + row_h) * pitch);
        for (uint32_t x = xstart; x < xend && x < bw; x++) dst[x] = src[x];
    }
    for (uint32_t y = copy_h; y < copy_h + row_h && ybase + y < bh; y++) {
        uint32_t *line = (uint32_t *)((uint8_t *)base + (ybase + y) * pitch);
        for (uint32_t x = xstart; x < xend && x < bw; x++) line[x] = s_fc_bg;
    }
    s_fc_row = fc_rows() - 1;
}

void fbcon_set_fg(uint32_t fg) { s_fc_fg = fg; }

/* ── Cursor blink ──────────────────────────────────────────────────────── */

void fbcon_draw_cursor(int show) {
    if (!g_ready) return;
    /* Underline cursor: 2 rows just below the last glyph row in the cell */
    int px  = s_fc_x_off + s_fc_col * FC_CW;
    int py  = s_fc_y_off + s_fc_row * FC_LH + FC_CH;
    uint32_t col = show ? s_fc_fg : s_fc_bg;
    for (int dx = 0; dx < FC_CW - 1; dx++) {
        fc_put_pixel(px + dx, py,     col);
        fc_put_pixel(px + dx, py + 1, col);
    }
    s_fc_cursor_vis = show;
    if (g_fc_base) g_fc_dirty = 1;
}

void fbcon_cursor_tick(uint64_t ticks, int focused) {
    if (!g_ready) return;
    /* Blink at ~2 Hz: toggle every 25 ticks (0.25 s at 100 Hz) */
    int should_show = focused && (int)((ticks / 25) & 1u);
    if (should_show != s_fc_cursor_vis)
        fbcon_draw_cursor(should_show);
}

void fbcon_set_colors(uint32_t fg, uint32_t bg)
{
    s_fc_fg = fg;
    s_fc_bg = bg;
    if (!g_ready) return;
    if (g_fc_base) {
        g_fc_dirty = 1;
        uint32_t n = g_fc_bw * g_fc_bh;
        for (uint32_t i = 0; i < n; i++) g_fc_base[i] = bg;
    } else {
        fb_fill_rect(s_fc_x_off, s_fc_y_off, fc_term_w(), fc_term_h(), bg);
    }
    s_fc_col = 0;
    s_fc_row = 0;
}

void fbcon_set_viewport(int x, int y, int w, int h)
{
    s_fc_x_off = x;
    s_fc_y_off = y;
    s_fc_vw    = w;
    s_fc_vh    = h;
    s_fc_col   = 0;
    s_fc_row   = 0;
    if (!g_ready) return;
    if (g_fc_base) {
        g_fc_dirty = 1;
        uint32_t n = g_fc_bw * g_fc_bh;
        for (uint32_t i = 0; i < n; i++) g_fc_base[i] = s_fc_bg;
    } else {
        fb_fill_rect(x, y, fc_term_w(), fc_term_h(), s_fc_bg);
    }
}

void fbcon_set_y_offset(int y_off)
{
    fbcon_set_viewport(0, y_off, 0, 0);
}

void fbcon_clear(void)
{
    if (!g_ready) return;
    if (g_fc_base) {
        g_fc_dirty = 1;
        uint32_t n = g_fc_bw * g_fc_bh;
        for (uint32_t i = 0; i < n; i++) g_fc_base[i] = s_fc_bg;
    } else {
        fb_fill_rect(s_fc_x_off, s_fc_y_off, fc_term_w(), fc_term_h(), s_fc_bg);
    }
    s_fc_col = 0;
    s_fc_row = 0;
}

void fbcon_set_buffer(uint32_t *buf, uint32_t w, uint32_t h)
{
    g_fc_base   = buf;
    g_fc_bpitch = w * 4u;
    g_fc_bw     = w;
    g_fc_bh     = h;
    s_fc_col    = 0;
    s_fc_row    = 0;
    if (buf) {
        uint32_t n = w * h;
        for (uint32_t i = 0; i < n; i++) buf[i] = s_fc_bg;
    }
    g_fc_dirty = 1;
}

int fbcon_take_dirty(void)
{
    int d = g_fc_dirty;
    g_fc_dirty = 0;
    return d;
}

/* Wait until the next vertical blank (VGA input-status register 1, port 0x3DA).
 * Bit 3 is the vsync pulse.  We wait for any current pulse to end, then for
 * the next one to start.  A max-iteration guard prevents hanging on hardware
 * where vsync is not wired (e.g. some QEMU configurations). */
void fb_wait_vsync(void)
{
    /* Exit any current blanking interval */
    /* Removed: VGA port 0x3DA vsync polling is invalid on UEFI GOP and hangs the OS */
    /* Wait for next blanking interval to begin */
}

/* Draw a string at (x,y) using the built-in bitmap font (FC_SCALE×).    */
/* Does NOT affect fbcon cursor state. Safe to call from wm code.         */
void fb_draw_str(int x, int y, const char *s, uint32_t fg, uint32_t bg)
{
    if (!g_ready || !s) return;
    for (; *s; s++, x += FC_CW) {
        for (int dy = 0; dy < FC_CH; dy++)
            for (int dx = 0; dx < FC_CW; dx++)
                fb_put_pixel(x + dx, y + dy, bg);
        char c = *s;
        if (c < 0x20 || c > 0x7E) continue;
        const uint8_t *glyph = s_fc_font[(uint8_t)(c - 0x20)];
        for (int ci = 0; ci < 5; ci++) {
            uint8_t bits = glyph[ci];
            for (int ri = 0; ri < 7; ri++) {
                if (!(bits & (1u << ri))) continue;
                for (int sy = 0; sy < FC_SCALE; sy++)
                for (int sx = 0; sx < FC_SCALE; sx++)
                    fb_put_pixel(x + ci*FC_SCALE + sx,
                                 y + ri*FC_SCALE + sy, fg);
            }
        }
    }
}

void fbcon_putchar(char c)
{
    if (!g_ready) return;
    int cols = fc_cols();
    int rows = fc_rows();
    switch (c) {
    case '\n':
        s_fc_col = 0;
        if (++s_fc_row >= rows) fc_scroll();
        break;
    case '\r':
        s_fc_col = 0;
        break;
    case '\f':
        fbcon_clear();
        break;
    case '\b':
        if (s_fc_col > 0) { s_fc_col--; fc_draw_char(s_fc_col, s_fc_row, ' '); }
        break;
    case '\t': {
        int next = (s_fc_col + 8) & ~7;
        if (next > cols) next = cols;
        while (s_fc_col < next) fc_draw_char(s_fc_col++, s_fc_row, ' ');
        break;
    }
    default:
        if ((uint8_t)c < 0x20) break;
        fc_draw_char(s_fc_col, s_fc_row, c);
        if (++s_fc_col >= cols) {
            s_fc_col = 0;
            if (++s_fc_row >= rows) fc_scroll();
        }
        break;
    }
}
