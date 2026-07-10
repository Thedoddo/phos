/*
 * Desktop.cpp — multi-window compositor, cursor, event queues,
 *               and extern "C" wrappers for the wm.h public API.
 */

extern "C" {
#include <wm/wm.h>
#include <fb/fb.h>
#include <fb/fb_rect.h>
#include <drivers/mouse.h>
#include <drivers/keyboard.h>
#include <drivers/pit.h>
#include <mm/pmm.h>
#include <mm/heap.h>
#include <vfs/vfs.h>
#include <sched/sched.h>
#include <fs/phfs.h>
#include <drivers/rtc.h>
}
#define LODEPNG_NO_COMPILE_CPP
extern "C" {
#include "../png/lodepng.h"
}
#include "Window.hpp"
#include "Desktop.hpp"

/* ── Local string helpers (no stdlib) ───────────────────────────────────── */

static int u64_to_str(char *buf, uint64_t val) {
    if (val == 0) { buf[0] = '0'; buf[1] = '\0'; return 1; }
    char tmp[20]; int n = 0;
    while (val && n < 19) { tmp[n++] = '0' + (int)(val % 10); val /= 10; }
    for (int i = 0; i < n; i++) buf[i] = tmp[n - 1 - i];
    buf[n] = '\0'; return n;
}

static void scat(char *dst, int max, const char *s) {
    int i = 0;
    while (i < max - 1 && dst[i]) i++;
    while (*s && i < max - 1) dst[i++] = *s++;
    if (i < max) dst[i] = '\0';
}

/* ── Theme and color definitions ────────────────────────────────────────── */

/* Full Catppuccin Mocha accent palette — 14 colors */
static constexpr int PALETTE_SIZE = 14;
static const uint32_t PALETTE[PALETTE_SIZE] = {
    0xFFF5E0DCu, /* 0  Rosewater */
    0xFFF2CDCDu, /* 1  Flamingo  */
    0xFFF5C2E7u, /* 2  Pink      */
    0xFFCBA6F7u, /* 3  Mauve     */
    0xFFED8796u, /* 4  Red       */
    0xFFEBA0ACu, /* 5  Maroon    */
    0xFFFAB387u, /* 6  Peach     */
    0xFFF9E2AFu, /* 7  Yellow    */
    0xFFA6E3A1u, /* 8  Green     */
    0xFF94E2D5u, /* 9  Teal      */
    0xFF89DCEBu, /* 10 Sky       */
    0xFF74C7ECu, /* 11 Sapphire  */
    0xFF89B4FAu, /* 12 Blue      */
    0xFFB4BEFEu, /* 13 Lavender  */
};

/* Scale each RGB channel of a colour by num/den (darkens when num<den) */
static inline uint32_t col_scale(uint32_t c, int num, int den) {
    uint32_t r = ((c >> 16) & 0xFF) * num / den;
    uint32_t g = ((c >> 8)  & 0xFF) * num / den;
    uint32_t b = ( c        & 0xFF) * num / den;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

/* Recompute the full OS colour scheme from a single base accent colour */
void Desktop::apply_base_color(uint32_t base) {
    m_desktop_bg = col_scale(base, 1, 8);
    m_taskbar_bg = col_scale(base, 2, 8);
    Window::set_scheme(
        col_scale(base, 3, 8),
        col_scale(base, 2, 8),
        col_scale(base, 5, 8),
        base
    );
    fbcon_set_colors(base, col_scale(base, 1, 8));
    m_settings_buf_dirty = true;

}


/* ── Singleton ───────────────────────────────────────────────────────────── */

Desktop &Desktop::get() {
    static Desktop s_inst;
    return s_inst;
}

/* ── Cursor bitmap (0=transparent, 1=black, 2=white) ─────────────────────── */

const uint8_t Desktop::s_cursor[CH][CW] = {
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

/* ── Private helpers ─────────────────────────────────────────────────────── */

int Desktop::slot_of(const Window *w) const {
    for (int i = 0; i < MAX; i++)
        if (m_wins[i] == w) return i;
    return -1;
}

int Desktop::find_queue_by_tid(uint32_t tid) const {
    for (int i = 0; i < MAX; i++)
        if (m_queues[i].owner_tid == tid) return i;
    return -1;
}

void Desktop::add_damage_rect(int x, int y, int w, int h) {
    fb_union_rect(&m_damage_x, &m_damage_y, &m_damage_w, &m_damage_h,
                  x, y, w, h);
}

void Desktop::add_window_damage(const Window *w) {
    if (!w || !w->visible()) return;
    add_damage_rect(w->x() - 2,
                    w->y() - 2,
                    w->w() + 4,
                    Window::DECO_H + w->h() + 4);
}

bool Desktop::take_damage_rect(int *x, int *y, int *w, int *h) {
    if (m_damage_w <= 0 || m_damage_h <= 0) return false;
    if (x) *x = m_damage_x;
    if (y) *y = m_damage_y;
    if (w) *w = m_damage_w;
    if (h) *h = m_damage_h;
    m_damage_x = 0;
    m_damage_y = 0;
    m_damage_w = 0;
    m_damage_h = 0;
    return true;
}

bool Desktop::can_fast_present(const Window *w) const {
    if (!w || !w->visible() || m_launcher_open) return false;

    int rx = w->x() - 2;
    int ry = w->y() - 2;
    int rw = w->w() + 4;
    int rh = Window::DECO_H + w->h() + 4;

    for (int i = 0; i < MAX; i++) {
        const Window *other = m_wins[i];
        if (!other || other == w || !other->visible()) continue;
        if (other->z_order() <= w->z_order()) continue;
        if (fb_rect_intersects(rx, ry, rw, rh,
                               other->x() - 2,
                               other->y() - 2,
                               other->w() + 4,
                               Window::DECO_H + other->h() + 4))
            return false;
    }

    return true;
}

/* Raise slot to top of Z-order and give it keyboard focus. */
void Desktop::focus_win(int slot) {
    for (int i = 0; i < MAX; i++)
        if (m_wins[i]) m_wins[i]->set_focused(false);
    if (m_wins[slot]) {
        m_wins[slot]->set_focused(true);
        m_wins[slot]->set_z_order(m_next_z++);
    }
    /* Route keyboard: WM owns input unless the terminal (slot 0) is focused */
    kb_set_wm_focus(slot != 0 ? 1 : 0);
    if (fb_ready())
        add_damage_rect(0, 0, (int)fb_width(), (int)fb_height());
}

/* ── Compositor ──────────────────────────────────────────────────────────── */

void Desktop::composite() {
    uint32_t *fb = (uint32_t *)fb_render_buf();   /* shadow — NOT VRAM */
    int fw = (int)fb_width(), fh = (int)fb_height();

    /* Desktop background (runtime — changes with theme) */
    uint32_t n = (uint32_t)(fw * fh);
    if (m_wallpaper) {
        for (uint32_t i = 0; i < n; i++) fb[i] = m_wallpaper[i];
    } else {
        for (uint32_t i = 0; i < n; i++) fb[i] = m_desktop_bg;
    }

    /* Build draw order (ascending z = back to front) */
    int order[MAX], cnt = 0;
    for (int i = 0; i < MAX; i++)
        if (m_wins[i] && m_wins[i]->visible()) order[cnt++] = i;

    /* Insertion sort ascending by z_order */
    for (int i = 1; i < cnt; i++) {
        int k = i;
        while (k > 0 &&
               m_wins[order[k-1]]->z_order() > m_wins[order[k]]->z_order()) {
            int t = order[k]; order[k] = order[k-1]; order[k-1] = t; k--;
        }
    }

    /* Update built-in window contents before blitting */
    draw_settings_content();
    draw_taskmgr_content();
    draw_notepad_content();

    for (int i = 0; i < cnt; i++)
        m_wins[order[i]]->draw(fb, fw, fh);

    draw_taskbar(fb, fw, fh);
    draw_launcher(fb, fw, fh);

    /* ── Performance Stats (Top Right) ── */
    static uint64_t last_tick = 0;
    static int frames = 0;
    static int fps = 0;
    frames++;
    uint64_t now = pit_ticks();
    if (now - last_tick >= 100) {
        fps = frames;
        frames = 0;
        last_tick = now;
    }

    char fps_str[32];
    fps_str[0] = '\0';
    scat(fps_str, 32, "FPS: ");
    char num[20];
    u64_to_str(num, fps);
    scat(fps_str, 32, num);

    int text_len = 0;
    for (int i = 0; fps_str[i]; i++) text_len += 8;
    int box_w = text_len + 8;
    int box_x = fw - box_w;

    Window::fill(fb, fw, fh, box_x, 0, box_w, 16, 0xFF111111);
    Window::draw_str(fb, fw, fh, box_x + 4, 4, fps_str, 1, 0xFFA6E3A1);
}

/* ── Taskbar ───────────────────────────────────────────────────────────────── */

void Desktop::draw_taskbar(uint32_t *fb, int fw, int fh) {
    int ty = fh - TASKBAR_H;

    /* Background */
    Window::fill(fb, fw, fh, 0, ty, fw, TASKBAR_H, m_taskbar_bg);
    /* Top border line */
    Window::hline(fb, fw, fh, 0, ty, fw, 0xFF45475Au); /* WC_SURFACE1 */

    /* ── Apps launcher button (far left) ── */
    int abh = TASKBAR_H - 8;
    int aby = ty + 4;
    uint32_t abg = m_launcher_open ? 0xFF89B4FAu : 0xFF45475Au; /* blue when open */
    Window::fill(fb, fw, fh, 4, aby, LAUNCHER_BTN_W, abh, abg);
    uint32_t atc = m_launcher_open ? 0xFF1E1E2Eu : 0xFFCDD6F4u;
    Window::draw_str(fb, fw, fh, 4 + 8, aby + (abh - 7) / 2, "Apps", 1, atc);

    /* Separator */
    Window::vline(fb, fw, fh, 4 + LAUNCHER_BTN_W + 4, ty + 4, TASKBAR_H - 8, 0xFF45475Au);

    /* ── Window buttons ── */
    int bx = 4 + LAUNCHER_BTN_W + 10;
    for (int i = 0; i < MAX; i++) {
        if (!m_wins[i]) continue;
        bool foc     = m_wins[i]->focused();
        bool visible  = m_wins[i]->visible();
        int  bh   = TASKBAR_H - 8;    /* button height */
        int  by   = ty + 4;            /* top of button */
        uint32_t btn_hi  = col_scale(m_base_col, 4, 8);
        uint32_t btn_vis = col_scale(m_base_col, 3, 8);
        uint32_t bg = foc ? btn_hi : (visible ? btn_vis : m_desktop_bg);
        Window::fill(fb, fw, fh, bx, by, TASKBAR_BTN_W, bh, bg);
        /* Focused indicator: 2px accent underline */
        if (foc && visible) {
            Window::hline(fb, fw, fh, bx, by + bh - 2, TASKBAR_BTN_W, m_base_col);
            Window::hline(fb, fw, fh, bx, by + bh - 1, TASKBAR_BTN_W, m_base_col);
        }
        /* Title text (scale 1, 5+1=6px per char, 7px tall) */
        uint32_t tc = foc ? 0xFFCDD6F4u : 0xFFA6ADC8u;
        Window::draw_str(fb, fw, fh, bx + 6, by + (bh - 7) / 2,
                         m_wins[i]->title(), 1, tc);
        bx += TASKBAR_BTN_W + 6;
    }

    /* ── Clock ── */
    uint32_t ts = rtc_timestamp();
    uint32_t tod = ts % 86400u;
    uint32_t hr = tod / 3600u;
    uint32_t min = (tod % 3600u) / 60u;
    char clock_str[16];
    char tmp_hr[16], tmp_min[16];
    u64_to_str(tmp_hr, hr);
    u64_to_str(tmp_min, min);
    clock_str[0] = '\0';
    if (hr < 10) scat(clock_str, 16, "0");
    scat(clock_str, 16, tmp_hr);
    scat(clock_str, 16, ":");
    if (min < 10) scat(clock_str, 16, "0");
    scat(clock_str, 16, tmp_min);
    
    Window::draw_str(fb, fw, fh, fw - 60, ty + (TASKBAR_H - 7) / 2, clock_str, 1, 0xFFCDD6F4u);
}

int Desktop::taskbar_slot_at(int mx, int my) const {
    int fh = (int)fb_height();
    int ty = fh - TASKBAR_H;
    if (my < ty || my >= fh) return -1;
    /* Skip the Apps button region */
    int bx = 4 + LAUNCHER_BTN_W + 10;
    for (int i = 0; i < MAX; i++) {
        if (!m_wins[i]) continue;
        int bw = TASKBAR_BTN_W;
        if (mx >= bx && mx < bx + bw) return i;
        bx += bw + 6;
    }
    return -1;
}

/* ── App launcher ────────────────────────────────────────────────────────── */

/* Callback for vfs_readdir used by scan_apps */
struct ScanCtx { char (*apps)[48]; int *count; int max; };

static void scan_cb(const char *name, vfs_node_type_t type,
                    uint32_t /*size*/, void *ctx_) {
    ScanCtx *ctx = (ScanCtx *)ctx_;
    if (type != VFS_FILE || *ctx->count >= ctx->max) return;
    /* Only list .elf files */
    const char *p = name;
    while (*p) p++;
    if (p - name >= 4 &&
        p[-4]=='.' && p[-3]=='e' && p[-2]=='l' && p[-1]=='f') {
        int i = 0;
        while (i < 47 && name[i]) { ctx->apps[*ctx->count][i] = name[i]; i++; }
        ctx->apps[*ctx->count][i] = '\0';
        (*ctx->count)++;
    }
}

void Desktop::scan_apps() {
    m_app_count = 0;
    ScanCtx ctx = { (char (*)[48])m_apps, &m_app_count, LAUNCHER_MAX };
    vfs_readdir("bin", scan_cb, &ctx);
    kprintf("[WM] launcher: found %d app(s) in bin/\n", m_app_count);
}

void Desktop::draw_launcher(uint32_t *fb, int fw, int fh) {
    if (!m_launcher_open) return;

    /* Terminal + Settings + Tasks + Notepad + discovered apps */
    int items  = 4 + m_app_count;
    int ph     = items * LAUNCHER_IH + 8;
    int px     = 4;
    int py     = fh - TASKBAR_H - ph - 2;

    /* Panel background + border */
    uint32_t lpanel = col_scale(m_base_col, 2, 8);
    uint32_t lbord  = col_scale(m_base_col, 4, 8);
    Window::fill(fb, fw, fh, px, py, LAUNCHER_W, ph, lpanel);
    Window::hline(fb, fw, fh, px, py,            LAUNCHER_W, lbord);
    Window::hline(fb, fw, fh, px, py + ph - 1,   LAUNCHER_W, lbord);
    Window::vline(fb, fw, fh, px,                py, ph, lbord);
    Window::vline(fb, fw, fh, px + LAUNCHER_W - 1, py, ph, lbord);

    int iy = py + 4;

    /* ── Terminal entry ── */
    bool term_vis = (m_wins[0] && m_wins[0]->visible());
    uint32_t row0bg = (m_wins[0] && m_wins[0]->focused()) ? lbord : lpanel;
    Window::fill(fb, fw, fh, px + 1, iy, LAUNCHER_W - 2, LAUNCHER_IH, row0bg);
    Window::fill(fb, fw, fh, px + 5, iy + 5, 12, 12, m_base_col);
    uint32_t term_tc = term_vis ? 0xFFCDD6F4u : 0xFF6C7086u;
    Window::draw_str(fb, fw, fh, px + 22, iy + (LAUNCHER_IH - 7) / 2,
                     "Terminal", 1, term_tc);
    iy += LAUNCHER_IH;

    /* ── Settings entry ── */
    bool set_vis  = (m_settings_slot >= 0 && m_wins[m_settings_slot] &&
                     m_wins[m_settings_slot]->visible());
    bool set_foc  = (m_settings_slot >= 0 && m_wins[m_settings_slot] &&
                     m_wins[m_settings_slot]->focused());
    uint32_t rowSbg = set_foc ? lbord : lpanel;
    Window::fill(fb, fw, fh, px + 1, iy, LAUNCHER_W - 2, LAUNCHER_IH, rowSbg);
    Window::fill(fb, fw, fh, px + 5, iy + 5, 12, 12, col_scale(m_base_col, 6, 8));
    uint32_t set_tc = set_vis ? 0xFFCDD6F4u : 0xFF6C7086u;
    Window::draw_str(fb, fw, fh, px + 22, iy + (LAUNCHER_IH - 7) / 2,
                     "Settings", 1, set_tc);
    iy += LAUNCHER_IH;


    /* ── Tasks entry ── */
    bool tm_vis  = (m_taskmgr_slot >= 0 && m_wins[m_taskmgr_slot] &&
                    m_wins[m_taskmgr_slot]->visible());
    bool tm_foc  = (m_taskmgr_slot >= 0 && m_wins[m_taskmgr_slot] &&
                    m_wins[m_taskmgr_slot]->focused());
    Window::fill(fb, fw, fh, px + 1, iy, LAUNCHER_W - 2, LAUNCHER_IH,
                 tm_foc ? lbord : lpanel);
    Window::fill(fb, fw, fh, px + 5, iy + 5, 12, 12, col_scale(m_base_col, 5, 8));
    Window::draw_str(fb, fw, fh, px + 22, iy + (LAUNCHER_IH - 7) / 2,
                     "Tasks", 1, tm_vis ? 0xFFCDD6F4u : 0xFF6C7086u);
    iy += LAUNCHER_IH;

    /* ── Notepad entry ── */
    bool np_vis  = (m_notepad_slot >= 0 && m_wins[m_notepad_slot] &&
                    m_wins[m_notepad_slot]->visible());
    bool np_foc  = (m_notepad_slot >= 0 && m_wins[m_notepad_slot] &&
                    m_wins[m_notepad_slot]->focused());
    Window::fill(fb, fw, fh, px + 1, iy, LAUNCHER_W - 2, LAUNCHER_IH,
                 np_foc ? lbord : lpanel);
    Window::fill(fb, fw, fh, px + 5, iy + 5, 12, 12, col_scale(m_base_col, 4, 8));
    Window::draw_str(fb, fw, fh, px + 22, iy + (LAUNCHER_IH - 7) / 2,
                     "Notepad", 1, np_vis ? 0xFFCDD6F4u : 0xFF6C7086u);
    iy += LAUNCHER_IH;

    /* ── App entries ── */
    for (int i = 0; i < m_app_count; i++) {
        Window::fill(fb, fw, fh, px + 1, iy, LAUNCHER_W - 2, LAUNCHER_IH, lpanel);
        Window::fill(fb, fw, fh, px + 5, iy + 5, 12, 12, m_base_col);
        Window::draw_str(fb, fw, fh, px + 22, iy + (LAUNCHER_IH - 7) / 2,
                         m_apps[i].name, 1, 0xFFCDD6F4u);
        iy += LAUNCHER_IH;
    }
}

int Desktop::launcher_hit(int mx, int my) const {
    int fh = (int)fb_height();
    int ty = fh - TASKBAR_H;
    /* Apps button in taskbar */
    if (my >= ty && my < fh && mx >= 4 && mx < 4 + LAUNCHER_BTN_W)
        return -2;
    if (!m_launcher_open) return -3;
    int items = 4 + m_app_count;
    int ph    = items * LAUNCHER_IH + 8;
    int px    = 4;
    int py    = fh - TASKBAR_H - ph - 2;
    if (mx < px || mx >= px + LAUNCHER_W || my < py || my >= py + ph) return -3;
    int idx = (my - (py + 4)) / LAUNCHER_IH;
    if (idx < 0 || idx >= items) return -3;
    if (idx == 0) return -1;   /* Terminal */
    if (idx == 1) return -4;   /* Settings */
    if (idx == 2) return -6;   /* Tasks    */
    if (idx == 3) return -7;   /* Notepad  */
    return idx - 4;            /* discovered apps: 0..n-1 */
}

/* ── Settings window content renderer ─────────────────────────────────────── */

void Desktop::draw_settings_content() {
    if (m_settings_slot < 0) return;
    Window *w = m_wins[m_settings_slot];
    if (!w || !w->visible() || !w->pixels()) return;
    if (!m_settings_buf_dirty) return;
    m_settings_buf_dirty = false;

    uint32_t *buf = w->pixels();
    int fw = w->content_w(), fh = w->content_h();

    /* Background */
    Window::fill(buf, fw, fh, 0, 0, fw, fh, m_taskbar_bg);

    int sidebar_w = 130;
    Window::fill(buf, fw, fh, 0, 0, sidebar_w, fh, m_desktop_bg);
    Window::vline(buf, fw, fh, sidebar_w, 0, fh, WC_SURFACE1);

    /* Sidebar Tabs */
    const char *tabs[] = { "Personalization", "Input", "Time & Date", "System", "About" };
    int sy = 20;
    for (int i = 0; i < 5; i++) {
        uint32_t col = (i == m_settings_tab) ? WC_TEXT : WC_SUBTEXT;
        if (i == m_settings_tab) {
            Window::fill(buf, fw, fh, 0, sy - 4, sidebar_w, 20, col_scale(m_base_col, 2, 8));
            Window::vline(buf, fw, fh, 0, sy - 4, 20, m_base_col);
            Window::vline(buf, fw, fh, 1, sy - 4, 20, m_base_col);
        }
        Window::draw_str(buf, fw, fh, 12, sy, tabs[i], 1, col);
        sy += 30;
    }

    int cx = sidebar_w + 16;
    int cy = 20;
    int lx = cx;
    int vx = cx + 80;

    /* Draw a background panel for settings contents */
    Window::fill(buf, fw, fh, cx - 8, cy - 8, fw - cx - 8, fh - cy, col_scale(m_base_col, 1, 8));
    Window::hline(buf, fw, fh, cx - 8, cy - 8, fw - cx - 8, WC_SURFACE1);
    Window::vline(buf, fw, fh, cx - 8, cy - 8, fh - cy, WC_SURFACE1);

    if (m_settings_tab == 0) { // Personalization
        Window::draw_str(buf, fw, fh, lx, cy, "Personalization", 2, WC_TEXT); cy += 30;
        
        Window::draw_str(buf, fw, fh, lx, cy + 3, "Accent", 1, WC_SUBTEXT);
        for (int i = 0; i < PALETTE_SIZE; i++) {
            int bx = vx + i * 16;
            Window::fill(buf, fw, fh, bx, cy, 14, 14, PALETTE[i]);
            if (i == m_base_idx) {
                Window::hline(buf, fw, fh, bx - 2, cy - 2,  18, WC_TEXT);
                Window::hline(buf, fw, fh, bx - 2, cy + 14, 18, WC_TEXT);
                Window::vline(buf, fw, fh, bx - 2, cy - 2,  18, WC_TEXT);
                Window::vline(buf, fw, fh, bx + 14, cy - 2, 18, WC_TEXT);
            }
        }
        cy += 30;
        
        Window::draw_str(buf, fw, fh, lx, cy + 3, "Desktop", 1, WC_SUBTEXT);
        for (int i = 0; i < PALETTE_SIZE; i++) {
            int bx = vx + i * 16;
            uint32_t col = col_scale(PALETTE[i], 1, 8);
            Window::fill(buf, fw, fh, bx, cy, 14, 14, col);
            if (m_desktop_bg == col) {
                Window::hline(buf, fw, fh, bx - 2, cy - 2,  18, WC_TEXT);
                Window::hline(buf, fw, fh, bx - 2, cy + 14, 18, WC_TEXT);
                Window::vline(buf, fw, fh, bx - 2, cy - 2,  18, WC_TEXT);
                Window::vline(buf, fw, fh, bx + 14, cy - 2, 18, WC_TEXT);
            }
        }

    } else if (m_settings_tab == 1) { // Input
        Window::draw_str(buf, fw, fh, lx, cy, "Input Settings", 2, WC_TEXT); cy += 30;
        
        Window::draw_str(buf, fw, fh, lx, cy + 3, "Mouse Sens.", 1, WC_SUBTEXT);
        int sens = mouse_get_sens();
        char s_tmp[16]; u64_to_str(s_tmp, sens / 10);
        char s_str[16]; s_str[0] = '\0'; scat(s_str, 16, s_tmp); scat(s_str, 16, ".");
        u64_to_str(s_tmp, sens % 10); scat(s_str, 16, s_tmp);

        Window::fill(buf, fw, fh, vx, cy, 20, 14, col_scale(m_base_col, 2, 8));
        Window::draw_str(buf, fw, fh, vx + 6, cy + 3, "-", 1, WC_TEXT);

        Window::draw_str(buf, fw, fh, vx + 28, cy + 3, s_str, 1, WC_TEXT);

        Window::fill(buf, fw, fh, vx + 60, cy, 20, 14, col_scale(m_base_col, 2, 8));
        Window::draw_str(buf, fw, fh, vx + 66, cy + 3, "+", 1, WC_TEXT);

    } else if (m_settings_tab == 2) { // Time & Date
        Window::draw_str(buf, fw, fh, lx, cy, "Time & Date", 2, WC_TEXT); cy += 30;

        Window::draw_str(buf, fw, fh, lx, cy, "Auto Sync", 1, WC_SUBTEXT);
        /* Draw toggle switch */
        Window::fill(buf, fw, fh, vx, cy - 2, 32, 14, m_base_col);
        Window::fill(buf, fw, fh, vx + 18, cy - 1, 12, 12, WC_TEXT); // ON state
        cy += 20;

        Window::draw_str(buf, fw, fh, lx, cy, "Timezone", 1, WC_SUBTEXT);
        Window::draw_str(buf, fw, fh, vx, cy, "UTC", 1, WC_TEXT);
        cy += 20;

        /* Show current RTC time */
        char tmp[32];
        uint32_t ts = rtc_timestamp();
        uint32_t hr  = (ts / 3600) % 24;
        uint32_t min = (ts / 60) % 60;
        uint32_t sec = ts % 60;
        
        tmp[0] = (char)('0' + hr / 10); tmp[1] = (char)('0' + hr % 10); tmp[2] = ':';
        tmp[3] = (char)('0' + min / 10); tmp[4] = (char)('0' + min % 10); tmp[5] = ':';
        tmp[6] = (char)('0' + sec / 10); tmp[7] = (char)('0' + sec % 10); tmp[8] = '\0';
        Window::draw_str(buf, fw, fh, lx, cy, "Current Time", 1, WC_SUBTEXT);
        Window::draw_str(buf, fw, fh, vx, cy, tmp, 1, WC_TEXT);
        cy += 20;
        m_settings_buf_dirty = true; /* Force redraw for clock */

    } else if (m_settings_tab == 3) { // System
        Window::draw_str(buf, fw, fh, lx, cy, "System Info", 2, WC_TEXT); cy += 30;

        Window::draw_str(buf, fw, fh, lx, cy, "OS", 1, WC_SUBTEXT);
        Window::draw_str(buf, fw, fh, vx, cy, "phOS v0.2.0-dev (x86_64)", 1, WC_TEXT); cy += 16;

        char tmp[20] = {}; char line[64] = {};
        u64_to_str(tmp, (uint64_t)fb_width()); scat(line, 64, tmp); scat(line, 64, "x");
        u64_to_str(tmp, (uint64_t)fb_height()); scat(line, 64, tmp); scat(line, 64, " @ 32bpp");
        Window::draw_str(buf, fw, fh, lx, cy, "Display", 1, WC_SUBTEXT);
        Window::draw_str(buf, fw, fh, vx, cy, line, 1, WC_TEXT); cy += 16;

        uint64_t total_mb = pmm_total_page_count() * 4u / 1024u;
        uint64_t free_mb  = pmm_free_page_count()  * 4u / 1024u;
        uint64_t used_mb  = total_mb - free_mb;
        char mem[48] = {};
        u64_to_str(tmp, used_mb);   scat(mem, 48, tmp); scat(mem, 48, " MB used / ");
        u64_to_str(tmp, total_mb);  scat(mem, 48, tmp); scat(mem, 48, " MB total");
        Window::draw_str(buf, fw, fh, lx, cy, "Memory", 1, WC_SUBTEXT);
        Window::draw_str(buf, fw, fh, vx, cy, mem, 1, WC_TEXT); cy += 16;
        
        /* Draw memory bar */
        int bar_w = 160;
        int used_w = (int)((used_mb * bar_w) / total_mb);
        Window::fill(buf, fw, fh, vx, cy, bar_w, 6, WC_SURFACE1);
        Window::fill(buf, fw, fh, vx, cy, used_w, 6, m_base_col);
        cy += 16;

        uint64_t secs = pit_ticks() / 100u;
        char upt[24] = {};
        u64_to_str(tmp, secs); scat(upt, 24, tmp); scat(upt, 24, "s");
        Window::draw_str(buf, fw, fh, lx, cy, "Uptime", 1, WC_SUBTEXT);
        Window::draw_str(buf, fw, fh, vx, cy, upt, 1, WC_TEXT); cy += 16;
        m_settings_buf_dirty = true; /* Redraw for uptime */

    } else if (m_settings_tab == 4) { // About
        Window::draw_str(buf, fw, fh, lx, cy, "About", 2, WC_TEXT); cy += 30;

        Window::draw_str(buf, fw, fh, lx, cy, "Kernel", 1, WC_SUBTEXT);
        Window::draw_str(buf, fw, fh, vx, cy, "phOS -- Personal Hobby OS", 1, WC_TEXT); cy += 16;

        Window::draw_str(buf, fw, fh, lx, cy, "Version", 1, WC_SUBTEXT);
        Window::draw_str(buf, fw, fh, vx, cy, "0.1.0-dev", 1, WC_TEXT); cy += 16;

        Window::draw_str(buf, fw, fh, lx, cy, "Compiler", 1, WC_SUBTEXT);
        Window::draw_str(buf, fw, fh, vx, cy, "Clang (x86_64-elf)", 1, WC_TEXT); cy += 16;
    }
}

/* ── Desktop Context Menu ────────────────────────────────────────────────── */
static const char *desk_ctx_items[] = { "Terminal", "Files", "Settings", "Cancel", nullptr };

void Desktop::draw_desktop_ctx(uint32_t *buf, int fw, int fh) {
    int n = 0; while (desk_ctx_items[n]) n++;
    int w = 120, h = n * 15 + 2;
    int mx = m_desktop_ctx_x;
    int my = m_desktop_ctx_y;
    if (mx + w > fw) mx = fw - w;
    if (my + h > fh) my = fh - h;

    uint32_t bg = col_scale(m_base_col, 2, 8);
    Window::fill(buf, fw, fh, mx, my, w, h, bg);
    Window::hline(buf, fw, fh, mx, my, w, 0xFF45475Au);
    Window::hline(buf, fw, fh, mx, my + h - 1, w, 0xFF45475Au);
    Window::vline(buf, fw, fh, mx, my, h, 0xFF45475Au);
    Window::vline(buf, fw, fh, mx + w - 1, my, h, 0xFF45475Au);

    int ry = my + 1;
    for (int i = 0; i < n; i++) {
        Window::draw_str(buf, fw, fh, mx + 8, ry + 3, desk_ctx_items[i], 1, 0xFFCDD6F4u);
        ry += 15;
    }
}

/* ── Settings click handler ──────────────────────────────────────────────── */
void Desktop::handle_settings_click(int rel_x, int rel_y) {
    if (rel_x < 130) {
        int sy = 20 - 4;
        for (int i = 0; i < 5; i++) {
            if (rel_y >= sy && rel_y < sy + 20) {
                m_settings_tab = i;
                m_settings_buf_dirty = true;
                return;
            }
            sy += 30;
        }
        return;
    }

    int cx = 130 + 16;
    int cy = 20 + 30;

    if (m_settings_tab == 0) { // Personalization
        int vx = cx + 80;
        if (rel_y >= cy && rel_y < cy + 14) {
            for (int i = 0; i < PALETTE_SIZE; i++) {
                int bx = vx + i * 16;
                if (rel_x >= bx && rel_x < bx + 14) {
                    m_base_idx = i;
                    m_base_col = PALETTE[i];
                    apply_base_color(m_base_col);
                    return;
                }
            }
        }
        cy += 30;
        if (rel_y >= cy && rel_y < cy + 14) {
            for (int i = 0; i < PALETTE_SIZE; i++) {
                int bx = vx + i * 16;
                if (rel_x >= bx && rel_x < bx + 14) {
                    m_desktop_bg = col_scale(PALETTE[i], 1, 8);
                    m_settings_buf_dirty = true;
                    add_damage_rect(0, 0, (int)fb_width(), (int)fb_height() - TASKBAR_H);
                    return;
                }
            }
        }
    } else if (m_settings_tab == 1) { // Input
        int vx = cx + 80;
        if (rel_y >= cy && rel_y < cy + 14) {
            if (rel_x >= vx && rel_x < vx + 20) {
                int s = mouse_get_sens();
                if (s > 5) mouse_set_sens(s - 5);
                m_settings_buf_dirty = true;
            } else if (rel_x >= vx + 60 && rel_x < vx + 80) {
                int s = mouse_get_sens();
                if (s <= 45) mouse_set_sens(s + 5);
                m_settings_buf_dirty = true;
            }
        }
    }
}

/* ── File manager ────────────────────────────────────────────────────────── */

struct FMScanCtx {
    Desktop::FMEntry *entries;
    int              *count;
    int               max;
};

static void fm_scan_cb(const char *name, vfs_node_type_t type,
                       uint32_t size, void *ctx_) {
    FMScanCtx *ctx = (FMScanCtx *)ctx_;
    if (*ctx->count >= ctx->max) return;
    int i = *ctx->count;
    int j = 0;
    while (j < 47 && name[j]) { ctx->entries[i].name[j] = name[j]; j++; }
    ctx->entries[i].name[j] = '\0';
    ctx->entries[i].is_dir   = (type == VFS_DIR) ? 1 : 0;
    ctx->entries[i].size     = size;
    ctx->entries[i].modified = 0;
    (*ctx->count)++;
}

/* Format RTC timestamp (seconds since 2000-01-01) as "MMM DD" e.g. "Jan 15" */
static void fmt_date(char *buf, int bufsz, uint32_t ts) {
    if (bufsz < 7 || ts == 0) { buf[0] = '-'; buf[1] = '\0'; return; }
    static const uint8_t mdays[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    static const char *mname[12]   = {"Jan","Feb","Mar","Apr","May","Jun",
                                      "Jul","Aug","Sep","Oct","Nov","Dec"};
    uint32_t days = ts / 86400u;
    uint32_t year = 2000u;
    for (;;) {
        uint32_t diy = ((year % 4u == 0u) && (year % 100u != 0u || year % 400u == 0u))
                       ? 366u : 365u;
        if (days < diy) break;
        days -= diy; year++;
    }
    uint8_t month = 0;
    while (month < 12) {
        uint8_t md = mdays[month];
        if (month == 1u && ((year%4u==0u)&&(year%100u!=0u||year%400u==0u))) md = 29;
        if (days < md) break;
        days -= md; month++;
    }
    uint8_t day = (uint8_t)(days + 1u);
    const char *mn = mname[month < 12 ? month : 0];
    buf[0] = mn[0]; buf[1] = mn[1]; buf[2] = mn[2]; buf[3] = ' ';
    buf[4] = (char)('0' + day / 10u);
    buf[5] = (char)('0' + day % 10u);
    buf[6] = '\0';
}


/* ── Notepad ─────────────────────────────────────────────────────────────── */

/* Layout constants shared between draw and click handlers */
static constexpr int NP_MENUBAR_H  = 14;  /* menu bar height */
static constexpr int NP_MENU_BTN_X = 2;   /* "File" button left */
static constexpr int NP_MENU_BTN_W = 36;  /* "File" button width */
static constexpr int NP_DROP_W     = 72;  /* dropdown panel width */
static constexpr int NP_DROP_ITEM  = 14;  /* height of each dropdown item */
static constexpr int NP_DROP_ITEMS = 3;   /* New / Save / Load */
static constexpr int NP_TX         = 6;   /* text left margin */
static constexpr int NP_TY         = NP_MENUBAR_H + 3;  /* text top */
static constexpr int NP_LH         = 10;  /* line height */
static constexpr int NP_CW         = 7;   /* char width */
static const char *NP_DROP_LABELS[NP_DROP_ITEMS] = { "New", "Save", "Load" };

void Desktop::draw_notepad_content() {
    if (m_notepad_slot < 0) return;
    Window *w = m_wins[m_notepad_slot];
    if (!w || !w->visible() || !w->pixels()) return;
    if (!m_note_buf_dirty) return;
    m_note_buf_dirty = false;

    uint32_t *buf = w->pixels();
    int fw = w->content_w(), fh = w->content_h();

    uint32_t paper  = col_scale(m_base_col, 1, 8);
    uint32_t mbar   = col_scale(m_base_col, 2, 8);
    uint32_t mbord  = col_scale(m_base_col, 4, 8);
    uint32_t btn_bg = col_scale(m_base_col, 3, 8);
    uint32_t ink    = WC_TEXT;

    /* Full background */
    Window::fill(buf, fw, fh, 0, 0, fw, fh, paper);

    /* Menu bar */
    Window::fill(buf, fw, fh, 0, 0, fw, NP_MENUBAR_H, mbar);
    Window::hline(buf, fw, fh, 0, NP_MENUBAR_H, fw, mbord);

    /* "File" button */
    Window::fill(buf, fw, fh, NP_MENU_BTN_X, 1,
                 NP_MENU_BTN_W, NP_MENUBAR_H - 2,
                 m_note_menu_open ? mbord : btn_bg);
    Window::draw_str(buf, fw, fh,
                     NP_MENU_BTN_X + 4, (NP_MENUBAR_H - 7) / 2,
                     "File", 1, m_note_menu_open ? 0xFFCDD6F4u : WC_SUBTEXT);

    /* Status text (right-aligned in menu bar) */
    if (m_note_status_ticks > 0) {
        int sx = fw - 6;
        /* measure string width */
        for (const char *p = m_note_status; *p; p++) sx -= NP_CW;
        if (sx < NP_MENU_BTN_X + NP_MENU_BTN_W + 4) sx = NP_MENU_BTN_X + NP_MENU_BTN_W + 4;
        Window::draw_str(buf, fw, fh, sx, (NP_MENUBAR_H - 7) / 2,
                         m_note_status, 1, m_base_col);
    }

    /* Text area */
    int cx = NP_TX, cy = NP_TY;

    for (int i = 0; i <= m_note_len; i++) {
        /* Cursor */
        if (i == m_note_cursor) {
            bool cvis = (int)((pit_ticks() / 25u) & 1u);
            if (cvis) {
                for (int dy = 0; dy < NP_LH - 2; dy++) {
                    int px2 = cx, py2 = cy + dy;
                    if (px2 >= 0 && px2 < fw && py2 >= 0 && py2 < fh)
                        buf[(uint32_t)py2 * (uint32_t)fw + (uint32_t)px2] = m_base_col;
                }
            }
        }
        if (i == m_note_len) break;

        char c = m_note_buf[i];
        if (c == '\n') { cy += NP_LH; cx = NP_TX; if (cy + NP_LH > fh) break; continue; }
        if (cx + NP_CW > fw - NP_TX) { cy += NP_LH; cx = NP_TX; if (cy + NP_LH > fh) break; }
        char tmp[2] = { c, '\0' };
        Window::draw_str(buf, fw, fh, cx, cy, tmp, 1, ink);
        cx += NP_CW;
    }

    /* Dropdown overlay — drawn last so it's on top */
    if (m_note_menu_open) {
        int dx = NP_MENU_BTN_X;
        int dy = NP_MENUBAR_H + 1;
        int dh = NP_DROP_ITEMS * NP_DROP_ITEM + 4;
        uint32_t dpanel = col_scale(m_base_col, 3, 8);
        Window::fill(buf, fw, fh, dx, dy, NP_DROP_W, dh, dpanel);
        Window::hline(buf, fw, fh, dx, dy,          NP_DROP_W, mbord);
        Window::hline(buf, fw, fh, dx, dy + dh - 1, NP_DROP_W, mbord);
        Window::vline(buf, fw, fh, dx,                   dy, dh, mbord);
        Window::vline(buf, fw, fh, dx + NP_DROP_W - 1,  dy, dh, mbord);
        for (int i = 0; i < NP_DROP_ITEMS; i++) {
            int iy = dy + 2 + i * NP_DROP_ITEM;
            Window::draw_str(buf, fw, fh, dx + 6, iy + (NP_DROP_ITEM - 7) / 2,
                             NP_DROP_LABELS[i], 1, WC_TEXT);
        }
    }
}

void Desktop::handle_notepad_key(uint32_t key) {
    /* Key encoding: low byte = ASCII, 0x100+ = special */
    static constexpr uint32_t KEY_BACKSPACE = 0x08;
    static constexpr uint32_t KEY_ENTER     = 0x0D;
    static constexpr uint32_t KEY_ESC       = 0x1B;
    static constexpr uint32_t KEY_LEFT      = 0x100;
    static constexpr uint32_t KEY_RIGHT     = 0x101;
    static constexpr uint32_t KEY_HOME      = 0x102;
    static constexpr uint32_t KEY_END       = 0x103;

    /* Escape always closes the menu */
    if (key == KEY_ESC) {
        if (m_note_menu_open) { m_note_menu_open = false; m_note_buf_dirty = true; }
        return;
    }
    /* While menu is open, block text edits */
    if (m_note_menu_open) return;

    if (key == KEY_BACKSPACE) {
        if (m_note_cursor > 0) {
            /* Shift chars left */
            for (int i = m_note_cursor - 1; i < m_note_len - 1; i++)
                m_note_buf[i] = m_note_buf[i + 1];
            m_note_len--;
            m_note_cursor--;
            m_note_buf_dirty = true;
        }
    } else if (key == KEY_ENTER) {
        if (m_note_len < NOTE_BUF - 1) {
            for (int i = m_note_len; i > m_note_cursor; i--)
                m_note_buf[i] = m_note_buf[i - 1];
            m_note_buf[m_note_cursor] = '\n';
            m_note_len++;
            m_note_cursor++;
            m_note_buf_dirty = true;
        }
    } else if (key == KEY_LEFT) {
        if (m_note_cursor > 0) { m_note_cursor--; m_note_buf_dirty = true; }
    } else if (key == KEY_RIGHT) {
        if (m_note_cursor < m_note_len) { m_note_cursor++; m_note_buf_dirty = true; }
    } else if (key == KEY_HOME) {
        m_note_cursor = 0; m_note_buf_dirty = true;
    } else if (key == KEY_END) {
        m_note_cursor = m_note_len; m_note_buf_dirty = true;
    } else if (key >= 0x20 && key < 0x100) {
        /* Printable ASCII — close menu first if open */
        m_note_menu_open = false;
        if (m_note_len < NOTE_BUF - 1) {
            for (int i = m_note_len; i > m_note_cursor; i--)
                m_note_buf[i] = m_note_buf[i - 1];
            m_note_buf[m_note_cursor] = (char)key;
            m_note_len++;
            m_note_cursor++;
            m_note_buf_dirty = true;
        }
    }
}

/* ── Notepad — File menu click handling ─────────────────────────────────── */

/* Simple memset shim since we're in freestanding C++ */
static void note_memset(char *dst, char v, int len) {
    for (int i = 0; i < len; i++) dst[i] = v;
}

void Desktop::handle_notepad_click(int rel_x, int rel_y) {
    /* ── If dropdown is open, check if click lands inside it ── */
    if (m_note_menu_open) {
        int dx = NP_MENU_BTN_X;
        int dy = NP_MENUBAR_H + 1;
        int dh = NP_DROP_ITEMS * NP_DROP_ITEM + 4;
        bool inside = (rel_x >= dx && rel_x < dx + NP_DROP_W &&
                       rel_y >= dy && rel_y < dy + dh);
        if (inside) {
            int row = (rel_y - dy - 2) / NP_DROP_ITEM;
            if (row >= 0 && row < NP_DROP_ITEMS) {
                switch (row) {
                case 0: /* New */
                    note_memset(m_note_buf, 0, m_note_len > 0 ? m_note_len : 1);
                    m_note_len    = 0;
                    m_note_cursor = 0;
                    /* set status */
                    m_note_status[0]='N'; m_note_status[1]='e'; m_note_status[2]='w';
                    m_note_status[3]='\0';
                    m_note_status_ticks = 60;
                    break;
                case 1: /* Save */
                    vfs_unlink("user/notes.txt");
                    {
                        int sfd = vfs_creat("user/notes.txt");
                        if (sfd >= 0) {
                            vfs_write(sfd, m_note_buf, (uint32_t)m_note_len);
                            vfs_close(sfd);
                            m_note_status[0]='S'; m_note_status[1]='a'; m_note_status[2]='v';
                            m_note_status[3]='e'; m_note_status[4]='d'; m_note_status[5]='\0';
                        } else {
                            m_note_status[0]='E'; m_note_status[1]='r'; m_note_status[2]='r';
                            m_note_status[3]='o'; m_note_status[4]='r'; m_note_status[5]='\0';
                        }
                    }
                    m_note_status_ticks = 60;
                    break;
                case 2: /* Load */
                    {
                        vfs_stat_t st;
                        if (vfs_stat("user/notes.txt", &st) == 0 && st.size > 0) {
                            int lfd = vfs_open("user/notes.txt");
                            if (lfd >= 0) {
                                uint32_t to_read = st.size < (uint32_t)(NOTE_BUF - 1)
                                                   ? st.size : (uint32_t)(NOTE_BUF - 1);
                                int r = vfs_read(lfd, m_note_buf, to_read);
                                vfs_close(lfd);
                                m_note_len    = r > 0 ? r : 0;
                                m_note_cursor = m_note_len;
                                m_note_status[0]='L'; m_note_status[1]='o'; m_note_status[2]='a';
                                m_note_status[3]='d'; m_note_status[4]='e'; m_note_status[5]='d';
                                m_note_status[6]='\0';
                            } else {
                                m_note_status[0]='E'; m_note_status[1]='r'; m_note_status[2]='r';
                                m_note_status[3]='\0';
                            }
                        } else {
                            m_note_status[0]='N'; m_note_status[1]='o'; m_note_status[2]='t';
                            m_note_status[3]='h'; m_note_status[4]='i'; m_note_status[5]='n';
                            m_note_status[6]='g'; m_note_status[7]=' '; m_note_status[8]='s';
                            m_note_status[9]='a'; m_note_status[10]='v'; m_note_status[11]='e';
                            m_note_status[12]='d'; m_note_status[13]='\0';
                        }
                        m_note_status_ticks = 60;
                    }
                    break;
                }
            }
        }
        m_note_menu_open = false;
        m_note_buf_dirty = true;
        return;
    }

    /* ── Click on "File" button in menu bar ── */
    if (rel_y >= 1 && rel_y < NP_MENUBAR_H - 1 &&
        rel_x >= NP_MENU_BTN_X && rel_x < NP_MENU_BTN_X + NP_MENU_BTN_W) {
        m_note_menu_open = true;
        m_note_buf_dirty = true;
        return;
    }

    /* ── Click in text area — close any open menu ── */
    m_note_menu_open = false;
    m_note_buf_dirty = true;
}

/* ── Task manager ────────────────────────────────────────────────────────── */

void Desktop::draw_taskmgr_content() {
    if (m_taskmgr_slot < 0) return;
    Window *w = m_wins[m_taskmgr_slot];
    if (!w || !w->visible() || !w->pixels()) return;

    /* Rate-limit: redraw at ~5 Hz (every 20 ticks at 100 Hz) */
    uint64_t now = pit_ticks();
    if (now - m_taskmgr_last_draw < 20) return;
    m_taskmgr_last_draw = now;

    /* ── Sample metrics into ring buffers ─────────────────────────────── */

    /* CPU: sum all task ticks, delta vs last sample */
    task_snap_t snaps[MAX_TASKS];
    int nsnaps = sched_snapshot(snaps, MAX_TASKS);
    uint64_t tot = sched_total_ticks();
    uint64_t dtot = (tot > m_tm_total_ticks) ? (tot - m_tm_total_ticks) : 1;

    /* Ticks spent in wm task = "doing real work"; shell idle is the rest */
    uint64_t busy = 0;
    for (int i = 0; i < nsnaps; i++) {
        /* Find previous ticks for this task by tid */
        for (int j = 0; j < MAX_TASKS; j++) {
            /* We store ticks indexed by position; match by order */
            (void)j;
        }
        /* Sum all non-shell tasks as "busy" (shell blocks on input) */
        uint64_t prev = (i < MAX_TASKS) ? m_tm_task_ticks[i] : 0;
        uint64_t dtask = (snaps[i].run_ticks > prev)
                         ? (snaps[i].run_ticks - prev) : 0;
        m_tm_task_ticks[i] = snaps[i].run_ticks;
        /* Everything counts as busy except the idle kernel loop */
        busy += dtask;
    }
    m_tm_total_ticks = tot;
    uint8_t cpu_pct = (uint8_t)((busy * 100u) / dtot);
    if (cpu_pct > 100u) cpu_pct = 100u;

    /* RAM */
    uint64_t total_pages = pmm_total_page_count();
    uint64_t free_pages  = pmm_free_page_count();
    uint8_t ram_pct = (total_pages > 0)
        ? (uint8_t)(((total_pages - free_pages) * 100u) / total_pages)
        : 0u;

    /* Disk — expensive ATA scan, refresh every 500 ticks (~5 s) */
    if (now - m_disk_last_refresh >= 500 || m_disk_last_refresh == 0) {
        phfs_stats_t dstat = {};
        phfs_get_stats(&dstat);
        m_disk_cache.total = dstat.total_data_sectors;
        m_disk_cache.used  = dstat.used_data_sectors;
        m_disk_cache.files = dstat.file_count;
        m_disk_cache.dirs  = dstat.dir_count;
        m_disk_last_refresh = now;
    }
    uint8_t disk_pct = (m_disk_cache.total > 0)
        ? (uint8_t)((m_disk_cache.used * 100u) / m_disk_cache.total)
        : 0u;

    /* Push to ring buffers */
    m_cpu_hist [m_hist_head] = cpu_pct;
    m_mem_hist [m_hist_head] = ram_pct;
    m_disk_hist[m_hist_head] = disk_pct;
    m_hist_head = (m_hist_head + 1) % TM_HIST;

    /* ── Draw ─────────────────────────────────────────────────────────── */
    uint32_t *buf = w->pixels();
    int fw = w->content_w(), fh = w->content_h();
    int lx = 10;

    Window::fill(buf, fw, fh, 0, 0, fw, fh, m_taskbar_bg);
    Window::draw_str(buf, fw, fh, lx, 8, "Task Manager", 2, WC_TEXT);
    Window::hline(buf, fw, fh, lx, 28, fw - lx * 2, WC_SURFACE1);

    /* ── Graph helper (filled area line graph) ───────────────────────── */
    /* Draws a TM_HIST-wide graph at (gx,gy) with dimensions gw x gh.
     * hist[] is a ring buffer, head points to the NEXT write slot. */
    auto draw_graph = [&](int gx, int gy, int gw, int gh,
                          const uint8_t *hist, uint32_t line_col) {
        /* Background */
        uint32_t gbg = col_scale(m_taskbar_bg, 3, 2); /* slightly lighter */
        Window::fill(buf, fw, fh, gx, gy, gw, gh, gbg);
        /* Border */
        Window::hline(buf, fw, fh, gx, gy,       gw, WC_SURFACE1);
        Window::hline(buf, fw, fh, gx, gy+gh-1,  gw, WC_SURFACE1);
        /* 50% guide line */
        uint32_t guide = col_scale(line_col, 1, 4);
        Window::hline(buf, fw, fh, gx, gy + gh/2, gw, guide);
        /* Plot samples oldest→newest (ring order) */
        for (int xi = 0; xi < gw && xi < TM_HIST; xi++) {
            int si = (m_hist_head + (TM_HIST - gw) + xi) % TM_HIST;
            int val = hist[si];
            int bar = (val * (gh - 2)) / 100;
            if (bar < 1) bar = 0;
            /* Fill column from bottom */
            for (int yi = 0; yi < bar; yi++) {
                int px = gx + xi;
                int py = gy + gh - 1 - yi;
                if (px < fw && py >= 0 && py < fh) {
                    /* Gradient: brighter near top of bar */
                    uint32_t c = (yi == bar - 1) ? line_col : col_scale(line_col, 2, 4);
                    buf[py * fw + px] = c;
                }
            }
        }
    };

    /* ── PERFORMANCE GRAPHS ──────────────────────────────────────────── */
    static constexpr int GW = 130;  /* graph width  */
    static constexpr int GH = 44;   /* graph height */
    static constexpr int GY = 34;   /* top of graph row */

    /* Graph positions: evenly spaced across window */
    int g1x = lx;
    int g2x = (fw - GW) / 2;
    int g3x = fw - lx - GW;

    draw_graph(g1x, GY, GW, GH, m_cpu_hist,  m_base_col);
    draw_graph(g2x, GY, GW, GH, m_mem_hist,  0xFF89B4FAu); /* blue */
    draw_graph(g3x, GY, GW, GH, m_disk_hist, 0xFFA6E3A1u); /* green */

    /* Labels + current values under graphs */
    int label_y = GY + GH + 3;
    {
        char tmp[8] = {}; tmp[0]='C';tmp[1]='P';tmp[2]='U';tmp[3]=' ';
        char pct[5] = {}; u64_to_str(pct+1, cpu_pct); pct[0]=' ';
        int pi = 0; while(pct[pi+1]) pi++;
        pct[pi+1]='%'; pct[pi+2]='\0';
        scat(tmp, 8, pct+1);
        Window::draw_str(buf, fw, fh, g1x,       label_y, "CPU",    1, WC_SUBTEXT);
        Window::draw_str(buf, fw, fh, g1x+GW-24, label_y, pct+1,   1, m_base_col);
        (void)tmp;
    }
    {
        char pct[8] = {}; u64_to_str(pct, ram_pct); int pi=0; while(pct[pi]) pi++; pct[pi]='%'; pct[pi+1]='\0';
        Window::draw_str(buf, fw, fh, g2x,       label_y, "RAM",    1, WC_SUBTEXT);
        Window::draw_str(buf, fw, fh, g2x+GW-24, label_y, pct,     1, 0xFF89B4FAu);
    }
    {
        char pct[8] = {}; u64_to_str(pct, disk_pct); int pi=0; while(pct[pi]) pi++; pct[pi]='%'; pct[pi+1]='\0';
        Window::draw_str(buf, fw, fh, g3x,       label_y, "DISK",   1, WC_SUBTEXT);
        Window::draw_str(buf, fw, fh, g3x+GW-24, label_y, pct,     1, 0xFFA6E3A1u);
    }

    /* ── Stats row ───────────────────────────────────────────────────── */
    int y = label_y + 14;
    Window::hline(buf, fw, fh, lx, y, fw - lx * 2, WC_SURFACE1); y += 7;

    /* RAM numbers */
    {
        uint64_t used_mb  = (total_pages - free_pages) * 4u / 1024u;
        uint64_t total_mb = total_pages * 4u / 1024u;
        char mem[48] = {}; char t[16] = {};
        u64_to_str(t, used_mb);   scat(mem, 48, t); scat(mem, 48, " MB / ");
        u64_to_str(t, total_mb);  scat(mem, 48, t); scat(mem, 48, " MB RAM");
        Window::draw_str(buf, fw, fh, lx, y, mem, 1, WC_TEXT); y += 12;
    }
    /* Disk numbers */
    {
        char ds[64] = {}; char t[16] = {};
        u64_to_str(t, m_disk_cache.used);  scat(ds, 64, t);
        scat(ds, 64, "/");
        u64_to_str(t, m_disk_cache.total); scat(ds, 64, t);
        scat(ds, 64, " sects  files:");
        u64_to_str(t, m_disk_cache.files); scat(ds, 64, t);
        scat(ds, 64, "  dirs:");
        u64_to_str(t, m_disk_cache.dirs);  scat(ds, 64, t);
        Window::draw_str(buf, fw, fh, lx, y, ds, 1, WC_SUBTEXT); y += 12;
    }
    /* Uptime */
    {
        char upt[32] = {}; char t[16] = {};
        u64_to_str(t, pit_ticks() / 100u); scat(upt, 32, "up ");
        scat(upt, 32, t); scat(upt, 32, "s");
        Window::draw_str(buf, fw, fh, lx, y, upt, 1, WC_OVERLAY0); y += 14;
    }

    Window::hline(buf, fw, fh, lx, y, fw - lx * 2, WC_SURFACE1); y += 7;

    /* ── PROCESSES ────────────────────────────────────────────────────── */
    Window::draw_str(buf, fw, fh, lx, y, "PROCESSES", 1, WC_SUBTEXT); y += 12;
    static const char *STATE_STR[3] = { "dead", "ready", "run" };
    for (int i = 0; i < nsnaps; i++) {
        uint32_t tc = (snaps[i].state == TASK_RUNNING) ? m_base_col :
                      (snaps[i].state == TASK_READY)   ? WC_TEXT    : WC_OVERLAY0;
        Window::fill(buf, fw, fh, lx, y, fw - lx * 2, 12, m_taskbar_bg);
        char tidstr[8] = {}; u64_to_str(tidstr, snaps[i].tid);
        Window::draw_str(buf, fw, fh, lx + 2,  y + 2, tidstr,           1, WC_OVERLAY0);
        Window::draw_str(buf, fw, fh, lx + 24, y + 2, snaps[i].name,    1, tc);
        const char *st = (snaps[i].state < 3) ? STATE_STR[snaps[i].state] : "?";
        Window::draw_str(buf, fw, fh, fw - 60, y + 2, st,               1, WC_OVERLAY0);
        /* Per-task CPU bar (run_ticks / total_ticks) */
        uint8_t tpct = (uint8_t)((snaps[i].run_ticks * 100u) / (tot > 0 ? tot : 1));
        if (tpct > 100u) tpct = 100u;
        int barw = (tpct * 40) / 100;
        Window::fill(buf, fw, fh, fw - 55, y + 3, 40, 6, col_scale(tc, 1, 3));
        if (barw > 0) Window::fill(buf, fw, fh, fw - 55, y + 3, barw, 6, tc);
        y += 13;
    }

    Window::hline(buf, fw, fh, lx, y + 2, fw - lx * 2, WC_SURFACE1); y += 8;

    /* ── WINDOWS ──────────────────────────────────────────────────────── */
    Window::draw_str(buf, fw, fh, lx, y, "WINDOWS", 1, WC_SUBTEXT); y += 12;
    for (int i = 0; i < MAX; i++) {
        if (!m_wins[i]) continue;
        bool foc = m_wins[i]->focused();
        uint32_t bg = foc ? col_scale(m_base_col, 3, 8) : m_taskbar_bg;
        Window::fill(buf, fw, fh, lx, y, fw - lx * 2, 12, bg);
        uint32_t dot = m_wins[i]->visible() ? m_base_col : WC_OVERLAY0;
        Window::fill(buf, fw, fh, lx + 2, y + 3, 6, 6, dot);
        Window::draw_str(buf, fw, fh, lx + 12, y + 2, m_wins[i]->title(), 1,
                         foc ? WC_TEXT : WC_SUBTEXT);
        char info[32] = {}; char t2[12] = {};
        u64_to_str(t2, (uint64_t)m_wins[i]->w()); scat(info, 32, t2);
        scat(info, 32, "x");
        u64_to_str(t2, (uint64_t)m_wins[i]->h()); scat(info, 32, t2);
        Window::draw_str(buf, fw, fh, fw - 60, y + 2, info, 1, WC_OVERLAY0);
        y += 13;
    }
}

/* ── App launcher ────────────────────────────────────────────────────────── */
void Desktop::launch_app(int idx) {
    if (idx == -1) {
        /* Show/focus terminal */
        if (m_wins[0]) {
            m_wins[0]->set_visible(true);
            focus_win(0);
        }
        return;
    }
    if (idx == -4) {
        /* Show/focus settings window, create it if needed */
        if (m_settings_slot >= 0 && !m_wins[m_settings_slot])
            m_settings_slot = -1;
        if (m_settings_slot < 0) {
            int scr_w = (int)fb_width(), scr_h = (int)fb_height();
            int sx = (scr_w - SETTINGS_W) / 2;
            int sy = (scr_h - (SETTINGS_H + Window::DECO_H) - TASKBAR_H) / 2;
            Window *swin = create("Settings", sx, sy, SETTINGS_W, SETTINGS_H);
            if (swin) {
                for (int i = 0; i < MAX; i++) {
                    if (m_wins[i] == swin) { m_settings_slot = i; break; }
                }
            }
        } else {
            m_wins[m_settings_slot]->set_visible(true);
            focus_win(m_settings_slot);
            m_settings_buf_dirty = true;
        }
        return;
    }

    if (idx == -6) {
        /* Show/focus task manager, create if needed */
        if (m_taskmgr_slot >= 0 && !m_wins[m_taskmgr_slot])
            m_taskmgr_slot = -1;
        if (m_taskmgr_slot < 0) {
            int scr_w = (int)fb_width(), scr_h = (int)fb_height();
            int tx = (scr_w - TASKMGR_W) / 2 + 20;
            int ty2 = (scr_h - (TASKMGR_H + Window::DECO_H) - TASKBAR_H) / 2;
            Window *tw = create("Tasks", tx, ty2, TASKMGR_W, TASKMGR_H);
            if (tw) {
                for (int i = 0; i < MAX; i++)
                    if (m_wins[i] == tw) { m_taskmgr_slot = i; break; }
            }
        } else {
            m_wins[m_taskmgr_slot]->set_visible(true);
            focus_win(m_taskmgr_slot);
        }
        return;
    }
    if (idx == -7) {
        /* Show/focus notepad, create if needed */
        if (m_notepad_slot >= 0 && !m_wins[m_notepad_slot])
            m_notepad_slot = -1;
        if (m_notepad_slot < 0) {
            int scr_w = (int)fb_width(), scr_h = (int)fb_height();
            int nx = (scr_w - NOTEPAD_W) / 2 - 20;
            int ny = (scr_h - (NOTEPAD_H + Window::DECO_H) - TASKBAR_H) / 2;
            Window *nw = create("Notepad", nx, ny, NOTEPAD_W, NOTEPAD_H);
            if (nw) {
                for (int i = 0; i < MAX; i++)
                    if (m_wins[i] == nw) { m_notepad_slot = i; break; }
                m_note_buf_dirty = true;
            }
        } else {
            m_wins[m_notepad_slot]->set_visible(true);
            focus_win(m_notepad_slot);
            m_note_buf_dirty = true;
        }
        return;
    }
    if (idx < 0 || idx >= m_app_count) return;
    /* Build full path: bin/<name> */
    char path[128];
    path[0]='b'; path[1]='i'; path[2]='n'; path[3]='/';
    int j = 4, k = 0;
    while (m_apps[idx].name[k] && j < 127) path[j++] = m_apps[idx].name[k++];
    path[j] = '\0';
    vfs_stat_t st;
    if (vfs_stat(path, &st) < 0 || st.type != VFS_FILE) {
        kprintf("[WM] launcher: %s not found\n", path); return;
    }
    uint32_t npages = (st.size + 4095u) / 4096u;
    if (!npages) npages = 1;
    uint8_t *buf_phys = (uint8_t *)pmm_alloc_pages((int)npages);
    if (!buf_phys) { kprintf("[WM] launcher: out of memory\n"); return; }
    uint8_t *buf = (uint8_t *)PHYS_TO_VIRT(buf_phys);
    int fd = vfs_open(path);
    if (fd < 0) { pmm_free_pages(buf_phys, npages); return; }
    uint32_t got = 0;
    int n;
    while ((n = vfs_read(fd, buf + got, st.size - got)) > 0) got += (uint32_t)n;
    vfs_close(fd);
    int tid = sched_spawn_user(buf, got, m_apps[idx].name);
    pmm_free_pages(buf_phys, npages);
    if (tid >= 0)
        kprintf("[WM] launcher: started '%s' [tid=%d]\n", m_apps[idx].name, tid);
    else
        kprintf("[WM] launcher: failed to start '%s'\n", m_apps[idx].name);
}

/* ── Autolaunch ──────────────────────────────────────────────────────────── */

void Desktop::autolaunch() {
    load_wallpaper();
    /* Refresh app list from VFS */
    scan_apps();
    /* Find browser.elf among discovered apps and launch it */
    for (int i = 0; i < m_app_count; i++) {
        const char *n = m_apps[i].name;
        if (n[0] == 'b' && n[1] == 'r' && n[2] == 'o' && n[3] == 'w' &&
            n[4] == 's' && n[5] == 'e' && n[6] == 'r' && n[7] == '.' &&
            n[8] == 'e' && n[9] == 'l' && n[10] == 'f' && n[11] == '\0') {
            launch_app(i);
            break;
        }
    }
}

/* ── Software cursor ─────────────────────────────────────────────────────── */

void Desktop::cursor_erase() {
    if (m_cx < 0) return;
    for (int cy = 0; cy < CH; cy++)
        for (int cx = 0; cx < CW; cx++)
            if (s_cursor[cy][cx])
                fb_put_pixel(m_cx + cx, m_cy + cy,
                             m_csave[cy * CW + cx]);
    m_cx = -1; m_cy = -1;
}

void Desktop::cursor_draw(int mx, int my) {
    for (int cy = 0; cy < CH; cy++) {
        for (int cx = 0; cx < CW; cx++) {
            uint8_t p = s_cursor[cy][cx];
            if (!p) continue;
            m_csave[cy * CW + cx] = fb_get_pixel(mx + cx, my + cy);
            fb_put_pixel(mx + cx, my + cy,
                         p == 1 ? 0xFF000000u : 0xFFFFFFFFu);
        }
    }
    m_cx = mx; m_cy = my;
}

/* ── init ────────────────────────────────────────────────────────────────── */

void Desktop::init() {
    if (!fb_ready()) { kprintf("[WM] framebuffer not ready\n"); return; }

    int sw = (int)fb_width();
    int sh = (int)fb_height();

    /* Desktop background */
    fb_fill(WM_DESKTOP_BG);

    /* Terminal window: title bar at (MARGIN, MARGIN), content fills the rest.
     * Leave TASKBAR_H pixels at the bottom for the taskbar. */
    int wx = WM_MARGIN;
    int wy = WM_MARGIN;
    int ww = sw - 2 * WM_MARGIN;
    int wh = sh - 2 * WM_MARGIN - Window::DECO_H - TASKBAR_H;

    /* Slot 0 is always the terminal */
    Window *term = new Window("Terminal", wx, wy, ww, wh, false);
    m_wins[0] = term;
    m_queues[0] = EventQueue{};
    m_count = 1;
    m_next_z = 1;
    term->set_z_order(0);
    term->set_focused(true);

    /* Paint content area until alloc_terminal_buf gives us the real buffer */
    fb_fill_rect(wx, wy + Window::DECO_H, ww, wh, WM_CONTENT_BG);
    fbcon_set_viewport(wx, wy + Window::DECO_H, ww, wh);

    /* Draw chrome once directly (before first tick) */
    uint32_t *shadow = (uint32_t *)fb_render_buf();
    int fw = sw, fh = sh;
    term->draw(shadow, fw, fh);
    fb_flush();

    kprintf("[WM] C++ Desktop ready  window=%dx%d  terminal=%dx%d\n",
            ww, wh + Window::DECO_H, ww, wh);
}

void Desktop::load_wallpaper() {
    vfs_stat_t st;
    if (vfs_stat("initrd/bg.png", &st) == 0 && st.size > 0) {
        int fd = vfs_open("initrd/bg.png");
        if (fd >= 0) {
            uint8_t *data = (uint8_t *)kmalloc(st.size);
            if (data) {
                vfs_read(fd, data, st.size);
                unsigned w = 0, h = 0;
                unsigned char *pixels = nullptr;
                unsigned err = lodepng_decode32(&pixels, &w, &h, data, st.size);
                if (!err && w == fb_width() && h == fb_height()) {
                    m_wallpaper = (uint32_t *)kmalloc(w * h * 4);
                    for(uint32_t i = 0; i < w * h; i++) {
                        uint8_t r = pixels[i*4 + 0];
                        uint8_t g = pixels[i*4 + 1];
                        uint8_t b = pixels[i*4 + 2];
                        m_wallpaper[i] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
                    }
                    kfree(pixels);
                    kprintf("[WM] Loaded wallpaper: initrd/bg.png\n");
                } else if (!err) {
                    kfree(pixels);
                }
                kfree(data);
            }
            vfs_close(fd);
        }
    }
}

/* ── alloc_terminal_buf ──────────────────────────────────────────────────── */

void Desktop::alloc_terminal_buf() {
    Window *term = terminal();
    if (!term || term->pixels()) return;

    int cw = term->content_w();
    int ch = term->content_h();
    if (cw <= 0 || ch <= 0) return;

    uint32_t bytes = (uint32_t)cw * (uint32_t)ch * 4u;
    uint32_t pages = (bytes + 4095u) / 4096u;
    uint32_t *buf_phys  = (uint32_t *)pmm_alloc_pages((int)pages);
    if (!buf_phys) {
        kprintf("[WM] alloc_terminal_buf: pmm_alloc_pages(%u) failed\n",
                (unsigned)pages);
        return;
    }
    uint32_t *buf = (uint32_t *)PHYS_TO_VIRT(buf_phys);

    term->set_pixels(buf, pages);
    fbcon_set_buffer(buf, (uint32_t)cw, (uint32_t)ch);
    fbcon_set_viewport(0, 0, cw, ch);
    kprintf("[WM] terminal backbuffer ready (%u pages)  %dx%d\n",
            (unsigned)pages, cw, ch);
}

/* ── tick ────────────────────────────────────────────────────────────────── */

void Desktop::tick() {
    if (!fb_ready()) return;

    int32_t mx  = mouse_x();
    int32_t my  = mouse_y();
    uint8_t btn = mouse_btn();
    uint8_t pressed = (uint8_t)(btn & ~m_prev_btn);
    uint8_t released = (uint8_t)(~btn & m_prev_btn);
    bool resize_dirty = false;
    bool layout_dirty = false;
    bool drag_dirty = false;

    /* ── Dragging ── */
    if (m_mode == Mode::Drag && m_iwin) {
        if (btn & 1) {
            int fw = (int)fb_width(), fh = (int)fb_height();
            int old_x = m_iwin->x();
            int old_y = m_iwin->y();
            int old_w = m_iwin->w();
            int old_h = m_iwin->h();
            int nx = (int)mx - m_ioff_x;
            int ny = (int)my - m_ioff_y;
            /* Clamp: title bar must stay on screen */
            if (nx < 0) nx = 0;
            if (ny < 0) ny = 0;
            if (nx + m_iwin->w() > fw) nx = fw - m_iwin->w();
            if (ny + Window::DECO_H + m_iwin->h() > fh - TASKBAR_H)
                ny = fh - TASKBAR_H - Window::DECO_H - m_iwin->h();
            if (nx != old_x || ny != old_y) {
                add_damage_rect(old_x - 2, old_y - 2,
                                old_w + 4, Window::DECO_H + old_h + 4);
                m_iwin->move(nx, ny);
                add_window_damage(m_iwin);
                drag_dirty = true;
            }
        } else {
            m_mode = Mode::Idle;
            m_iwin = nullptr;
        }
    }

    /* ── Resizing ── */
    if (m_mode == Mode::Resize && m_iwin) {
        if (btn & 1) {
            int delta_x = (int)mx - m_rstart_mx;
            int delta_y = (int)my - m_rstart_my;
            int nw = m_rstart_w + delta_x;
            int nh = m_rstart_h + delta_y;
            if (nw < 80)  nw = 80;
            if (nh < 40)  nh = 40;
            int scr_w = (int)fb_width(), scr_h = (int)fb_height();
            if (m_iwin->x() + nw > scr_w) nw = scr_w - m_iwin->x();
            if (m_iwin->y() + Window::DECO_H + nh > scr_h - TASKBAR_H)
                nh = scr_h - TASKBAR_H - m_iwin->y() - Window::DECO_H;
            if (nw != m_iwin->content_w() || nh != m_iwin->content_h()) {
                add_damage_rect(m_iwin->x() - 10, m_iwin->y() - 10, m_iwin->w() + 20, Window::DECO_H + m_iwin->h() + 20);
                m_iwin->set_size(nw, nh);
                add_window_damage(m_iwin);
                resize_dirty = true;
            }
        } else {
            /* Mouse released: commit resize by reallocating pixel buffer */
            int nw = m_iwin->content_w(), nh = m_iwin->content_h();
            resize_dirty = true;
            if (m_iwin->pixels()) {
                pmm_free_pages((void*)VIRT_TO_PHYS(m_iwin->pixels()), (uint64_t)m_iwin->pages());
                m_iwin->set_pixels(nullptr, 0);
            }
            uint32_t nbytes = (uint32_t)nw * (uint32_t)nh * 4u;
            uint32_t npages = (nbytes + 4095u) / 4096u;
            uint32_t *nbuf_phys  = (uint32_t *)pmm_alloc_pages((int)npages);
            if (nbuf_phys) {
                uint32_t *nbuf = (uint32_t *)PHYS_TO_VIRT(nbuf_phys);
                m_iwin->set_pixels(nbuf, npages);
                int slot = slot_of(m_iwin);
                if (slot == 0) {
                    fbcon_set_buffer(nbuf, (uint32_t)nw, (uint32_t)nh);
                    fbcon_set_viewport(0, 0, nw, nh);
                }
            }
            m_mode = Mode::Idle;
            m_iwin = nullptr;
        }
    }

    /* ── Button press: check launcher, taskbar, then window hit-test ── */
    if (pressed & 3) {   /* left (bit0) or right (bit1) */
        add_damage_rect(0, 0, (int)fb_width(), (int)fb_height());
        layout_dirty = true;
        bool is_right = (pressed & 2) && !(pressed & 1);
        if (m_desktop_ctx_open) {
            m_desktop_ctx_open = false;
            int n = 4;
            int cw = 120, ch = n * 15 + 2;
            int cx = m_desktop_ctx_x, cy = m_desktop_ctx_y;
            int fw_ = (int)fb_width(), fh_ = (int)fb_height();
            if (cx + cw > fw_) cx = fw_ - cw;
            if (cy + ch > fh_) cy = fh_ - ch;
            if (!is_right && mx >= cx && mx < cx + cw && my >= cy && my < cy + ch) {
                int idx = (my - cy - 1) / 15;
                if (idx == 0) launch_app(-1);
                else if (idx == 1) launch_app(-5);
                else if (idx == 2) launch_app(-4);
                m_prev_btn = btn; return;
            }
        }
        int lhit = (!is_right) ? launcher_hit((int)mx, (int)my) : -3;
        if (!is_right && lhit == -2) {
            /* Apps button: toggle launcher panel */
            m_launcher_open = !m_launcher_open;
            if (m_launcher_open) scan_apps();  /* refresh from VFS each open */
        } else if (lhit >= -7 && lhit != -3 && lhit != -2) {
            /* Launcher item: -7=Notepad, -6=Tasks, -5=Files, -4=Settings, -1=Terminal, >=0=app */
            m_launcher_open = false;
            launch_app(lhit);
        } else {
            /* lhit == -3: no launcher hit — close panel and do normal hit-test */
            m_launcher_open = false;
            /* Taskbar click: show+raise the window */
            int tbslot = taskbar_slot_at((int)mx, (int)my);
            if (tbslot >= 0) {
                m_wins[tbslot]->set_visible(true);
                focus_win(tbslot);
            } else {
            /* Build descending z-order for hit-testing */
            int order[MAX], cnt = 0;
            for (int i = 0; i < MAX; i++)
                if (m_wins[i] && m_wins[i]->visible()) order[cnt++] = i;
            for (int i = 1; i < cnt; i++) {    /* insertion sort descending */
                int k = i;
                while (k > 0 &&
                       m_wins[order[k-1]]->z_order() < m_wins[order[k]]->z_order()) {
                    int t = order[k]; order[k] = order[k-1]; order[k-1] = t; k--;
                }
            }

            bool hit_any = false;
            for (int oi = 0; oi < cnt; oi++) {
                Window *w = m_wins[order[oi]];
                Window::Zone zone = w->hit_test((int)mx, (int)my);
                if (zone == Window::Zone::None) continue;
                hit_any = true;

                focus_win(order[oi]);

                if (!is_right && zone == Window::Zone::CloseBtn) {
                    if (order[oi] == 0) {
                        /* Terminal: hide instead of destroy */
                        w->set_visible(false);
                    } else {
                        destroy(w->id());
                    }
                } else if (!is_right && zone == Window::Zone::MaximizeBtn) {
                    int fw = (int)fb_width(), fh = (int)fb_height();
                    /* Resize pixel buffer to match new content dimensions */
                    if (w->pixels()) {
                        pmm_free_pages((void*)VIRT_TO_PHYS(w->pixels()), (uint64_t)w->pages());
                        w->set_pixels(nullptr, 0);
                    }
                    w->toggle_maximize(fw, fh - TASKBAR_H);
                    int nw = w->content_w(), nh = w->content_h();
                    uint32_t nbytes = (uint32_t)nw * (uint32_t)nh * 4u;
                    uint32_t npages = (nbytes + 4095u) / 4096u;
                    uint32_t *nbuf_phys  = (uint32_t *)pmm_alloc_pages((int)npages);
                    if (nbuf_phys) {
                        uint32_t *nbuf = (uint32_t *)PHYS_TO_VIRT(nbuf_phys);
                        w->set_pixels(nbuf, npages);
                        /* If terminal window: retarget fbcon at new buffer */
                        if (order[oi] == 0) {
                            fbcon_set_buffer(nbuf, (uint32_t)nw, (uint32_t)nh);
                            fbcon_set_viewport(0, 0, nw, nh);
                        }
                    }
                } else if (!is_right && zone == Window::Zone::Titlebar) {
                    if (!w->fullscreen()) {
                        m_mode   = Mode::Drag;
                        m_iwin   = w;
                        m_ioff_x = (int)mx - w->x();
                        m_ioff_y = (int)my - w->y();
                    }
                } else if (!is_right && zone == Window::Zone::ResizeBR) {
                    m_mode      = Mode::Resize;
                    m_iwin      = w;
                    m_rstart_mx = (int)mx;
                    m_rstart_my = (int)my;
                    m_rstart_w  = w->content_w();
                    m_rstart_h  = w->content_h();
                } else if (zone == Window::Zone::Content) {
                    int rel_x = (int)mx - w->content_x();
                    int rel_y = (int)my - w->content_y();
                    int sl = order[oi];
                    if (sl == m_settings_slot)
                        handle_settings_click(rel_x, rel_y);
                    else if (sl == m_notepad_slot)
                        handle_notepad_click(rel_x, rel_y);
                    else
                        push_mouse_event(sl, (int32_t)rel_x, (int32_t)rel_y, btn);
                }
                break;
            }
            if (!hit_any && is_right && my < fb_height() - TASKBAR_H) {
                m_desktop_ctx_open = true;
                m_desktop_ctx_x = (int)mx;
                m_desktop_ctx_y = (int)my;
            }
            }
        }
    }

    (void)released;

    /* ── Send mouse drag/release events to focused user window ── */
    if (m_mode == Mode::Idle && !m_launcher_open) {
        bool moved = (mx != m_cx || my != m_cy);
        if ((moved && btn != 0) || (released & 3)) {
            int fslot = -1;
            for (int i = 1; i < MAX; i++) {
                if (m_wins[i] && m_wins[i]->focused()) { fslot = i; break; }
            }
            if (fslot > 0 && fslot != m_settings_slot && fslot != m_taskmgr_slot && fslot != m_notepad_slot) {
                int rel_x = (int)mx - m_wins[fslot]->content_x();
                int rel_y = (int)my - m_wins[fslot]->content_y();
                push_mouse_event(fslot, (int32_t)rel_x, (int32_t)rel_y, btn);
            }
        }
    }

    m_prev_btn = btn;

    /* ── Cursor blink ── */
    bool term_focused = (m_wins[0] && m_wins[0]->focused() && m_wins[0]->visible());
    fbcon_cursor_tick(pit_ticks(), term_focused ? 1 : 0);

    /* ── Notepad key input ── */
    if (m_notepad_slot >= 0 && m_wins[m_notepad_slot] &&
        m_wins[m_notepad_slot]->focused() && m_wins[m_notepad_slot]->visible()) {
        while (kb_wm_available()) {
            char c = (char)kb_wm_getchar();
            /* translate CR to newline */
            uint32_t key = (c == '\r') ? 0x0Du : (uint32_t)(unsigned char)c;
            handle_notepad_key(key);
        }
        /* Periodic cursor blink: mark dirty every 25 ticks so blink animates */
        if ((pit_ticks() % 25u) == 0u) m_note_buf_dirty = true;
    } else {
        /* ── User app key input: drain WM keyboard buffer into event queue ── */
        Window *fw = focused();
        if (fw && fw != m_wins[0]) {   /* not terminal */
            int fslot = -1;
            for (int i = 1; i < MAX; i++)
                if (m_wins[i] == fw) { fslot = i; break; }
            bool is_builtin = (fslot == m_settings_slot ||
                               fslot == m_taskmgr_slot  ||
                               fslot == m_notepad_slot);
            if (fslot > 0 && !is_builtin) {
                while (kb_wm_available()) {
                    char c = (char)kb_wm_getchar();
                    uint32_t key = (c == '\r') ? 0x0Du : (uint32_t)(unsigned char)c;
                    push_key_to_focused(key);
                }
            }
        }
    }
    /* Tick down status message */
    if (m_note_status_ticks > 0) {
        m_note_status_ticks--;
        m_note_buf_dirty = true;
    }

    /* ── Composite + cursor + flush ── */
    int content_dirty = fbcon_take_dirty();
    int note_dirty    = m_note_buf_dirty;   /* set by keystroke or blink tick */
    int cursor_moved  = ((int)mx != m_cx || (int)my != m_cy);

    if (cursor_moved) {
        if (m_cx >= 0) add_damage_rect(m_cx, m_cy, CW, CH);
        add_damage_rect((int)mx, (int)my, CW, CH);
    }

    int damage_x = 0, damage_y = 0, damage_w = 0, damage_h = 0;
    bool damage_dirty = take_damage_rect(&damage_x, &damage_y, &damage_w, &damage_h);
    int present_id = m_present_id;
    m_present_id = 0;
    Window *present_win = (present_id > 0) ? find(present_id) : nullptr;
    bool fast_present = present_win &&
                        !content_dirty && !note_dirty &&
                        !resize_dirty && !layout_dirty && !drag_dirty &&
                        can_fast_present(present_win);
    bool cursor_only = damage_dirty && cursor_moved &&
                       !fast_present &&
                       !content_dirty && !note_dirty &&
                       !resize_dirty && !layout_dirty && !drag_dirty;

    if (content_dirty || note_dirty || damage_dirty || resize_dirty || layout_dirty || drag_dirty) {
        cursor_erase();
        if (cursor_only) {
            cursor_draw((int)mx, (int)my);
            fb_flush_rect(damage_x, damage_y, damage_w, damage_h);
            return;
        }

        if (fast_present)
            present_win->draw((uint32_t *)fb_render_buf(), (int)fb_width(), (int)fb_height());
        else
            composite();

        cursor_draw((int)mx, (int)my);

        if (!content_dirty && !note_dirty && !resize_dirty && !layout_dirty && damage_dirty)
            fb_flush_rect(damage_x, damage_y, damage_w, damage_h);
        else
            fb_flush();
    }
}

/* ── Window management ───────────────────────────────────────────────────── */

Window *Desktop::create(const char *title, int x, int y, int w, int h) {
    /* Find a free slot (slot 0 is reserved for terminal) */
    int slot = -1;
    for (int i = 1; i < MAX; i++) {
        if (!m_wins[i]) { slot = i; break; }
    }
    if (slot < 0) { kprintf("[WM] no free window slot\n"); return nullptr; }

    Window *win = new Window(title, x, y, w, h, true);
    if (!win) return nullptr;

    win->set_z_order(m_next_z);
    m_wins[slot]  = win;
    m_queues[slot] = EventQueue{};
    m_queues[slot].owner_tid = sched_current()->tid;  /* track owner for stdin routing */
    m_count++;
    focus_win(slot);

    kprintf("[WM] window %d \"%s\" (%dx%d) @ (%d,%d)\n",
            win->id(), title, w, h, x, y);
    return win;
}

void Desktop::destroy(int id) {
    for (int i = 1; i < MAX; i++) {    /* slot 0 = terminal, never closed */
        if (m_wins[i] && m_wins[i]->id() == id) {
            add_window_damage(m_wins[i]);
            delete m_wins[i];
            m_wins[i] = nullptr;
            
            if (m_queues[i].owner_tid > 0) {
                sched_kill((int)m_queues[i].owner_tid);
            }
            
            m_queues[i] = EventQueue{};
            m_count--;
            /* Clear built-in slot trackers */
            if (i == m_settings_slot) m_settings_slot = -1;
            if (i == m_taskmgr_slot)  m_taskmgr_slot  = -1;
            if (i == m_notepad_slot)  m_notepad_slot   = -1;
            /* Re-focus topmost remaining window */
            int best = -1, best_z = -1;
            for (int j = 0; j < MAX; j++) {
                if (m_wins[j] && m_wins[j]->z_order() > best_z) {
                    best_z = m_wins[j]->z_order();
                    best   = j;
                }
            }
            if (best >= 0) focus_win(best);
            else           kb_set_wm_focus(0);  /* no windows → give keys back to shell */
            kprintf("[WM] destroyed window %d\n", id);
            return;
        }
    }
}

void Desktop::present(int id) {
    Window *w = find(id);
    if (!w) return;
    add_window_damage(w);
    if (m_present_id == 0)
        m_present_id = id;
    else if (m_present_id != id)
        m_present_id = -1;
}

void Desktop::raise(Window *w) {
    int s = slot_of(w);
    if (s >= 0) focus_win(s);
}

Window *Desktop::focused() const {
    for (int i = 0; i < MAX; i++)
        if (m_wins[i] && m_wins[i]->focused()) return m_wins[i];
    return nullptr;
}

int Desktop::focused_id() const {
    const Window *w = focused();
    return w ? w->id() : 0;
}

Window *Desktop::find(int id) const {
    for (int i = 0; i < MAX; i++)
        if (m_wins[i] && m_wins[i]->id() == id) return m_wins[i];
    return nullptr;
}

bool Desktop::get_info(int id, WindowInfo *out) const {
    const Window *w = find(id);
    if (!w || !out) return false;
    out->id         = w->id();
    out->x          = w->x();
    out->y          = w->y();
    out->w          = w->w();
    out->h          = w->h();
    out->pixels     = w->pixels();
    out->buf_pages  = w->pages();
    out->visible    = w->visible() ? 1 : 0;
    out->focused    = w->focused() ? 1 : 0;
    out->z_order    = w->z_order();
    out->owner_tid  = 0;   /* tid tracking not in Window — filled by callers */
    const char *t   = w->title();
    int i = 0;
    while (i < 47 && t[i]) { out->title[i] = t[i]; i++; }
    out->title[i] = '\0';
    return true;
}

/* ── Event queues ────────────────────────────────────────────────────────── */

void Desktop::push_key_to_focused(uint32_t key) {
    const Window *w = focused();
    if (!w) return;
    for (int i = 0; i < MAX; i++) {
        if (m_wins[i] == w) {
            EventQueue &q = m_queues[i];
            int next = (q.tail + 1) % EQ_LEN;
            if (next == q.head) return;   /* full */
            q.buf[q.tail].type = 1 /* WM_EVENT_KEY */;
            q.buf[q.tail].key  = key;
            q.buf[q.tail].mx   = 0;
            q.buf[q.tail].my   = 0;
            q.buf[q.tail].btn  = 0;
            q.tail = next;
            /* Also route printable chars + common controls to task stdin */
            if (q.owner_tid && key < 256)
                sched_task_stdin_push(q.owner_tid, (char)(unsigned char)key);
            return;
        }
    }
}

void Desktop::push_key_event(uint32_t owner_tid, uint32_t key) {
    int qi = find_queue_by_tid(owner_tid);
    if (qi < 0) return;
    EventQueue &q = m_queues[qi];
    int next = (q.tail + 1) % EQ_LEN;
    if (next == q.head) return;   /* full */
    q.buf[q.tail].type = 1 /* WM_EVENT_KEY */;
    q.buf[q.tail].key  = key;
    q.buf[q.tail].mx   = 0;
    q.buf[q.tail].my   = 0;
    q.buf[q.tail].btn  = 0;
    q.tail = next;
}

void Desktop::push_mouse_event(int slot, int32_t mx, int32_t my, uint8_t btn) {
    if (slot < 0 || slot >= MAX) return;
    EventQueue &q = m_queues[slot];
    int next = (q.tail + 1) % EQ_LEN;
    if (next == q.head) return;   /* full */
    q.buf[q.tail].type = 2 /* WM_EVENT_MOUSE */;
    q.buf[q.tail].key  = 0;
    q.buf[q.tail].mx   = mx;
    q.buf[q.tail].my   = my;
    q.buf[q.tail].btn  = btn;
    q.tail = next;
}

int Desktop::poll_event(uint32_t owner_tid,
                        uint8_t *out_type, uint32_t *out_key,
                        int32_t *out_mx, int32_t *out_my, uint8_t *out_btn) {
    int qi = find_queue_by_tid(owner_tid);
    /* Fallback: if TID not registered, use the focused (non-terminal) window's
     * queue.  User apps create windows without explicit TID registration so
     * owner_tid stays 0 in the queue; we find the right slot by focus. */
    if (qi < 0) {
        for (int i = 1; i < MAX; i++)
            if (m_wins[i] && m_wins[i]->focused()) { qi = i; break; }
    }
    if (qi < 0) return 0;
    EventQueue &q = m_queues[qi];
    if (q.head == q.tail) return 0;
    if (out_type) *out_type = q.buf[q.head].type;
    if (out_key)  *out_key  = q.buf[q.head].key;
    if (out_mx)   *out_mx   = q.buf[q.head].mx;
    if (out_my)   *out_my   = q.buf[q.head].my;
    if (out_btn)  *out_btn  = q.buf[q.head].btn;
    q.head = (q.head + 1) % EQ_LEN;
    return 1;
}

/* ══════════════════════════════════════════════════════════════════════════ *
 * extern "C" wrappers — implement the complete wm.h public API             *
 * ══════════════════════════════════════════════════════════════════════════ */

/*
 * wm_get() must return a pointer to a wm_window_t.  We keep a small static
 * cache for the last looked-up window so we can return a stable pointer
 * without heap allocation.
 */
static wm_window_t s_wget_cache;

extern "C" {

/* Lightweight flag set by the PIT IRQ (with interrupts off) */
static volatile int g_wm_tick_flag = 0;

void wm_init(void)        { Desktop::get().init(); }
void wm_alloc_buf(void)   { Desktop::get().alloc_terminal_buf(); }
void wm_autolaunch(void)  { Desktop::get().autolaunch(); }

/* Called from PIT IRQ — must be fast, no work here */
void wm_tick(void) { g_wm_tick_flag = 1; }

/* Kernel task body — runs with interrupts enabled, no IRQ constraints */
void wm_task_body(void) {
    for (;;) {
        if (g_wm_tick_flag) {
            g_wm_tick_flag = 0;
            Desktop::get().tick();
        } else {
            sched_sleep(1);
        }
    }
}

void wm_composite(void) {
    /* composite() is called inside tick(); callers that invoke wm_composite
     * directly (e.g. imgview) can call it explicitly here. */
    /* Not exposed as public, so re-use tick logic without cursor/flush. */
    /* No-op for now — tick handles everything. */
}

void wm_redraw_chrome(void) {
    /* No-op: chrome is redrawn every tick by composite(). */
}

void wm_mouse_tick(void) {
    /* Pointer events are now handled inside Desktop::tick(). */
}

void wm_present(int id) { Desktop::get().present(id); }

int wm_create(int x, int y, int w, int h, const char *title) {
    Window *win = Desktop::get().create(title, x, y, w, h);
    return win ? win->id() : -1;
}

void wm_destroy(int id) { Desktop::get().destroy(id); }

wm_window_t *wm_get(int id) {
    Desktop::WindowInfo info;
    if (!Desktop::get().get_info(id, reinterpret_cast<Desktop::WindowInfo *>(&info)))
        return nullptr;
    /* Copy into static cache so caller gets a valid pointer */
    s_wget_cache.id        = info.id;
    s_wget_cache.x         = info.x;
    s_wget_cache.y         = info.y;
    s_wget_cache.w         = info.w;
    s_wget_cache.h         = info.h;
    s_wget_cache.pixels    = info.pixels;
    s_wget_cache.buf_pages = info.buf_pages;
    s_wget_cache.visible   = info.visible;
    s_wget_cache.focused   = info.focused;
    s_wget_cache.z_order   = info.z_order;
    s_wget_cache.owner_tid = info.owner_tid;
    for (int i = 0; i < 48; i++) s_wget_cache.title[i] = info.title[i];
    return &s_wget_cache;
}

int wm_focused_id(void)   { return Desktop::get().focused_id(); }

int wm_window_count(void) { return Desktop::get().count(); }

void wm_list(void) {
    Desktop &d = Desktop::get();
    kprintf("  ID   VIS  FOC  Z   W     H    TITLE\n");
    for (int i = 0; i < 8; i++) {
        Desktop::WindowInfo info;
        if (!d.get_info(i + 1, &info)) continue;
        kprintf("  %-4d %-4d %-4d %-3d %-5d %-4d %s\n",
                info.id, info.visible, info.focused, info.z_order,
                info.w, info.h, info.title);
    }
}

void wm_push_key_to_focused(uint32_t key) {
    Desktop::get().push_key_to_focused(key);
}

void wm_push_key_event(uint32_t owner_tid, uint32_t key) {
    Desktop::get().push_key_event(owner_tid, key);
}

int wm_poll_event(uint32_t owner_tid, wm_event_t *out) {
    if (!out) return 0;
    uint8_t  type = 0;
    uint32_t key  = 0;
    int32_t  omx  = 0, omy = 0;
    uint8_t  obtn = 0;
    int r = Desktop::get().poll_event(owner_tid, &type, &key, &omx, &omy, &obtn);
    if (r) {
        out->type = type;
        out->key  = key;
        out->mx   = omx;
        out->my   = omy;
        out->btn  = obtn;
    }
    return r;
}

} /* extern "C" */


