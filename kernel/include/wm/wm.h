#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Window manager colours (Catppuccin Mocha) ─────────────────────────── */
#define WM_DESKTOP_BG    0xFF181825U   /* crust  — desktop fill            */
#define WM_BORDER_COLOR  0xFF45475AU   /* surface1 — window border         */
#define WM_TITLEBAR_BG   0xFF313244U   /* surface0 — title bar fill        */
#define WM_TITLEBAR_FG   0xFFCDD6F4U   /* text     — title text            */
#define WM_ACCENT        0xFF89B4FAU   /* blue     — title bar left strip  */
#define WM_CONTENT_BG    0xFF1E1E2EU   /* base     — window content area   */

/* ── Geometry ───────────────────────────────────────────────────────────── */
#define WM_MARGIN        20   /* desktop margin (px) on each side          */
#define WM_TITLEBAR_H    24   /* title bar height (px)                     */
#define WM_BORDER        1    /* border thickness (px)                     */
#define WM_DECO_H        WM_TITLEBAR_H

#define WM_MAX_WINDOWS   8
#define WM_USER_BUF_BASE 0x1000000ULL

/* ── Window descriptor ──────────────────────────────────────────────────── */
typedef struct {
    int      id;
    int      x, y, w, h;
    uint32_t *pixels;
    uint32_t  buf_pages;
    int      visible;
    int      focused;
    int      z_order;
    uint32_t owner_tid;
    char     title[48];
} wm_window_t;

/* ── Pixel buffer info (returned by SYS_WM_GET_BUF) ────────────────────── */
typedef struct {
    uint32_t *pixels;   /* PMM address of content pixel buffer (ARGB8888) */
    int       w;        /* content width  (pixels per row)                 */
    int       h;        /* content height                                  */
} wm_buf_t;

/* ── Input events ───────────────────────────────────────────────────────── */
#define WM_EVENT_NONE   0
#define WM_EVENT_KEY    1
#define WM_EVENT_MOUSE  2

typedef struct {
    uint8_t  type;
    uint32_t key;
    int32_t  mx, my;
    uint8_t  btn;
} wm_event_t;

/* ── Public API ─────────────────────────────────────────────────────────── */

/* Draw the desktop background + terminal window chrome, set fbcon viewport.
 * No-op if framebuffer is not ready. */
void wm_init(void);

/* Scan bin/ for apps and auto-launch browser.elf. Call after VFS is mounted. */
void wm_autolaunch(void);

/* Allocate the content backing buffer (requires PMM to be initialised first).
 * Call once from kernel_main after pmm_init(). */
void wm_alloc_buf(void);

/* Redraw just the window chrome (border, title bar, buttons) without
 * clearing the content area. Call after full-screen blits (e.g. imgview). */
void wm_redraw_chrome(void);

/* Create a window with content size w×h at (x,y). Returns id or -1. */
int  wm_create(int x, int y, int w, int h, const char *title);

/* Destroy a window and free its pixel buffer. */
void wm_destroy(int id);

/* No-op present hint. */
void wm_present(int id);

/* Process mouse movement/clicks against live windows. */
void wm_mouse_tick(void);

/* 100 Hz tick: moves cursor, handles title-bar drag, resize, close button.
 * Registered with pit_set_hook() after wm_init(). */
void wm_tick(void);

/* Kernel task body: call sched_spawn(wm_task_body, "wm") instead of
 * pit_set_hook(wm_tick).  Runs Desktop::tick() with interrupts enabled. */
void wm_task_body(void);

/* Composite all visible windows onto the framebuffer. */
void wm_composite(void);

/* Look up a window by id. */
wm_window_t *wm_get(int id);

/* Returns focused window id, or 0 if none. */
int  wm_focused_id(void);

/* Returns number of live windows. */
int  wm_window_count(void);

/* Print a summary of all open windows to the console. */
void wm_list(void);

/* Push a keyboard character to the focused window's event queue. */
void wm_push_key_to_focused(uint32_t key);

/* Push a key event to the window owned by a specific task. */
void wm_push_key_event(uint32_t owner_tid, uint32_t key);

/* Pop the next event for owner_tid. Returns 1 if event available, 0 if empty. */
int  wm_poll_event(uint32_t owner_tid, wm_event_t *out);

#ifdef __cplusplus
}
#endif

