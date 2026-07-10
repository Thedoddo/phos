#include "libphos.h"

#define WIN_W 640
#define WIN_H 400
#define SIDEBAR_W 140
#define TOOLBAR_H 36
#define STATUSBAR_H 24

#define C_BASE 0xFF1E1E2E
#define C_MANTLE 0xFF181825
#define C_SURFACE 0xFF313244
#define C_SURFACE1 0xFF45475A
#define C_TEXT 0xFFCDD6F4
#define C_SUBTEXT 0xFFA6ADC8
#define C_BLUE 0xFF89B4FA
#define C_GREEN 0xFFA6E3A1
#define C_RED 0xFFF38BA8
#define C_YELLOW 0xFFF9E2AF

phos_dirent_t entries[128];
int num_entries = 0;
int selected = 0;
char current_dir[256] = "user/";

char file_preview[4096];
int is_preview_open = 0;

int ctx_open = 0;
int ctx_x = 0;
int ctx_y = 0;
int ctx_type = 0; // 0 = empty space, 1 = item
int ctx_target = -1;

int scroll_y = 0;

/* Returns string length */
static inline int slen(const char *s) { int l = 0; while (s[l]) l++; return l; }
/* String copy */
static inline void scpy(char *d, const char *s) { while (*s) *d++ = *s++; *d = '\0'; }
/* String concat */
static inline void scat(char *d, const char *s) { while (*d) d++; while (*s) *d++ = *s++; *d = '\0'; }
/* String char scan reverse */
static inline char *srchr(const char *s, int c) {
    const char *last = 0;
    while (*s) { if (*s == c) last = s; s++; }
    return (char *)last;
}
static inline int scmp(const char *a, const char *b) {
    while (*a && (*a == *b)) { a++; b++; }
    return *(const unsigned char*)a - *(const unsigned char*)b;
}

void ensure_visible() {
    int max_vis = (WIN_H - TOOLBAR_H - STATUSBAR_H) / 20;
    if (selected < scroll_y) {
        scroll_y = selected;
    } else if (selected >= scroll_y + max_vis) {
        scroll_y = selected - max_vis + 1;
    }
}

void load_dir() {
    num_entries = fs_readdir(current_dir, entries, 128);
    if (num_entries < 0) num_entries = 0;
    selected = 0;
    scroll_y = 0;
    is_preview_open = 0;
}

void enter_directory() {
    if (num_entries == 0) return;
    if (entries[selected].type != 1) return; // not a dir
    int len = slen(current_dir);
    if (current_dir[len-1] != '/') scat(current_dir, "/");
    scat(current_dir, entries[selected].name);
    scat(current_dir, "/");
    load_dir();
}

void up_directory() {
    int len = slen(current_dir);
    if (len <= 1) return; // Root
    if (current_dir[len-1] == '/') { current_dir[len-1] = '\0'; len--; }
    char *last_slash = srchr(current_dir, '/');
    if (last_slash) { *(last_slash + 1) = '\0'; }
    else { scpy(current_dir, "user/"); }
    load_dir();
}

void load_preview() {
    if (num_entries == 0) return;
    if (entries[selected].type == 1) return; // Directory
    
    char path[256];
    scpy(path, current_dir);
    if (path[slen(path)-1] != '/') scat(path, "/");
    scat(path, entries[selected].name);
    
    int fd = fs_open(path);
    if (fd < 0) {
        scpy(file_preview, "<Error opening file>");
        is_preview_open = 1;
        return;
    }
    
    int len = fs_read(fd, file_preview, 4095);
    if (len < 0) len = 0;
    file_preview[len] = '\0';
    fs_close(fd);
    
    is_preview_open = 1;
}

void create_test_file() {
    char path[256];
    scpy(path, current_dir);
    if (path[slen(path)-1] != '/') scat(path, "/");
    
    /* Find unique name */
    char name[32] = "newfile.txt";
    scat(path, name);
    int fd = fs_creat(path);
    if (fd >= 0) {
        const char *msg = "New empty file.\n";
        fs_write(fd, msg, slen(msg));
        fs_close(fd);
    }
    load_dir();
}

void create_test_dir() {
    char path[256];
    scpy(path, current_dir);
    if (path[slen(path)-1] != '/') scat(path, "/");
    scat(path, "New_Folder");
    fs_mkdir(path);
    load_dir();
}

void delete_item(int index) {
    if (index < 0 || index >= num_entries) return;
    char path[256];
    scpy(path, current_dir);
    if (path[slen(path)-1] != '/') scat(path, "/");
    scat(path, entries[index].name);
    fs_unlink(path);
    load_dir();
}

void render(wm_buf_t *buf) {
    /* Clear window */
    px_fill_rect(buf->pixels, buf->w, 0, 0, buf->w, buf->h, C_BASE);
    
    /* Left Sidebar */
    px_fill_rect(buf->pixels, buf->w, 0, 0, SIDEBAR_W, buf->h, C_MANTLE);
    px_vline(buf->pixels, buf->w, SIDEBAR_W, 0, buf->h, C_SURFACE1);
    
    px_str(buf->pixels, buf->w, buf->h, 12, 16, "Quick Access", 1, C_SUBTEXT);
    
    /* Sidebar Items */
    uint32_t c_u = scmp(current_dir, "user/") == 0 ? C_TEXT : C_SUBTEXT;
    uint32_t c_b = scmp(current_dir, "bin/") == 0 ? C_TEXT : C_SUBTEXT;
    
    if (scmp(current_dir, "user/") == 0) px_fill_rect(buf->pixels, buf->w, 4, 32, SIDEBAR_W - 8, 20, C_SURFACE);
    px_str(buf->pixels, buf->w, buf->h, 16, 38, "Home (user/)", 1, c_u);
    
    if (scmp(current_dir, "bin/") == 0) px_fill_rect(buf->pixels, buf->w, 4, 56, SIDEBAR_W - 8, 20, C_SURFACE);
    px_str(buf->pixels, buf->w, buf->h, 16, 62, "System (bin/)", 1, c_b);
    
    /* Top Toolbar */
    px_fill_rect(buf->pixels, buf->w, SIDEBAR_W + 1, 0, buf->w - SIDEBAR_W - 1, TOOLBAR_H, C_SURFACE);
    px_hline(buf->pixels, buf->w, SIDEBAR_W + 1, TOOLBAR_H, buf->w - SIDEBAR_W - 1, C_SURFACE1);
    
    /* Toolbar Buttons */
    int bx = SIDEBAR_W + 12;
    px_fill_rect(buf->pixels, buf->w, bx, 8, 50, 20, C_BASE);
    px_str(buf->pixels, buf->w, buf->h, bx + 6, 14, "< Back", 1, C_TEXT);
    bx += 56;
    
    px_fill_rect(buf->pixels, buf->w, bx, 8, 40, 20, C_BASE);
    px_str(buf->pixels, buf->w, buf->h, bx + 6, 14, "^ Up", 1, C_TEXT);
    bx += 46;
    
    px_fill_rect(buf->pixels, buf->w, bx, 8, 70, 20, C_BASE);
    px_str(buf->pixels, buf->w, buf->h, bx + 6, 14, "+ Folder", 1, C_TEXT);
    bx += 76;
    
    px_fill_rect(buf->pixels, buf->w, bx, 8, 60, 20, C_BASE);
    px_str(buf->pixels, buf->w, buf->h, bx + 6, 14, "+ File", 1, C_TEXT);
    
    /* Path display */
    px_str(buf->pixels, buf->w, buf->h, bx + 70, 14, current_dir, 1, C_SUBTEXT);

    /* Draw File List */
    int max_vis = (WIN_H - TOOLBAR_H - STATUSBAR_H) / 20;
    int y = TOOLBAR_H + 4;
    int lx = SIDEBAR_W + 12;
    int lw = buf->w - SIDEBAR_W - 24;
    
    for (int i = scroll_y; i < num_entries && i < scroll_y + max_vis; i++) {
        if (i == selected) {
            px_fill_rect(buf->pixels, buf->w, SIDEBAR_W + 4, y, buf->w - SIDEBAR_W - 8, 20, C_SURFACE);
        }
        
        uint32_t color = C_TEXT;
        if (entries[i].type == 1) { // Directory
            color = C_BLUE;
            px_fill_rect(buf->pixels, buf->w, lx, y + 6, 12, 8, C_BLUE);
            px_fill_rect(buf->pixels, buf->w, lx, y + 4, 5, 2, C_BLUE); // tab
        } else { // File
            px_fill_rect(buf->pixels, buf->w, lx, y + 4, 10, 12, C_TEXT);
            px_fill_rect(buf->pixels, buf->w, lx + 6, y + 4, 4, 4, C_BASE); // folded corner
            px_fill_rect(buf->pixels, buf->w, lx + 6, y + 6, 2, 2, C_TEXT); // folded corner flap
        }
        
        px_str(buf->pixels, buf->w, buf->h, lx + 20, y + 6, entries[i].name, 1, color);
        
        /* Size */
        char tmp[16];
        int s = entries[i].size;
        tmp[0] = '0' + (s / 100000) % 10;
        tmp[1] = '0' + (s / 10000) % 10;
        tmp[2] = '0' + (s / 1000) % 10;
        tmp[3] = '0' + (s / 100) % 10;
        tmp[4] = '0' + (s / 10) % 10;
        tmp[5] = '0' + (s) % 10;
        tmp[6] = 'B';
        tmp[7] = '\0';
        char *p = tmp; while (*p == '0' && p[1] != 'B') p++; // strip leading zeros
        if (entries[i].type != 1) {
            px_str(buf->pixels, buf->w, buf->h, SIDEBAR_W + lw - 50, y + 6, p, 1, C_SUBTEXT);
        }
        
        y += 20;
    }
    
    if (num_entries == 0) {
        px_str(buf->pixels, buf->w, buf->h, lx, y + 6, "(Empty Directory)", 1, C_SUBTEXT);
    }
    
    /* Preview Pane Overlay */
    if (is_preview_open) {
        int pw = 300;
        int ph = 240;
        int px = SIDEBAR_W + (buf->w - SIDEBAR_W - pw) / 2;
        int py = TOOLBAR_H + (WIN_H - TOOLBAR_H - STATUSBAR_H - ph) / 2;
        
        px_fill_rect(buf->pixels, buf->w, px, py, pw, ph, C_SURFACE);
        px_hline(buf->pixels, buf->w, px, py, pw, C_SURFACE1);
        px_hline(buf->pixels, buf->w, px, py + ph, pw, C_SURFACE1);
        px_vline(buf->pixels, buf->w, px, py, ph, C_SURFACE1);
        px_vline(buf->pixels, buf->w, px + pw, py, ph, C_SURFACE1);
        
        px_str(buf->pixels, buf->w, buf->h, px + 8, py + 8, "File Preview", 1, C_YELLOW);
        px_str(buf->pixels, buf->w, buf->h, px + pw - 20, py + 8, "[X]", 1, C_RED);
        px_hline(buf->pixels, buf->w, px, py + 24, pw, C_SURFACE1);
        
        char *s = file_preview;
        int cx = px + 8;
        int cy = py + 30;
        while (*s && cy < py + ph - 16) {
            if (*s == '\n') { cy += 12; cx = px + 8; }
            else {
                char ch[2] = { *s, '\0' };
                px_str(buf->pixels, buf->w, buf->h, cx, cy, ch, 1, C_TEXT);
                cx += 8;
                if (cx >= px + pw - 16) { cy += 12; cx = px + 8; }
            }
            s++;
        }
    }
    
    /* Status Bar */
    px_fill_rect(buf->pixels, buf->w, 0, buf->h - STATUSBAR_H, buf->w, STATUSBAR_H, C_MANTLE);
    px_hline(buf->pixels, buf->w, 0, buf->h - STATUSBAR_H, buf->w, C_SURFACE1);
    char st_buf[64] = "Items: ";
    char num[8];
    num[0] = '0' + (num_entries / 100) % 10;
    num[1] = '0' + (num_entries / 10) % 10;
    num[2] = '0' + (num_entries) % 10;
    num[3] = '\0';
    char *p = num; while (*p == '0' && p[1]) p++;
    scat(st_buf, p);
    px_str(buf->pixels, buf->w, buf->h, 8, buf->h - 16, st_buf, 1, C_SUBTEXT);
    
    /* Context Menu */
    if (ctx_open) {
        int cw = 120;
        int ch = (ctx_type == 0 ? 3 : 3) * 20 + 2;
        int cx = ctx_x;
        int cy = ctx_y;
        if (cx + cw > buf->w) cx = buf->w - cw;
        if (cy + ch > buf->h) cy = buf->h - ch;
        
        px_fill_rect(buf->pixels, buf->w, cx, cy, cw, ch, C_SURFACE1);
        px_fill_rect(buf->pixels, buf->w, cx+1, cy+1, cw-2, ch-2, C_SURFACE);
        
        if (ctx_type == 0) { // Empty space
            px_str(buf->pixels, buf->w, buf->h, cx + 8, cy + 6, "New Folder", 1, C_TEXT);
            px_str(buf->pixels, buf->w, buf->h, cx + 8, cy + 26, "New File", 1, C_TEXT);
            px_str(buf->pixels, buf->w, buf->h, cx + 8, cy + 46, "Cancel", 1, C_SUBTEXT);
        } else { // Item
            px_str(buf->pixels, buf->w, buf->h, cx + 8, cy + 6, "Open", 1, C_TEXT);
            px_str(buf->pixels, buf->w, buf->h, cx + 8, cy + 26, "Delete", 1, C_RED);
            px_str(buf->pixels, buf->w, buf->h, cx + 8, cy + 46, "Cancel", 1, C_SUBTEXT);
        }
    }
}

int main() {
    long win = wm_create(100, 100, WIN_W, WIN_H, "File Explorer");
    if (win < 0) exit(1);
    
    wm_buf_t buf;
    if (wm_get_buf(win, &buf) < 0) exit(1);
    
    load_dir();
    
    while (1) {
        wm_event_t ev;
        while (wm_poll(&ev)) {
            if (ev.type == WM_EVENT_KEY) {
                if (is_preview_open) {
                    if (ev.key == 0x1B || ev.key == '\b') is_preview_open = 0; // ESC or Backspace
                } else {
                    if (ev.key == 0x01 || ev.key == 'w') { // UP
                        if (selected > 0) { selected--; ensure_visible(); }
                    } else if (ev.key == 0x02 || ev.key == 's') { // DOWN
                        if (selected < num_entries - 1) { selected++; ensure_visible(); }
                    } else if (ev.key == '\n') { // ENTER
                        if (num_entries > 0) {
                            if (entries[selected].type == 1) enter_directory();
                            else load_preview();
                        }
                    } else if (ev.key == '\b') { // BACKSPACE
                        up_directory();
                    } else if (ev.key == 'n' || ev.key == 'N') {
                        create_test_file();
                    } else if (ev.key == 'd' || ev.key == 'D') {
                        delete_item(selected);
                    }
                }
            } else if (ev.type == WM_EVENT_MOUSE) {
                if (ev.btn & 2) { /* right click */
                    if (is_preview_open) continue;
                    ctx_open = 1;
                    ctx_x = ev.mx;
                    ctx_y = ev.my;
                    
                    /* Did we click an item? */
                    if (ev.mx >= SIDEBAR_W && ev.mx <= buf.w && ev.my >= TOOLBAR_H && ev.my <= buf.h - STATUSBAR_H) {
                        int idx = scroll_y + (ev.my - TOOLBAR_H - 4) / 20;
                        if (idx >= 0 && idx < num_entries) {
                            selected = idx;
                            ctx_type = 1;
                            ctx_target = idx;
                        } else {
                            ctx_type = 0;
                            ctx_target = -1;
                        }
                    } else {
                        ctx_type = 0;
                        ctx_target = -1;
                    }
                } else if (ev.btn & 1) { /* left click */
                    if (ctx_open) {
                        ctx_open = 0;
                        int cw = 120;
                        int ch = 3 * 20 + 2;
                        int cx = ctx_x;
                        int cy = ctx_y;
                        if (cx + cw > WIN_W) cx = WIN_W - cw;
                        if (cy + ch > WIN_H) cy = WIN_H - ch;
                        
                        if (ev.mx >= cx && ev.mx < cx + cw && ev.my >= cy && ev.my < cy + ch) {
                            int opt = (ev.my - cy) / 20;
                            if (ctx_type == 0) { // Empty space
                                if (opt == 0) create_test_dir();
                                else if (opt == 1) create_test_file();
                            } else { // Item
                                if (opt == 0) {
                                    if (entries[selected].type == 1) enter_directory();
                                    else load_preview();
                                }
                                else if (opt == 1) delete_item(selected);
                            }
                        }
                    } else if (is_preview_open) {
                        int pw = 300, ph = 240;
                        int px = SIDEBAR_W + (buf.w - SIDEBAR_W - pw) / 2;
                        int py = TOOLBAR_H + (WIN_H - TOOLBAR_H - STATUSBAR_H - ph) / 2;
                        if (ev.mx >= px + pw - 24 && ev.mx <= px + pw && ev.my >= py && ev.my <= py + 24) {
                            is_preview_open = 0;
                        }
                    } else {
                        /* Check toolbar buttons */
                        if (ev.my >= 8 && ev.my <= 28) {
                            int bx = SIDEBAR_W + 12;
                            if (ev.mx >= bx && ev.mx <= bx + 50) up_directory();
                            bx += 56;
                            if (ev.mx >= bx && ev.mx <= bx + 40) up_directory();
                            bx += 46;
                            if (ev.mx >= bx && ev.mx <= bx + 70) create_test_dir();
                            bx += 76;
                            if (ev.mx >= bx && ev.mx <= bx + 60) create_test_file();
                        }
                        
                        /* Check sidebar */
                        if (ev.mx < SIDEBAR_W) {
                            if (ev.my >= 32 && ev.my <= 52) { scpy(current_dir, "user/"); load_dir(); }
                            if (ev.my >= 56 && ev.my <= 76) { scpy(current_dir, "bin/"); load_dir(); }
                        }
                        
                        /* Check file list */
                        if (ev.mx >= SIDEBAR_W && ev.mx <= buf.w && ev.my >= TOOLBAR_H && ev.my <= buf.h - STATUSBAR_H) {
                            int idx = scroll_y + (ev.my - TOOLBAR_H - 4) / 20;
                            if (idx >= 0 && idx < num_entries) {
                                if (selected == idx) {
                                    if (entries[selected].type == 1) enter_directory();
                                    else load_preview();
                                } else {
                                    selected = idx;
                                }
                            }
                        }
                    }
                }
            }
        }
        
        render(&buf);
        wm_present(win);
        sleep_ticks(2);
    }
    
    return 0;
}
