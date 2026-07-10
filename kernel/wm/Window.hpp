/*
 * Window.hpp — per-window state, chrome rendering, and hit-testing.
 *
 * Each Window owns a pixel buffer (content area, allocated from PMM).
 * Window::draw() renders both chrome and the pixel buffer into a
 * flat 32-bit framebuffer (normally the shadow buffer from fb_render_buf()).
 */
#pragma once
#include <stdint.h>
#include <stddef.h>

/* Catppuccin Mocha palette (ARGB8888) */
#define WC_BASE     0xFF1E1E2Eu
#define WC_MANTLE   0xFF181825u
#define WC_SURFACE0 0xFF313244u
#define WC_SURFACE1 0xFF45475Au
#define WC_OVERLAY0 0xFF6C7086u
#define WC_TEXT     0xFFCDD6F4u
#define WC_SUBTEXT  0xFFA6ADC8u
#define WC_RED      0xFFED8796u
#define WC_YELLOW   0xFFF9E2AFu
#define WC_GREEN    0xFFA6E3A1u

class Window {
public:
    /* Decoration constants */
    static constexpr int TITLEBAR_H = 24;
    static constexpr int DECO_H     = TITLEBAR_H;  /* separator at y+DECO_H */

    /*
     * Create a window with its title bar at (x, y) and content size w×h.
     * If alloc_pixels is true, allocates a w*h pixel buffer from PMM.
     * The buffer can also be set later with set_pixels().
     */
    Window(const char *title, int x, int y, int w, int h,
           bool alloc_pixels = true);
    ~Window();

    Window(const Window &) = delete;
    Window &operator=(const Window &) = delete;

    /* ── Accessors ─────────────────────────────────────────────────── */
    int      id()       const { return m_id; }
    int      x()        const { return m_x;  }
    int      y()        const { return m_y;  }
    int      w()        const { return m_w;  }
    int      h()        const { return m_h;  }
    bool     focused()  const { return m_focused; }
    bool     visible()  const { return m_visible; }
    int      z_order()  const { return m_z; }
    uint32_t *pixels()  const { return m_pixels; }
    uint32_t  pages()   const { return m_pages; }
    const char *title() const { return m_title; }

    /* Content rectangle in screen coordinates */
    int content_x() const { return m_x; }
    int content_y() const { return m_y + DECO_H; }
    int content_w() const { return m_w; }
    int content_h() const { return m_h; }

    /* Mutators */
    void set_focused(bool f)               { m_focused = f; }
    void set_visible(bool v)               { m_visible = v; }
    void set_z_order(int z)                { m_z = z; }
    void move(int nx, int ny)              { m_x = nx; m_y = ny; }
    void set_size(int w, int h)            { m_w = w; m_h = h; }
    void set_pixels(uint32_t *p, uint32_t pg) {
        m_pixels = p; m_pages = pg;
        /* Record buffer dimensions so draw() clips correctly during resize */
        m_buf_w = (p ? m_w : 0);
        m_buf_h = (p ? m_h : 0);
    }
    void toggle_maximize(int scr_w, int scr_h); /* scr_h = screen height minus taskbar */
    bool fullscreen() const { return m_fullscreen; }

    /* ── Hit testing ───────────────────────────────────────────────── */
    enum class Zone { None, Titlebar, CloseBtn, MaximizeBtn, ResizeBR, Content };
    Zone hit_test(int mx, int my) const;

    /* ── Rendering ─────────────────────────────────────────────────── */
    /*
     * Draw chrome (border, titlebar, traffic lights, title text) and blit
     * the pixel buffer into fb[0..fw*fh-1] (packed, stride = fw).
     * fb should point to the shadow buffer (fb_render_buf()).
     */
    void draw(uint32_t *fb, int fw, int fh) const;

    /* ── Public pixel helpers (used by Desktop for taskbar) ─────────── */
    static inline void set_px(uint32_t *fb, int fw, int fh,
                               int x, int y, uint32_t col) {
        if ((unsigned)x < (unsigned)fw && (unsigned)y < (unsigned)fh)
            fb[y * fw + x] = col;
    }
    static void hline(uint32_t *fb, int fw, int fh,
                      int x, int y, int len, uint32_t col);
    static void vline(uint32_t *fb, int fw, int fh,
                      int x, int y, int len, uint32_t col);
    static void fill(uint32_t *fb, int fw, int fh,
                     int x, int y, int w, int h, uint32_t col);
    static void draw_str(uint32_t *fb, int fw, int fh,
                         int x, int y, const char *s, int scale, uint32_t col);

    /* ── Runtime colour scheme (set by Desktop::apply_base_color) ────── */
    static void set_scheme(uint32_t tb_focused, uint32_t tb_unfocused,
                           uint32_t border_focused, uint32_t maximize);

    /* ── Static id counter ─────────────────────────────────────────── */
    static void reset_ids() { s_next_id = 1; }

private:
    static int s_next_id;

    int       m_id;
    int       m_x, m_y;   /* title-bar top-left */
    int       m_w, m_h;   /* content dimensions */
    bool      m_focused    = true;
    bool      m_visible    = true;
    bool      m_fullscreen = false;
    int       m_z          = 0;
    int       m_saved_x    = 0;
    int       m_saved_y    = 0;
    int       m_saved_w    = 0;
    int       m_saved_h    = 0;
    uint32_t *m_pixels     = nullptr;
    uint32_t  m_pages      = 0;
    int       m_buf_w      = 0;   /* pixel buffer width  (may differ from m_w during resize) */
    int       m_buf_h      = 0;   /* pixel buffer height */
    char      m_title[48];

    /* ── Private pixel helpers ──────────────────────────────────────── */
    static void circle(uint32_t *fb, int fw, int fh,
                       int cx, int cy, int r, uint32_t col);
    static void draw_char(uint32_t *fb, int fw, int fh,
                          int px, int py, char c, int scale, uint32_t col);

    /* 5×7 bitmap font (ASCII 0x20–0x7E) */
    static const uint8_t s_font[][5];
};
