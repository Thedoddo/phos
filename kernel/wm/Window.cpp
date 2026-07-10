/*
 * Window.cpp — Window class implementation.
 *
 * Contains: pixel helpers, 5×7 bitmap font, chrome draw, hit-test.
 */

extern "C" {
#include <mm/pmm.h>
#include <kernel.h>
}

#include "Window.hpp"

/* ── Static member initialisation ────────────────────────────────────────── */

int Window::s_next_id = 1;

/* Runtime accent colours: Primary / Secondary / Tertiary */
/* Scheme colours derived from base accent (updated by Desktop::apply_base_color).
 * Defaults pre-computed for Green (#A6E3A1) as base. */
static uint32_t s_tb_focused   = 0xFF3E553Cu; /* col_scale(green, 3, 8) */
static uint32_t s_tb_unfocused = 0xFF293828u; /* col_scale(green, 2, 8) */
static uint32_t s_brd_focused  = 0xFF678E64u; /* col_scale(green, 5, 8) */
static uint32_t s_maximize_col = 0xFFA6E3A1u; /* full green */

void Window::set_scheme(uint32_t tb_foc, uint32_t tb_unfoc,
                        uint32_t brd_foc, uint32_t maximize) {
    s_tb_focused   = tb_foc;
    s_tb_unfocused = tb_unfoc;
    s_brd_focused  = brd_foc;
    s_maximize_col = maximize;
}

/* ── Constructor / destructor ────────────────────────────────────────────── */

static void safe_strcpy(char *dst, const char *src, int maxlen) {
    if (!src) { dst[0] = '\0'; return; }
    int i = 0;
    while (i < maxlen - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

Window::Window(const char *title, int x, int y, int w, int h,
               bool alloc_pixels)
    : m_id(s_next_id++), m_x(x), m_y(y), m_w(w), m_h(h)
{
    safe_strcpy(m_title, title, 48);

    if (alloc_pixels && w > 0 && h > 0) {
        uint32_t bytes = (uint32_t)w * (uint32_t)h * 4u;
        m_pages  = (bytes + 4095u) / 4096u;
        m_pixels = (uint32_t *)PHYS_TO_VIRT(pmm_alloc_pages((int)m_pages));
        if (!m_pixels) {
            m_pages = 0;
            kprintf("[WM] Window: pmm_alloc_pages failed for %dx%d\n", w, h);
        } else {
            m_buf_w = w;
            m_buf_h = h;
        }
    }
}

Window::~Window() {
    if (m_pixels && m_pages) {
        pmm_free_pages((void *)VIRT_TO_PHYS(m_pixels), (uint64_t)m_pages);
        m_pixels = nullptr;
        m_pages  = 0;
    }
}

/* ── Hit testing ─────────────────────────────────────────────────────────── */

Window::Zone Window::hit_test(int mx, int my) const {
    /* Close button: circle at (x+14, y+DECO_H/2) radius 9 */
    {
        int dx = mx - (m_x + 14);
        int dy = my - (m_y + DECO_H / 2);
        if (dx * dx + dy * dy <= 9 * 9) return Zone::CloseBtn;
    }
    /* Maximize button: green circle at (x+46, y+DECO_H/2) radius 9 */
    {
        int dx = mx - (m_x + 46);
        int dy = my - (m_y + DECO_H / 2);
        if (dx * dx + dy * dy <= 9 * 9) return Zone::MaximizeBtn;
    }

    /* Titlebar strip */
    if (mx >= m_x && mx < m_x + m_w &&
        my >= m_y && my < m_y + DECO_H)
        return Zone::Titlebar;

    /* Resize grip: bottom-right 10×10 corner (not available when fullscreen) */
    if (!m_fullscreen &&
        mx >= m_x + m_w - 10 && mx < m_x + m_w &&
        my >= m_y + DECO_H + m_h - 10 && my < m_y + DECO_H + m_h)
        return Zone::ResizeBR;

    /* Content area */
    if (mx >= m_x && mx < m_x + m_w &&
        my >= m_y + DECO_H && my < m_y + DECO_H + m_h)
        return Zone::Content;

    return Zone::None;
}

/* ── Pixel helpers ───────────────────────────────────────────────────────── */

void Window::hline(uint32_t *fb, int fw, int fh,
                   int x, int y, int len, uint32_t col) {
    if (y < 0 || y >= fh) return;
    int x0 = x < 0 ? 0 : x;
    int x1 = x + len; if (x1 > fw) x1 = fw;
    for (int i = x0; i < x1; i++) fb[y * fw + i] = col;
}

void Window::vline(uint32_t *fb, int fw, int fh,
                   int x, int y, int len, uint32_t col) {
    if (x < 0 || x >= fw) return;
    int y0 = y < 0 ? 0 : y;
    int y1 = y + len; if (y1 > fh) y1 = fh;
    for (int i = y0; i < y1; i++) fb[i * fw + x] = col;
}

void Window::fill(uint32_t *fb, int fw, int fh,
                  int x, int y, int w, int h, uint32_t col) {
    for (int r = 0; r < h; r++)
        hline(fb, fw, fh, x, y + r, w, col);
}

void Window::circle(uint32_t *fb, int fw, int fh,
                    int cx, int cy, int r, uint32_t col) {
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
            if (dx * dx + dy * dy <= r * r)
                set_px(fb, fw, fh, cx + dx, cy + dy, col);
}

/* ── 5×7 bitmap font (ASCII 0x20–0x7E) ──────────────────────────────────── */
/* One entry per glyph: 5 bytes, each byte = one column, bit 0 = top row.   */

const uint8_t Window::s_font[][5] = {
    {0x00,0x00,0x00,0x00,0x00}, /* 0x20 ' ' */
    {0x00,0x00,0x5F,0x00,0x00}, /* !  */  {0x00,0x07,0x00,0x07,0x00}, /* "  */
    {0x14,0x7F,0x14,0x7F,0x14}, /* #  */  {0x24,0x2A,0x7F,0x2A,0x12}, /* $  */
    {0x23,0x13,0x08,0x64,0x62}, /* %  */  {0x36,0x49,0x55,0x22,0x50}, /* &  */
    {0x00,0x05,0x03,0x00,0x00}, /* '  */  {0x00,0x1C,0x22,0x41,0x00}, /* (  */
    {0x00,0x41,0x22,0x1C,0x00}, /* )  */  {0x14,0x08,0x3E,0x08,0x14}, /* *  */
    {0x08,0x08,0x3E,0x08,0x08}, /* +  */  {0x00,0x50,0x30,0x00,0x00}, /* ,  */
    {0x08,0x08,0x08,0x08,0x08}, /* -  */  {0x00,0x60,0x60,0x00,0x00}, /* .  */
    {0x20,0x10,0x08,0x04,0x02}, /* /  */  {0x3E,0x51,0x49,0x45,0x3E}, /* 0  */
    {0x00,0x42,0x7F,0x40,0x00}, /* 1  */  {0x42,0x61,0x51,0x49,0x46}, /* 2  */
    {0x21,0x41,0x45,0x4B,0x31}, /* 3  */  {0x18,0x14,0x12,0x7F,0x10}, /* 4  */
    {0x27,0x45,0x45,0x45,0x39}, /* 5  */  {0x3C,0x4A,0x49,0x49,0x30}, /* 6  */
    {0x01,0x71,0x09,0x05,0x03}, /* 7  */  {0x36,0x49,0x49,0x49,0x36}, /* 8  */
    {0x06,0x49,0x49,0x29,0x1E}, /* 9  */  {0x00,0x36,0x36,0x00,0x00}, /* :  */
    {0x00,0x56,0x36,0x00,0x00}, /* ;  */  {0x08,0x14,0x22,0x41,0x00}, /* <  */
    {0x14,0x14,0x14,0x14,0x14}, /* =  */  {0x00,0x41,0x22,0x14,0x08}, /* >  */
    {0x02,0x01,0x51,0x09,0x06}, /* ?  */  {0x32,0x49,0x79,0x41,0x3E}, /* @  */
    {0x7E,0x11,0x11,0x11,0x7E}, /* A  */  {0x7F,0x49,0x49,0x49,0x36}, /* B  */
    {0x3E,0x41,0x41,0x41,0x22}, /* C  */  {0x7F,0x41,0x41,0x22,0x1C}, /* D  */
    {0x7F,0x49,0x49,0x49,0x41}, /* E  */  {0x7F,0x09,0x09,0x09,0x01}, /* F  */
    {0x3E,0x41,0x49,0x49,0x7A}, /* G  */  {0x7F,0x08,0x08,0x08,0x7F}, /* H  */
    {0x00,0x41,0x7F,0x41,0x00}, /* I  */  {0x20,0x40,0x41,0x3F,0x01}, /* J  */
    {0x7F,0x08,0x14,0x22,0x41}, /* K  */  {0x7F,0x40,0x40,0x40,0x40}, /* L  */
    {0x7F,0x02,0x0C,0x02,0x7F}, /* M  */  {0x7F,0x04,0x08,0x10,0x7F}, /* N  */
    {0x3E,0x41,0x41,0x41,0x3E}, /* O  */  {0x7F,0x09,0x09,0x09,0x06}, /* P  */
    {0x3E,0x41,0x51,0x21,0x5E}, /* Q  */  {0x7F,0x09,0x19,0x29,0x46}, /* R  */
    {0x46,0x49,0x49,0x49,0x31}, /* S  */  {0x01,0x01,0x7F,0x01,0x01}, /* T  */
    {0x3F,0x40,0x40,0x40,0x3F}, /* U  */  {0x1F,0x20,0x40,0x20,0x1F}, /* V  */
    {0x3F,0x40,0x38,0x40,0x3F}, /* W  */  {0x63,0x14,0x08,0x14,0x63}, /* X  */
    {0x07,0x08,0x70,0x08,0x07}, /* Y  */  {0x61,0x51,0x49,0x45,0x43}, /* Z  */
    {0x00,0x7F,0x41,0x41,0x00}, /* [  */  {0x02,0x04,0x08,0x10,0x20}, /* \  */
    {0x00,0x41,0x41,0x7F,0x00}, /* ]  */  {0x04,0x02,0x01,0x02,0x04}, /* ^  */
    {0x40,0x40,0x40,0x40,0x40}, /* _  */  {0x00,0x01,0x02,0x04,0x00}, /* `  */
    {0x20,0x54,0x54,0x54,0x78}, /* a  */  {0x7F,0x48,0x44,0x44,0x38}, /* b  */
    {0x38,0x44,0x44,0x44,0x20}, /* c  */  {0x38,0x44,0x44,0x48,0x7F}, /* d  */
    {0x38,0x54,0x54,0x54,0x18}, /* e  */  {0x08,0x7E,0x09,0x01,0x02}, /* f  */
    {0x0C,0x52,0x52,0x52,0x3E}, /* g  */  {0x7F,0x08,0x04,0x04,0x78}, /* h  */
    {0x00,0x44,0x7D,0x40,0x00}, /* i  */  {0x20,0x40,0x44,0x3D,0x00}, /* j  */
    {0x7F,0x10,0x28,0x44,0x00}, /* k  */  {0x00,0x41,0x7F,0x40,0x00}, /* l  */
    {0x7C,0x04,0x18,0x04,0x78}, /* m  */  {0x7C,0x08,0x04,0x04,0x78}, /* n  */
    {0x38,0x44,0x44,0x44,0x38}, /* o  */  {0x7C,0x14,0x14,0x14,0x08}, /* p  */
    {0x08,0x14,0x14,0x18,0x7C}, /* q  */  {0x7C,0x08,0x04,0x04,0x08}, /* r  */
    {0x48,0x54,0x54,0x54,0x20}, /* s  */  {0x04,0x3F,0x44,0x40,0x20}, /* t  */
    {0x3C,0x40,0x40,0x40,0x3C}, /* u  */  {0x1C,0x20,0x40,0x20,0x1C}, /* v  */
    {0x3C,0x40,0x30,0x40,0x3C}, /* w  */  {0x44,0x28,0x10,0x28,0x44}, /* x  */
    {0x0C,0x50,0x50,0x50,0x3C}, /* y  */  {0x44,0x64,0x54,0x4C,0x44}, /* z  */
    {0x00,0x08,0x36,0x41,0x00}, /* {  */  {0x00,0x00,0x7F,0x00,0x00}, /* |  */
    {0x00,0x41,0x36,0x08,0x00}, /* }  */  {0x10,0x08,0x08,0x10,0x08}, /* ~  */
};

void Window::draw_char(uint32_t *fb, int fw, int fh,
                       int px, int py, char c, int scale, uint32_t col) {
    if (c < 0x20 || c > 0x7E) return;
    const uint8_t *g = s_font[(int)(c - 0x20)];
    for (int ci = 0; ci < 5; ci++) {
        uint8_t bits = g[ci];
        for (int row = 0; row < 7; row++) {
            if (bits & (1u << row)) {
                for (int sy = 0; sy < scale; sy++)
                for (int sx = 0; sx < scale; sx++)
                    set_px(fb, fw, fh,
                           px + ci * scale + sx,
                           py + row * scale + sy, col);
            }
        }
    }
}

void Window::draw_str(uint32_t *fb, int fw, int fh,
                      int x, int y, const char *s, int scale, uint32_t col) {
    for (; *s; s++) {
        draw_char(fb, fw, fh, x, y, *s, scale, col);
        x += (5 + 1) * scale;
    }
}

/* ── Chrome + content render ─────────────────────────────────────────────── */

void Window::draw(uint32_t *fb, int fw, int fh) const {
    if (!m_visible) return;

    int x  = m_x;
    int y  = m_y;
    int w  = m_w;
    int h  = m_h;
    int dh = DECO_H;

    /* 1-px outer border */
    uint32_t brd = m_focused ? s_brd_focused : WC_SURFACE0;
    hline(fb, fw, fh, x - 1, y - 1,      w + 2, brd);   /* top    */
    hline(fb, fw, fh, x - 1, y + dh + h, w + 2, brd);   /* bottom */
    vline(fb, fw, fh, x - 1, y - 1, dh + h + 2, brd);   /* left   */
    vline(fb, fw, fh, x + w, y - 1, dh + h + 2, brd);   /* right  */

    /* Title bar fill — derived from base accent */
    uint32_t tb = m_focused ? s_tb_focused : s_tb_unfocused;
    fill(fb, fw, fh, x, y, w, dh, tb);

    /* Separator — visible divider below coloured titlebar */
    hline(fb, fw, fh, x, y + dh, w, m_focused ? s_brd_focused : WC_SURFACE1);

    /* Traffic lights */
    int ball_y = y + dh / 2;
    circle(fb, fw, fh, x + 14, ball_y, 6, WC_RED);
    circle(fb, fw, fh, x + 30, ball_y, 6, WC_YELLOW);
    circle(fb, fw, fh, x + 46, ball_y, 6, s_maximize_col);

    /* X symbol on close button */
    for (int d = -3; d <= 3; d++) {
        set_px(fb, fw, fh, x + 14 + d, ball_y + d, 0xFF000000u);
        set_px(fb, fw, fh, x + 14 + d, ball_y - d, 0xFF000000u);
    }

    /* Square symbol on maximize/restore button (green circle) */
    if (m_fullscreen) {
        /* Restore: two overlapping small squares (offset) */
        for (int d = -2; d <= 2; d++) {
            set_px(fb, fw, fh, x + 46 + d, ball_y - 3, 0xFF000000u);
            set_px(fb, fw, fh, x + 46 - 3, ball_y + d, 0xFF000000u);
            set_px(fb, fw, fh, x + 46 + d, ball_y + 1, 0xFF000000u);
            set_px(fb, fw, fh, x + 46 + 3, ball_y + d - 2, 0xFF000000u);
        }
    } else {
        /* Maximize: unfilled square */
        for (int d = -3; d <= 3; d++) {
            set_px(fb, fw, fh, x + 46 + d, ball_y - 3, 0xFF000000u);
            set_px(fb, fw, fh, x + 46 + d, ball_y + 3, 0xFF000000u);
            set_px(fb, fw, fh, x + 46 - 3, ball_y + d, 0xFF000000u);
            set_px(fb, fw, fh, x + 46 + 3, ball_y + d, 0xFF000000u);
        }
    }

    /* Title text (scale-2 → 10×14px) */
    uint32_t tc = m_focused ? WC_TEXT : WC_SUBTEXT;
    draw_str(fb, fw, fh, x + 64, y + (dh - 14) / 2, m_title, 2, tc);

    /* Content blit — use m_buf_w/h to avoid reading past old buffer during resize */
    if (!m_pixels) return;
    int blit_w = (m_buf_w > 0 && m_buf_w < m_w) ? m_buf_w : m_w;
    int blit_h = (m_buf_h > 0 && m_buf_h < m_h) ? m_buf_h : m_h;

    if (m_w > blit_w) fill(fb, fw, fh, x + blit_w, y + dh, m_w - blit_w, m_h, WC_BASE);
    if (m_h > blit_h) fill(fb, fw, fh, x, y + dh + blit_h, blit_w, m_h - blit_h, WC_BASE);

    int stride = (m_buf_w > 0) ? m_buf_w : m_w;  /* buffer row stride */
    for (int row = 0; row < blit_h; row++) {
        int dy = y + dh + row;
        if (dy < 0 || dy >= fh) continue;
        const uint32_t *src = m_pixels + row * stride;
        uint32_t       *dst = fb + dy * fw;
        for (int col = 0; col < blit_w; col++) {
            int dx = x + col;
            if (dx < 0 || dx >= fw) continue;
            dst[dx] = src[col];
        }
    }

    /* Resize grip: 3 dots at bottom-right corner of content area */
    if (!m_fullscreen) {
        int gx = x + w - 2, gy = y + dh + h - 2;
        uint32_t gc = WC_SURFACE1;
        set_px(fb, fw, fh, gx,     gy,     gc);
        set_px(fb, fw, fh, gx - 3, gy,     gc);
        set_px(fb, fw, fh, gx,     gy - 3, gc);
        set_px(fb, fw, fh, gx - 6, gy,     gc);
        set_px(fb, fw, fh, gx,     gy - 6, gc);
        set_px(fb, fw, fh, gx - 3, gy - 3, gc);
    }
}

void Window::toggle_maximize(int scr_w, int scr_h) {
    if (!m_fullscreen) {
        m_saved_x    = m_x;
        m_saved_y    = m_y;
        m_saved_w    = m_w;
        m_saved_h    = m_h;
        m_x          = 0;
        m_y          = 0;
        m_w          = scr_w;
        m_h          = scr_h - DECO_H;
        m_fullscreen = true;
    } else {
        m_x          = m_saved_x;
        m_y          = m_saved_y;
        m_w          = m_saved_w;
        m_h          = m_saved_h;
        m_fullscreen = false;
    }
}
