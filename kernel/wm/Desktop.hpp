/*
 * Desktop.hpp — multi-window compositor and event dispatcher.
 *
 * Desktop is a singleton (Desktop::get()).  It manages the Window array,
 * software cursor, mouse interaction, and the 100 Hz tick registered with
 * the PIT.  It also exposes the per-window event queues used by shell tasks.
 */
#pragma once
#include <stdint.h>
#include "Window.hpp"

/* Keep the event constants accessible from C++ without including wm.h */
#define EQ_LEN 16

class Desktop {
public:
    /* ── Singleton ─────────────────────────────────────────────────── */
    static Desktop &get();

    /* ── Lifecycle ─────────────────────────────────────────────────── */

    /* Draw desktop background, create built-in terminal window.
     * Called from wm_init(). */
    void init();

    /* Allocate PMM content buffer and register it with fbcon.
     * Call after pmm_init() but before the first tick. */
    void alloc_terminal_buf();

    /* ── 100 Hz PIT hook ───────────────────────────────────────────── */
    void tick();

    /* ── Window management ─────────────────────────────────────────── */

    /* Create a window at (x,y) with content size w×h.
     * Allocates a PMM pixel buffer and auto-focuses.
     * Returns the new Window pointer, or nullptr on error. */
    Window *create(const char *title, int x, int y, int w, int h);

    /* Destroy and free a window by id. */
    void destroy(int id);

    /* Mark a window's screen area dirty after its backing buffer changed. */
    void present(int id);

    /* Bring w to the top of the Z-order and focus it. */
    void raise(Window *w);

    /* ── Autolaunch (called after VFS ready) ───────────────────────── */
    void autolaunch();

    /* ── Accessors ─────────────────────────────────────────────────── */
    Window *focused()          const;
    Window *find(int id)       const;
    Window *terminal()         const { return m_wins[0]; }
    int     count()            const { return m_count; }
    int     focused_id()       const;

    /* ── Event queues (one per slot, matched by owner_tid) ─────────── */
    struct EventQueue {
        struct {
            uint8_t  type;
            uint32_t key;
            int32_t  mx, my;
            uint8_t  btn;
        } buf[EQ_LEN];
        int      head, tail;
        uint32_t owner_tid;
    };

    void push_key_to_focused(uint32_t key);
    void push_key_event(uint32_t owner_tid, uint32_t key);
    void push_mouse_event(int slot, int32_t mx, int32_t my, uint8_t btn);
    int  poll_event(uint32_t owner_tid, uint8_t *out_type, uint32_t *out_key,
                   int32_t *out_mx, int32_t *out_my, uint8_t *out_btn);

    /* Fill a wm_window_t-compatible struct for C callers. */
    struct WindowInfo {
        int      id, x, y, w, h;
        uint32_t *pixels;
        uint32_t  buf_pages;
        int      visible, focused, z_order;
        uint32_t  owner_tid;
        char      title[48];
    };
    bool get_info(int id, WindowInfo *out) const;

    /* File-manager entry (public so file-scope callbacks can reference it) */
    struct FMEntry { char name[48]; uint8_t is_dir; uint32_t size; uint32_t modified; };

private:
    Desktop() = default;

    static constexpr int MAX = 8;
    static constexpr int CW  = 11;   /* cursor bitmap width  */
    static constexpr int CH  = 11;   /* cursor bitmap height */
    static constexpr int TASKBAR_H     = 28;  /* bottom taskbar height */
    static constexpr int TASKBAR_BTN_W = 130; /* taskbar button width */
    static constexpr int LAUNCHER_BTN_W = 58; /* "Apps" button in taskbar */
    static constexpr int LAUNCHER_W    = 180; /* launcher panel width */
    static constexpr int LAUNCHER_IH   = 26;  /* launcher item height */
    static constexpr int LAUNCHER_MAX  = 8;   /* max discoverable apps */
    static constexpr int SETTINGS_W    = 400; /* settings window content width  */
    static constexpr int SETTINGS_H    = 255; /* settings window content height */
    static constexpr int FILEMGR_W     = 380; /* file manager content width     */
    static constexpr int FILEMGR_H     = 240; /* file manager content height    */
    static constexpr int TASKMGR_W     = 440; /* task manager content width     */
    static constexpr int TASKMGR_H     = 370; /* task manager content height    */
    static constexpr int NOTEPAD_W     = 420; /* notepad content width          */
    static constexpr int NOTEPAD_H     = 260; /* notepad content height         */

    /* App launcher */
    struct AppEntry { char name[48]; };
    AppEntry m_apps[LAUNCHER_MAX] = {};
    int      m_app_count   = 0;
    bool     m_launcher_open = false;

    void scan_apps();
    void draw_launcher(uint32_t *fb, int fw, int fh);
    /* Returns: -2=Apps button, -4=Settings, -5=Files, -6=Tasks, -7=Notepad,
     *          -1=Terminal, >=0=app index, -3=none */
    int  launcher_hit(int mx, int my) const;
    void launch_app(int idx);  /* -1=term, -4=settings, -5=files, -6=tasks, -7=notepad, >=0=app */
    void draw_settings_content();
    void handle_settings_click(int rel_x, int rel_y);
    void draw_taskmgr_content();
    void draw_notepad_content();
    void handle_notepad_key(uint32_t key);
    void handle_notepad_click(int rel_x, int rel_y);
    void apply_base_color(uint32_t base); /* recompute full scheme from accent */

    Window     *m_wins[MAX]   = {};
    EventQueue  m_queues[MAX] = {};
    int         m_count        = 0;
    int         m_next_z       = 0;
    int         m_settings_slot = -1; /* slot of settings window, -1=not open */
    int         m_settings_tab  = 0;  /* 0=Personalization, 1=Input, 2=System, 3=About */
    int         m_taskmgr_slot  = -1; /* slot of task manager window          */
    int         m_notepad_slot  = -1; /* slot of notepad window               */
    int         m_base_idx    = 8;         /* index into PALETTE[] (8=Green) */
    uint32_t    m_base_col    = 0xFFA6E3A1u; /* full accent colour */
    uint32_t    m_desktop_bg  = 0xFF141C14u; /* col_scale(green,1,8) */
    uint32_t    m_taskbar_bg  = 0xFF293828u; /* col_scale(green,2,8) */
    uint32_t   *m_wallpaper   = nullptr;     /* wallpaper pixels (optional)  */



    /* Task manager: history ring buffers (sampled at ~5 Hz) */
    static constexpr int TM_HIST = 100;
    uint8_t  m_cpu_hist [TM_HIST] = {}; /* CPU busy % 0-100          */
    uint8_t  m_mem_hist [TM_HIST] = {}; /* RAM used % 0-100          */
    uint8_t  m_disk_hist[TM_HIST] = {}; /* phFS used % 0-100         */
    int      m_hist_head = 0;           /* next-write index (ring)   */
    /* Per-task tick snapshot for delta CPU% */
    uint64_t m_tm_task_ticks[MAX_TASKS] = {};
    uint64_t m_tm_total_ticks = 0;
    /* Task manager rate-limit */
    uint64_t m_taskmgr_last_draw  = 0; /* pit_ticks() at last sample (20-tick = 5Hz) */
    uint64_t m_disk_last_refresh  = 0; /* pit_ticks() at last phfs scan (500-tick = 5s) */
    /* Cached disk stats (expensive ATA scan, refreshed rarely) */
    struct { uint32_t total; uint32_t used; uint32_t files; uint32_t dirs; } m_disk_cache = {};

    /* Settings buf dirty flag */
    bool     m_settings_buf_dirty = true;

    /* Notepad state */
    static constexpr int NOTE_BUF = 2048;
    char     m_note_buf[NOTE_BUF]   = {};
    int      m_note_len             = 0;   /* chars in edit buffer */
    int      m_note_cursor          = 0;   /* cursor position */
    bool     m_note_buf_dirty       = true;
    bool     m_note_menu_open       = false;
    int      m_note_status_ticks    = 0;   /* frames left to show status msg */
    char     m_note_status[32]      = {};  /* status text e.g. "Saved" */

    /* Desktop context menu */
    bool     m_desktop_ctx_open     = false;
    int      m_desktop_ctx_x        = 0;
    int      m_desktop_ctx_y        = 0;

    /* Cursor state */
    int32_t  m_cx = -1, m_cy = -1;
    uint32_t m_csave[CW * CH] = {};

    /* Pending screen damage accumulated by syscalls or interaction handling. */
    int      m_damage_x = 0;
    int      m_damage_y = 0;
    int      m_damage_w = 0;
    int      m_damage_h = 0;
    int      m_present_id = 0; /* >0 single presented window, -1 multiple */

    /* Mouse interaction */
    enum class Mode { Idle, Drag, Resize };
    Mode    m_mode     = Mode::Idle;
    Window *m_iwin     = nullptr;    /* window being dragged or resized */
    int     m_ioff_x   = 0;
    int     m_ioff_y   = 0;
    int     m_rstart_mx = 0;         /* resize: mouse pos at start */
    int     m_rstart_my = 0;
    int     m_rstart_w  = 0;         /* resize: window size at start */
    int     m_rstart_h  = 0;
    uint8_t m_prev_btn  = 0;

    /* ── Private helpers ───────────────────────────────────────────── */
    void composite();
    void draw_desktop_ctx(uint32_t *fb, int fw, int fh);
    void cursor_erase();
    void cursor_draw(int mx, int my);
    void add_damage_rect(int x, int y, int w, int h);
    void add_window_damage(const Window *w);
    bool take_damage_rect(int *x, int *y, int *w, int *h);
    bool can_fast_present(const Window *w) const;
    void draw_taskbar(uint32_t *fb, int fw, int fh);
    int  taskbar_slot_at(int mx, int my) const;
    int  slot_of(const Window *w) const;
    int  find_queue_by_tid(uint32_t tid) const;
    void focus_win(int slot);

public:
    void load_wallpaper();

    static const uint8_t s_cursor[CH][CW];
};
