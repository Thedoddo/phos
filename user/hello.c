/* hello.c — phOS window demo
 *
 * Opens a floating window using the kernel WM syscalls.  The kernel compositor
 * draws the title bar, traffic-light buttons, and border automatically.
 * This process only paints the CONTENT area of the pixel buffer.
 * Press Q to close the window.
 */
#include "libphos.h"

/* Catppuccin Mocha colours (ARGB8888, full opaque) */
#define C_BASE    0xFF1E1E2E
#define C_MANTLE  0xFF181825
#define C_SURFACE 0xFF313244
#define C_TEXT    0xFFCDD6F4
#define C_SUBTEXT 0xFF6C7086
#define C_RED     0xFFED8796
#define C_YELLOW  0xFFF9E2AF
#define C_GREEN   0xFFA6E3A1
#define C_BLUE    0xFF89B4FA
#define C_MAUVE   0xFFCBA6F7

/* Window geometry — x,y is the OUTER top-left (title bar starts here).
 * w,h is the CONTENT size.  Total screen height = h + WM_DECO_H (28). */
#define WIN_X  660
#define WIN_Y  356
#define WIN_W  600
#define WIN_H  320

static uint32_t *px;
static int W = WIN_W, H = WIN_H;

/* ── Drawing helpers ──────────────────────────────────────────────────────── */
static void fill(int x, int y, int w, int h, uint32_t c) {
    px_fill_rect(px, W, x, y, w, h, c);
}

static void str(int x, int y, const char *s, int sc, uint32_t c) {
    px_str(px, W, H, x, y, s, sc, c);
}

/* ── Window content (content area only — no title bar here) ──────────────── */
static void draw_window(void) {
    /* Solid background */
    fill(0, 0, W, H, C_BASE);

    /* Description */
    str(24, 20, "This window is a real user-space process.", 1, C_TEXT);
    str(24, 36, "Launched by the kernel scheduler via sched_spawn_user().", 1, C_SUBTEXT);
    str(24, 52, "Communicates with the kernel WM through int 0x80 syscalls.", 1, C_SUBTEXT);

    /* Divider */
    fill(24, 76, W - 48, 1, C_SURFACE);

    /* Feature boxes */
    fill(24,  88, 165, 64, C_SURFACE);
    str(32,  97, "SYS_WM_CREATE", 1, C_BLUE);
    str(32, 113, "Allocates a pixel", 1, C_TEXT);
    str(32, 129, "buffer from PMM", 1, C_SUBTEXT);
    str(32, 145, "& maps it ring-3", 1, C_SUBTEXT);

    fill(200, 88, 170, 64, C_SURFACE);
    str(208,  97, "SYS_WM_PRESENT", 1, C_MAUVE);
    str(208, 113, "Compositor blends", 1, C_TEXT);
    str(208, 129, "buffer on top of", 1, C_SUBTEXT);
    str(208, 145, "the LVGL desktop", 1, C_SUBTEXT);

    fill(380, 88, 196, 64, C_SURFACE);
    str(388,  97, "SYS_WM_POLL", 1, C_GREEN);
    str(388, 113, "Keyboard events", 1, C_TEXT);
    str(388, 129, "routed to the", 1, C_SUBTEXT);
    str(388, 145, "focused window", 1, C_SUBTEXT);

    /* Key hint bar */
    fill(24, 172, W - 48, 36, C_MANTLE);
    str(32, 183, "Press Q to close  |  Drag title bar to move", 1, C_TEXT);

    /* WM info */
    str(24, 224, "Title bar, traffic lights, and border:", 1, C_SUBTEXT);
    str(24, 240, "  drawn by the kernel compositor, not by this process.", 1, C_SUBTEXT);

    /* Footer border */
    px_rect(px, W, 0, 0, W, H, C_SURFACE);
}

/* ── Entry point ──────────────────────────────────────────────────────────── */
int main(void) {
    long win_id = wm_create(WIN_X, WIN_Y, WIN_W, WIN_H, "Hello from user space!");
    if (win_id < 0) {
        puts("[hello] wm_create failed\n");
        exit(1);
    }

    wm_buf_t buf;
    if (wm_get_buf(win_id, &buf) < 0) {
        puts("[hello] wm_get_buf failed\n");
        exit(1);
    }
    px = buf.pixels;
    W  = buf.w;
    H  = buf.h;
    draw_window();
    wm_present(win_id);

    /* Event loop — yield every iteration to share CPU with the kernel GUI */
    wm_event_t ev;
    while (1) {
        if (wm_poll(&ev) && ev.type == WM_EVENT_KEY) {
            if (ev.key == 'q' || ev.key == 'Q') break;
        }
        yield();
    }

    wm_destroy(win_id);
    exit(0);
    return 0;
}


