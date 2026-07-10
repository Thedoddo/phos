/* wm.c — implementation moved to kernel/wm/Desktop.cpp (C++)
 *
 * This translation unit is intentionally empty.  All public symbols that
 * were previously defined here are now provided by Desktop.cpp via
 * extern "C" wrappers.  The declarations in <wm/wm.h> remain unchanged.
 */
#if 0
/* wm.c — phOS desktop window manager
 *
 * Provides kernel-side window management services:
 *   - Decoration rendering (title bar, traffic-light dots, border, title text)
 *   - Mouse interaction (drag by title bar, close button, focus/raise)
 *   - Z-order compositing: renders windows back-to-front over the LVGL desktop
 *   - Per-window keyboard event queues routed from the focused window
 */

#include <wm/wm.h>         /* full public API + colour/geometry constants */
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <sched/sched.h>
#include <drivers/mouse.h>
#include <fb/fb.h>
#include <kernel.h>

/* ── Catppuccin Mocha (ARGB8888) ─────────────────────────────────────────── */
#define WC_BASE     0xFF1E1E2E
#define WC_MANTLE   0xFF181825
#define WC_CRUST    0xFF11111B
#define WC_SURFACE0 0xFF313244
#define WC_SURFACE1 0xFF45475A
#define WC_OVERLAY0 0xFF6C7086
#define WC_TEXT     0xFFCDD6F4
#define WC_SUBTEXT  0xFFA6ADC8
#define WC_RED      0xFFED8796
#define WC_YELLOW   0xFFF9E2AF
#define WC_GREEN    0xFFA6E3A1

/* ── Window table ────────────────────────────────────────────────────────── */

static wm_window_t g_windows[WM_MAX_WINDOWS];
static int         g_next_id  = 1;
static int         g_next_z   = 0;
static int         g_focus_id = 0;   /* id of focused window; 0 = none */

/* ── Per-window event queues ─────────────────────────────────────────────── */

#define EQ_LEN 16

typedef struct {
    wm_event_t buf[EQ_LEN];
    int        head, tail;
    uint32_t   owner_tid;
} event_queue_t;

static event_queue_t g_queues[WM_MAX_WINDOWS];

/* ── Mouse drag state ────────────────────────────────────────────────────── */

static int     s_drag_id  = 0;   /* id of window being dragged, 0 = none */
static int     s_drag_dx  = 0;   /* mouse.x - win.x when drag began      */
static int     s_drag_dy  = 0;   /* mouse.y - win.y when drag began      */
static uint8_t s_prev_btn = 0;

/* ── Helpers ─────────────────────────────────────────────────────────────── */

static int find_slot(void) {
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        if (g_windows[i].id == 0) return i;
    return -1;
}

static int find_by_id(int id) {
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        if (g_windows[i].id == id) return i;
    return -1;
}

static int find_queue_by_tid(uint32_t tid) {
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        if (g_queues[i].owner_tid == tid) return i;
    return -1;
}

static void safe_strcpy(char *dst, const char *src, int maxlen) {
    if (!src) { dst[0] = '\0'; return; }
    int i = 0;
    while (i < maxlen - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

/* Bring a window slot to the top of the Z-order and give it keyboard focus */
static void focus_window(int slot) {
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        g_windows[i].focused = 0;
    g_windows[slot].focused = 1;
    g_windows[slot].z_order = g_next_z++;
    g_focus_id = g_windows[slot].id;
}

/* ── Pixel helpers (bounds-checked, write to VBE fb) ────────────────────── */

static inline void fb_set(uint32_t *fb, int fw, int fh,
                           int x, int y, uint32_t col) {
    if ((unsigned)x < (unsigned)fw && (unsigned)y < (unsigned)fh)
        fb[y * fw + x] = col;
}

static void fb_hline(uint32_t *fb, int fw, int fh,
                     int x, int y, int len, uint32_t col) {
    if (y < 0 || y >= fh) return;
    int x0 = x < 0 ? 0 : x;
    int x1 = x + len; if (x1 > fw) x1 = fw;
    for (int i = x0; i < x1; i++) fb[y * fw + i] = col;
}

static void fb_vline(uint32_t *fb, int fw, int fh,
                     int x, int y, int len, uint32_t col) {
    if (x < 0 || x >= fw) return;
    int y0 = y < 0 ? 0 : y;
    int y1 = y + len; if (y1 > fh) y1 = fh;
    for (int i = y0; i < y1; i++) fb[i * fw + x] = col;
}

static void wm_fill(uint32_t *fb, int fw, int fh,
                    int x, int y, int w, int h, uint32_t col) {
    for (int r = 0; r < h; r++)
        fb_hline(fb, fw, fh, x, y + r, w, col);
}

static void fb_circle(uint32_t *fb, int fw, int fh,
                      int cx, int cy, int r, uint32_t col) {
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
            if (dx*dx + dy*dy <= r*r)
                fb_set(fb, fw, fh, cx + dx, cy + dy, col);
}

/* ── Embedded 5×7 bitmap font (ASCII 0x20–0x7E) ─────────────────────────── */
/* One entry per glyph: 5 bytes, each byte = one column, bit 0 = top row.   */

static const uint8_t s_font5x7[][5] = {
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

static void fb_char(uint32_t *fb, int fw, int fh,
                    int px, int py, char c, int scale, uint32_t col) {
    if (c < 0x20 || c > 0x7E) return;
    const uint8_t *g = s_font5x7[(int)(c - 0x20)];
    for (int ci = 0; ci < 5; ci++) {
        uint8_t bits = g[ci];
        for (int row = 0; row < 7; row++) {
            if (bits & (1u << row)) {
                for (int sy = 0; sy < scale; sy++)
                for (int sx = 0; sx < scale; sx++)
                    fb_set(fb, fw, fh,
                           px + ci * scale + sx,
                           py + row * scale + sy, col);
            }
        }
    }
}

static void fb_str(uint32_t *fb, int fw, int fh,
                   int x, int y, const char *s, int scale, uint32_t col) {
    for (; *s; s++) {
        fb_char(fb, fw, fh, x, y, *s, scale, col);
        x += (5 + 1) * scale;
    }
}

/* ── Window rendering ────────────────────────────────────────────────────── */

static void render_window(const wm_window_t *win,
                          uint32_t *fb, int fw, int fh) {
    int x  = win->x;
    int y  = win->y;
    int w  = win->w;
    int h  = win->h;
    int dh = WM_DECO_H;

    /* ── 1-px outer border ── */
    uint32_t brd = win->focused ? WC_SURFACE1 : WC_SURFACE0;
    fb_hline(fb, fw, fh, x - 1, y - 1,      w + 2, brd);  /* top    */
    fb_hline(fb, fw, fh, x - 1, y + dh + h, w + 2, brd);  /* bottom */
    fb_vline(fb, fw, fh, x - 1, y - 1, dh + h + 2, brd);  /* left   */
    fb_vline(fb, fw, fh, x + w, y - 1, dh + h + 2, brd);  /* right  */

    /* ── Title bar fill ── */
    uint32_t tb = win->focused ? WC_SURFACE0 : WC_MANTLE;
    wm_fill(fb, fw, fh, x, y, w, dh, tb);

    /* ── Title-bar / content separator ── */
    fb_hline(fb, fw, fh, x, y + dh, w, WC_SURFACE1);

    /* ── Traffic lights (close / minimise / maximise) ── */
    int ball_y = y + dh / 2;
    fb_circle(fb, fw, fh, x + 14, ball_y, 6, WC_RED);
    fb_circle(fb, fw, fh, x + 30, ball_y, 6, WC_YELLOW);
    fb_circle(fb, fw, fh, x + 46, ball_y, 6, WC_GREEN);

    /* ── Title text (scale-2 glyphs → 10×14 px, vertically centred) ── */
    uint32_t tc = win->focused ? WC_TEXT : WC_SUBTEXT;
    int ty = y + (dh - 14) / 2;
    fb_str(fb, fw, fh, x + 64, ty, win->title, 2, tc);

    /* ── Content blit ── */
    if (!win->pixels) return;
    for (int row = 0; row < h; row++) {
        int dy = y + dh + row;
        if (dy < 0 || dy >= fh) continue;
        const uint32_t *src = win->pixels + row * w;
        uint32_t       *dst = fb + dy * fw;
        for (int col = 0; col < w; col++) {
            int dx = x + col;
            if (dx < 0 || dx >= fw) continue;
            dst[dx] = src[col];
        }
    }
}

/* ── Public API ──────────────────────────────────────────────────────────── */

/* Window chrome geometry (computed once by wm_init) */
static int s_wx, s_wy, s_ww, s_wh;
static int s_cx, s_cy, s_cw, s_ch;

/* Content backing buffer — fbcon writes here; WM blits to VRAM each tick. */
static uint32_t *s_cbuf = NULL;

/* Blit the content backing buffer to the render target (shadow/VRAM). */
static void wm_blit_content(void) {
    if (!s_cbuf) return;
    uint8_t  *base  = (uint8_t *)fb_render_buf();
    uint32_t  pitch = fb_render_pitch();
    uint32_t  fw    = fb_width();
    uint32_t  fh    = fb_height();
    for (int row = 0; row < s_ch; row++) {
        int dy = s_cy + row;
        if (dy < 0 || (uint32_t)dy >= fh) continue;
        const uint32_t *src = s_cbuf + (uint32_t)row * (uint32_t)s_cw;
        uint32_t *dst = (uint32_t *)(base + (uint32_t)dy * pitch);
        int x0 = s_cx, cols = s_cw;
        if (x0 < 0) { src -= x0; cols += x0; x0 = 0; }
        if (x0 + cols > (int)fw) cols = (int)fw - x0;
        if (cols <= 0) continue;
        for (int c = 0; c < cols; c++) dst[x0 + c] = src[c];
    }
}

void wm_redraw_chrome(void)
{
    if (!fb_ready()) return;

    /* Outer border */
    fb_draw_rect(s_wx, s_wy, s_ww, s_wh, WM_BORDER_COLOR);

    /* Title bar */
    fb_fill_rect(s_wx + WM_BORDER, s_wy + WM_BORDER,
                 s_ww - 2 * WM_BORDER, WM_TITLEBAR_H, WM_TITLEBAR_BG);

    /* Left accent strip */
    fb_fill_rect(s_wx + WM_BORDER, s_wy + WM_BORDER,
                 4, WM_TITLEBAR_H, WM_ACCENT);

    /* Title text "Terminal" centered  (each char = FC_CHAR_W=12 px) */
    int title_w = 8 * (int)FC_CHAR_W;   /* "Terminal" = 8 chars */
    int title_x = s_wx + WM_BORDER + (s_ww - 2 * WM_BORDER - title_w) / 2;
    int title_y = s_wy + WM_BORDER + (WM_TITLEBAR_H - (int)FC_CHAR_H) / 2;
    fb_draw_str(title_x, title_y, "Terminal", WM_TITLEBAR_FG, WM_TITLEBAR_BG);

    /* Decorative window buttons (top-right) */
    int btn_y  = s_wy + WM_BORDER + (WM_TITLEBAR_H - 10) / 2;
    int btn_rx = s_wx + s_ww - WM_BORDER - 8;
    fb_fill_rect(btn_rx - 12, btn_y, 10, 10, 0xFFFF5F57U);  /* close  */
    fb_fill_rect(btn_rx - 26, btn_y, 10, 10, 0xFFFFBD2EU);  /* min    */
    fb_fill_rect(btn_rx - 40, btn_y, 10, 10, 0xFF28C840U);  /* max    */

    /* Separator line between title bar and content */
    fb_fill_rect(s_wx + WM_BORDER,
                 s_wy + WM_BORDER + WM_TITLEBAR_H,
                 s_ww - 2 * WM_BORDER, 1, WM_BORDER_COLOR);

    /* Resize grip: 3 diagonal 2×2 dots at bottom-right corner */
    {
        uint32_t gc  = 0xFF6C7086U;   /* Catppuccin overlay0 */
        int      grx = s_wx + s_ww - WM_BORDER - 3;
        int      gry = s_wy + s_wh - WM_BORDER - 3;
        for (int i = 0; i < 3; i++)
            fb_fill_rect(grx - i * 4, gry - i * 4, 2, 2, gc);
    }
}

void wm_alloc_buf(void)
{
    if (s_cbuf || !fb_ready() || s_cw <= 0 || s_ch <= 0) return;
    uint32_t pages = ((uint32_t)s_cw * (uint32_t)s_ch * 4u + 4095u) / 4096u;
    s_cbuf = (uint32_t *)PHYS_TO_VIRT(pmm_alloc_pages((int)pages));
    if (!s_cbuf) {
        kprintf("[WM] alloc_buf: pmm_alloc_pages(%u) failed\n", (unsigned)pages);
        return;
    }
    fbcon_set_buffer(s_cbuf, (uint32_t)s_cw, (uint32_t)s_ch);
    fbcon_set_viewport(0, 0, s_cw, s_ch);
    kprintf("[WM] content backbuffer ready (%u pages)\n", (unsigned)pages);
}

void wm_init(void)
{
    if (!fb_ready()) {
        kprintf("[WM] framebuffer not ready\n");
        return;
    }

    int sw = (int)fb_width();
    int sh = (int)fb_height();

    s_wx = WM_MARGIN;
    s_wy = WM_MARGIN;
    s_ww = sw - 2 * WM_MARGIN;
    s_wh = sh - 2 * WM_MARGIN;

    s_cx = s_wx + WM_BORDER;
    s_cy = s_wy + WM_BORDER + WM_TITLEBAR_H + 1;   /* +1 separator */
    s_cw = s_ww - 2 * WM_BORDER;
    s_ch = s_wh - 2 * WM_BORDER - WM_TITLEBAR_H - 1;

    /* Desktop background */
    fb_fill(WM_DESKTOP_BG);

    /* Window content area — direct VRAM until wm_alloc_buf() is called */
    fb_fill_rect(s_cx, s_cy, s_cw, s_ch, WM_CONTENT_BG);
    fbcon_set_viewport(s_cx, s_cy, s_cw, s_ch);

    /* Window chrome */
    wm_redraw_chrome();

    kprintf("[WM] ready  window=%dx%d  terminal=%dx%d\n",
            s_ww, s_wh, s_cw, s_ch);
}

int wm_create(int x, int y, int w, int h, const char *title) {
    int slot = find_slot();
    if (slot < 0) { kprintf("[WM] no free slot\n"); return -1; }

    /* Allocate content pixel buffer */
    uint32_t bytes = (uint32_t)w * (uint32_t)h * 4;
    uint32_t pages = (bytes + 4095u) / 4096u;
    void *buf_phys = pmm_alloc_pages((int)pages);
    if (!buf_phys) { kprintf("[WM] OOM\n"); return -1; }
    void *buf = (void *)PHYS_TO_VIRT(buf_phys);

    /* Zero buffer (fully transparent initially) */
    uint8_t *p = (uint8_t *)buf;
    for (uint32_t i = 0; i < pages * 4096u; i++) p[i] = 0;

    /* Map into calling task's address space at WM_USER_BUF_BASE.
     * int 0x80 does not change CR3, so the hardware register still holds
     * the caller's PML4 physical address — read it directly.
     *
     * Switch to the boot CR3 (identity-maps all 4 GB) before calling
     * vmm_map_4k so that alloc_pt_page can zero any newly-allocated PT
     * page at its physical address, regardless of what the user PML4 maps.
     * Loading CR3 back to the user's PML4 afterward flushes the TLB and
     * makes the new 0x1000000 mappings visible. */
    uint64_t caller_cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(caller_cr3));
    kprintf("[WM] cr3=0x%llx buf=%p pages=%u\n",
            (unsigned long long)caller_cr3, buf, (unsigned)pages);

    uint64_t boot_cr3 = sched_boot_cr3();
    if (!boot_cr3) { pmm_free_pages(buf, (int)pages); return -1; }
    __asm__ volatile("mov %0, %%cr3" :: "r"(boot_cr3) : "memory");

    int map_ok = 1;
    for (uint32_t i = 0; i < pages; i++) {
        uint64_t va   = WM_USER_BUF_BASE + (uint64_t)i * 4096u;
        uint64_t phys = (uint64_t)(uintptr_t)buf_phys + (uint64_t)i * 4096u;
        if (vmm_map_4k(caller_cr3, va, phys, 0x07u) < 0) {
            kprintf("[WM] vmm_map_4k failed i=%u va=0x%llx phys=0x%llx\n",
                    (unsigned)i, (unsigned long long)va, (unsigned long long)phys);
            map_ok = 0;
            break;
        }
    }

    /* Restore user CR3 — this also flushes the TLB */
    __asm__ volatile("mov %0, %%cr3" :: "r"(caller_cr3) : "memory");

    if (!map_ok) {
        pmm_free_pages(buf_phys, (int)pages);
        return -1;
    }

    task_t *task = sched_current();

    /* Fill descriptor */
    wm_window_t *win = &g_windows[slot];
    win->id        = g_next_id++;
    win->x         = x;
    win->y         = y;
    win->w         = w;
    win->h         = h;
    win->pixels    = (uint32_t *)buf;
    win->buf_pages = pages;
    win->visible   = 1;
    win->focused   = 0;
    win->z_order   = g_next_z++;
    win->owner_tid = task->tid;
    safe_strcpy(win->title, title, 48);

    /* Initialise event queue */
    g_queues[slot].head      = 0;
    g_queues[slot].tail      = 0;
    g_queues[slot].owner_tid = task->tid;

    /* Auto-focus the newest window */
    focus_window(slot);

    kprintf("[WM] window %d \"%s\" (%dx%d) @ (%d,%d) tid=%u\n",
            win->id, win->title, w, h, x, y, (unsigned)task->tid);
    return win->id;
}

void wm_destroy(int id) {
    int slot = find_by_id(id);
    if (slot < 0) return;

    wm_window_t *win = &g_windows[slot];
    if (win->pixels) pmm_free_pages((void *)VIRT_TO_PHYS(win->pixels), (int)win->buf_pages);

    if (g_focus_id == id) {
        g_focus_id = 0;
        /* Re-focus the topmost remaining window */
        int best_slot = -1, best_z = -1;
        for (int i = 0; i < WM_MAX_WINDOWS; i++) {
            if (g_windows[i].id != 0 && g_windows[i].z_order > best_z) {
                best_z    = g_windows[i].z_order;
                best_slot = i;
            }
        }
        if (best_slot >= 0) focus_window(best_slot);
    }

    *win = (wm_window_t){0};
    g_queues[slot] = (event_queue_t){0};
    kprintf("[WM] destroyed window %d\n", id);
}

void wm_present(int id) { (void)id; /* compositor always reads fresh pixels */ }

/* ── wm_mouse_tick ───────────────────────────────────────────────────────── */

void wm_mouse_tick(void) {
    int32_t mx   = mouse_x();
    int32_t my   = mouse_y();
    uint8_t btn  = mouse_btn();
    uint8_t press = (uint8_t)(btn  & ~s_prev_btn);
    uint8_t rel   = (uint8_t)(~btn &  s_prev_btn);

    /* ── Drag: update window position while left button held ── */
    if ((btn & 1) && s_drag_id > 0) {
        int slot = find_by_id(s_drag_id);
        if (slot >= 0) {
            int fw = (int)fb_width(), fh = (int)fb_height();
            int nx = (int)mx - s_drag_dx;
            int ny = (int)my - s_drag_dy;
            /* Clamp so title bar stays on-screen */
            if (nx < 0) nx = 0;
            if (ny < 0) ny = 0;
            if (nx + g_windows[slot].w > fw) nx = fw - g_windows[slot].w;
            if (ny + WM_DECO_H + g_windows[slot].h > fh)
                ny = fh - WM_DECO_H - g_windows[slot].h;
            g_windows[slot].x = nx;
            g_windows[slot].y = ny;
        }
    }

    /* ── Release: end drag ── */
    if (rel & 1) s_drag_id = 0;

    /* ── Press: hit-test windows (topmost first) ── */
    if (!(press & 1)) { s_prev_btn = btn; return; }

    /* Build array of visible window slots sorted by z_order descending */
    int order[WM_MAX_WINDOWS], cnt = 0;
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        if (g_windows[i].id != 0 && g_windows[i].visible) order[cnt++] = i;
    for (int i = 1; i < cnt; i++) {          /* insertion sort descending */
        int k = i;
        while (k > 0 &&
               g_windows[order[k-1]].z_order < g_windows[order[k]].z_order) {
            int t = order[k]; order[k] = order[k-1]; order[k-1] = t; k--;
        }
    }

    for (int oi = 0; oi < cnt; oi++) {
        wm_window_t *w  = &g_windows[order[oi]];
        int wx = w->x, wy = w->y, ww = w->w, wh = w->h;

        /* ── Title bar hit ── */
        if (mx >= wx && mx < wx + ww &&
            my >= wy && my < wy + WM_DECO_H) {
            focus_window(order[oi]);

            /* Close button: circle centred at (wx+14, wy+DECO_H/2), r≈9 */
            int cbx = wx + 14, cby = wy + WM_DECO_H / 2;
            int ddx = (int)mx - cbx, ddy = (int)my - cby;
            if (ddx*ddx + ddy*ddy <= 81) {   /* r=9 for easy click target */
                wm_destroy(w->id);
            } else {
                s_drag_id = w->id;
                s_drag_dx = (int)mx - wx;
                s_drag_dy = (int)my - wy;
            }
            break;
        }

        /* ── Content area hit ── */
        if (mx >= wx && mx < wx + ww &&
            my >= wy + WM_DECO_H && my < wy + WM_DECO_H + wh) {
            focus_window(order[oi]);
            break;
        }
    }

    s_prev_btn = btn;
}

/* ── wm_composite ────────────────────────────────────────────────────────── */

void wm_composite(void) {
    if (!fb_ready()) return;

    uint32_t *fb = (uint32_t *)fb_addr();
    int fw = (int)fb_width(), fh = (int)fb_height();

    /* Build z-order array (ascending = back to front) */
    int order[WM_MAX_WINDOWS], cnt = 0;
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        if (g_windows[i].id != 0 && g_windows[i].visible) order[cnt++] = i;
    for (int i = 1; i < cnt; i++) {          /* insertion sort ascending */
        int k = i;
        while (k > 0 &&
               g_windows[order[k-1]].z_order > g_windows[order[k]].z_order) {
            int t = order[k]; order[k] = order[k-1]; order[k-1] = t; k--;
        }
    }

    for (int i = 0; i < cnt; i++)
        render_window(&g_windows[order[i]], fb, fw, fh);
}

/* ── Accessors ───────────────────────────────────────────────────────────── */

wm_window_t *wm_get(int id) {
    int slot = find_by_id(id);
    return slot >= 0 ? &g_windows[slot] : NULL;
}

int wm_focused_id(void) { return g_focus_id; }

int wm_window_count(void) {
    int n = 0;
    for (int i = 0; i < WM_MAX_WINDOWS; i++)
        if (g_windows[i].id != 0) n++;
    return n;
}

/* ── Software cursor ─────────────────────────────────────────────────────── */

#define WM_CW 11   /* cursor bitmap width  */
#define WM_CH 11   /* cursor bitmap height */

/* 0=transparent, 1=black outline, 2=white fill */
static const uint8_t s_cshape[WM_CH][WM_CW] = {
    {1,0,0,0,0,0,0,0,0,0,0},
    {1,1,0,0,0,0,0,0,0,0,0},
    {1,2,1,0,0,0,0,0,0,0,0},
    {1,2,2,1,0,0,0,0,0,0,0},
    {1,2,2,2,1,0,0,0,0,0,0},
    {1,2,2,2,2,1,0,0,0,0,0},
    {1,2,2,2,2,2,1,0,0,0,0},
    {1,2,2,2,2,2,2,1,0,0,0},
    {1,2,2,2,2,2,2,2,1,0,0},
    {1,2,2,2,2,2,2,2,2,1,0},
    {1,1,1,1,1,1,1,1,1,1,1},
};

static uint32_t s_csave[WM_CW * WM_CH];
static int32_t  s_cur_x = -1, s_cur_y = -1;

static void cursor_erase(void) {
    if (s_cur_x < 0) return;
    for (int cy = 0; cy < WM_CH; cy++)
        for (int cx = 0; cx < WM_CW; cx++)
            if (s_cshape[cy][cx])
                fb_put_pixel(s_cur_x + cx, s_cur_y + cy,
                             s_csave[cy * WM_CW + cx]);
    s_cur_x = -1; s_cur_y = -1;
}

static void cursor_draw(int mx, int my) {
    for (int cy = 0; cy < WM_CH; cy++) {
        for (int cx = 0; cx < WM_CW; cx++) {
            uint8_t p = s_cshape[cy][cx];
            if (!p) continue;
            int px = mx + cx, py = my + cy;
            /* Shadow buffer is always up-to-date everywhere — no special case needed */
            s_csave[cy * WM_CW + cx] = fb_get_pixel(px, py);
            fb_put_pixel(px, py, p == 1 ? 0xFF000000u : 0xFFFFFFFFu);
        }
    }
    s_cur_x = mx;
    s_cur_y = my;
}

/* ── Single-window interaction ───────────────────────────────────────────── */

#define WM_INT_IDLE    0
#define WM_INT_DRAG    1
#define WM_INT_RESIZE  2
#define WM_RESIZE_GRP  14   /* resize handle area (px) */

static int     s_interact    = WM_INT_IDLE;
static int     s_wm_off_x    = 0;
static int     s_wm_off_y    = 0;
static uint8_t s_wm_prev_btn = 0;

static int hit_titlebar(int mx, int my) {
    return mx >= s_wx && mx < s_wx + s_ww &&
           my >= s_wy && my < s_wy + WM_BORDER + WM_TITLEBAR_H;
}

static int hit_close_btn(int mx, int my) {
    int btn_y  = s_wy + WM_BORDER + (WM_TITLEBAR_H - 10) / 2;
    int btn_rx = s_wx + s_ww - WM_BORDER - 8;
    return mx >= btn_rx - 12 && mx < btn_rx - 2 &&
           my >= btn_y       && my < btn_y + 10;
}

static int hit_resize_grip(int mx, int my) {
    return mx >= s_wx + s_ww - WM_RESIZE_GRP &&
           mx <  s_wx + s_ww &&
           my >= s_wy + s_wh - WM_RESIZE_GRP &&
           my <  s_wy + s_wh;
}

static void repaint_window(void) {
    s_cx = s_wx + WM_BORDER;
    s_cy = s_wy + WM_BORDER + WM_TITLEBAR_H + 1;
    s_cw = s_ww - 2 * WM_BORDER;
    s_ch = s_wh - 2 * WM_BORDER - WM_TITLEBAR_H - 1;
    wm_redraw_chrome();
    if (s_cbuf) {
        /* Re-register new dims with fbcon (clears buffer), blit blank to VRAM */
        fbcon_set_buffer(s_cbuf, (uint32_t)s_cw, (uint32_t)s_ch);
        fbcon_set_viewport(0, 0, s_cw, s_ch);
        wm_blit_content();
    } else {
        fb_fill_rect(s_cx, s_cy, s_cw, s_ch, WM_CONTENT_BG);
        fbcon_set_viewport(s_cx, s_cy, s_cw, s_ch);
    }
    s_cur_x = -1; s_cur_y = -1;
}

/* During drag: slide just the chrome strips (border + titlebar) without
 * touching the content area or fbcon state.  This avoids both the full-
 * screen repaint cost and the terminal-clear from fbcon_set_viewport. */
static void move_chrome_only(int nwx, int nwy) {
    int sw = (int)fb_width(), sh = (int)fb_height();
    if (nwx < 0) nwx = 0;
    if (nwy < 0) nwy = 0;
    if (nwx + s_ww > sw) nwx = sw - s_ww;
    if (nwy + s_wh > sh) nwy = sh - s_wh;
    if (nwx == s_wx && nwy == s_wy) return;
    cursor_erase();  /* remove cursor from shadow before redrawing */
    /* Erase entire old window rect */
    fb_fill_rect(s_wx - 1, s_wy - 1, s_ww + 2, s_wh + 2, WM_DESKTOP_BG);
    /* Move */
    s_wx = nwx; s_wy = nwy;
    s_cx = s_wx + WM_BORDER;
    s_cy = s_wy + WM_BORDER + WM_TITLEBAR_H + 1;
    /* Composite: blit content from RAM buffer, then chrome on top */
    if (s_cbuf) wm_blit_content();
    wm_redraw_chrome();
    s_cur_x = -1; s_cur_y = -1;
}

static void resize_window_to(int nww, int nwh) {
    int sw = (int)fb_width(), sh = (int)fb_height();
    cursor_erase();  /* remove cursor from shadow before repaint */
    if (nww < 200) nww = 200;
    if (nwh < 100) nwh = 100;
    if (s_wx + nww > sw) nww = sw - s_wx;
    if (s_wy + nwh > sh) nwh = sh - s_wy;
    if (nww == s_ww && nwh == s_wh) return;
    fb_fill_rect(s_wx - 1, s_wy - 1, s_ww + 2, s_wh + 2, WM_DESKTOP_BG);
    s_ww = nww; s_wh = nwh;
    repaint_window();
}

/* ── wm_tick: registered with pit_set_hook(), runs at 100 Hz ─────────────── */

void wm_tick(void) {
    if (!fb_ready()) return;

    int32_t mx  = mouse_x();
    int32_t my  = mouse_y();
    uint8_t btn = mouse_btn();
    uint8_t pressed = (uint8_t)(btn & ~s_wm_prev_btn);

    /* ── window interaction ──────────────────────────────────────────────── */
    if (s_interact == WM_INT_DRAG) {
        if (btn & 0x01) {
            /* Slide chrome only — no content clear, no fbcon touch */
            move_chrome_only((int)mx - s_wm_off_x, (int)my - s_wm_off_y);
        } else {
            /* Release: content buffer preserved — no repaint needed, text stays */
            s_interact = WM_INT_IDLE;
        }
    } else if (s_interact == WM_INT_RESIZE) {
        if (btn & 0x01) {
            resize_window_to((int)mx - s_wx + s_wm_off_x,
                             (int)my - s_wy + s_wm_off_y);
        } else {
            s_interact = WM_INT_IDLE;
        }
    } else if (pressed & 0x01) {
        if (hit_close_btn((int)mx, (int)my)) {
            cursor_erase();
            fb_fill(WM_DESKTOP_BG);
            fbcon_set_viewport(0, 0, 0, 0);
            kprintf("\n  phOS is shutting down.\n"
                    "  It is now safe to close QEMU.\n");
            __asm__ volatile("cli\n1: hlt\n\tjmp 1b");
        } else if (hit_resize_grip((int)mx, (int)my)) {
            /* Check resize before titlebar: grip is inside the window border */
            s_interact = WM_INT_RESIZE;
            s_wm_off_x = s_wx + s_ww - (int)mx;
            s_wm_off_y = s_wy + s_wh - (int)my;
        } else if (hit_titlebar((int)mx, (int)my)) {
            s_interact = WM_INT_DRAG;
            s_wm_off_x = (int)mx - s_wx;
            s_wm_off_y = (int)my - s_wy;
        }
    }

    s_wm_prev_btn = btn;

    /* ── composite + cursor ───────────────────────────────────────────────── */
    /* Only touch VRAM when something actually changed — avoids cursor blink
     * caused by erase/redraw being caught by SDL refresh mid-sequence.      */
    int content_dirty = s_cbuf && fbcon_take_dirty();
    int cursor_moved  = ((int)mx != s_cur_x || (int)my != s_cur_y);
    if (content_dirty || cursor_moved) {
        cursor_erase();
        if (content_dirty) wm_blit_content();
        cursor_draw((int)mx, (int)my);
        fb_flush();   /* vsync + copy entire shadow to VRAM — QEMU sees a complete frame */
    }
}

/* ── Event queue ─────────────────────────────────────────────────────────── */

void wm_push_key_to_focused(uint32_t key) {
    if (g_focus_id == 0) return;
    int slot = find_by_id(g_focus_id);
    if (slot >= 0) wm_push_key_event(g_windows[slot].owner_tid, key);
}

void wm_push_key_event(uint32_t owner_tid, uint32_t key) {
    int qi = find_queue_by_tid(owner_tid);
    if (qi < 0) return;
    event_queue_t *q = &g_queues[qi];
    int next = (q->tail + 1) % EQ_LEN;
    if (next == q->head) return;   /* queue full — drop */
    q->buf[q->tail].type = WM_EVENT_KEY;
    q->buf[q->tail].key  = key;
    q->tail = next;
}

int wm_poll_event(uint32_t owner_tid, wm_event_t *out) {
    int qi = find_queue_by_tid(owner_tid);
    if (qi < 0) return 0;
    event_queue_t *q = &g_queues[qi];
    if (q->head == q->tail) return 0;
    *out    = q->buf[q->head];
    q->head = (q->head + 1) % EQ_LEN;
    return 1;
}

#endif /* 0 — legacy implementation disabled; see Desktop.cpp */
