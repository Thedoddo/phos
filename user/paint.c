/* paint.c — phOS primitive drawing/paint app (ring-3 userspace)
 *
 * Opens a WM window with a toolbar and canvas area.
 * Click and drag to draw.  Keyboard shortcuts for colours, brush size, clear.
 *
 * Launch from the phOS shell:  exec paint.elf
 *
 * Tools:
 *   B  — brush (freehand)
 *   L  — line (click & drag from start to end)
 *   R  — rectangle outline
 *   F  — filled rectangle
 *   O  — circle outline
 *   E  — filled circle (ellipse)
 *
 * Controls:
 *   1-8       — pick colour swatch
 *   [ / ]     — decrease / increase brush size (1–8)
 *   B/L/R/F/O/E — select tool
 *   C         — clear canvas
 *   Q         — quit
 *   Mouse     — click & drag to draw
 */
#include "libphos.h"

/* ── Window geometry ──────────────────────────────────────────────────────── */
#define WIN_X     100
#define WIN_Y     60
#define WIN_W    800
#define WIN_H    500

#define TOOLBAR_H 48   /* toolbar height in pixels */

/* ── Colours (ARGB8888, full opaque) ──────────────────────────────────────── */
#define C_BG       0xFF2D2D2D   /* toolbar background            */
#define C_CANVAS   0xFFFFFFFF   /* canvas background (white)     */
#define C_TOOLBTN  0xFF444444   /* toolbar button bg             */
#define C_TOOLTXT  0xFFCCCCCC   /* toolbar text                  */
#define C_BORDER   0xFF555555   /* toolbar border line           */
#define C_SEL      0xFFFFEE44   /* selection indicator           */
#define C_TOOL_SEL 0xFF88CCFF   /* selected tool highlight       */

/* Tool types */
#define TOOL_BRUSH   0
#define TOOL_LINE    1
#define TOOL_RECT    2
#define TOOL_FRECT   3
#define TOOL_CIRCLE  4
#define TOOL_FCIRCLE 5
#define TOOL_COUNT   6

static const char *g_tool_names[TOOL_COUNT] = {
    "Brush", "Line", "Rect", "F Rect", "Circle", "F Circ"
};
static const char  g_tool_keys[TOOL_COUNT] = {
    'B', 'L', 'R', 'F', 'O', 'E'
};

/* Palette — 8 colours */
static const uint32_t g_palette[] = {
    0xFF000000,  /* 1: black   */
    0xFFE03030,  /* 2: red     */
    0xFFFF8800,  /* 3: orange  */
    0xFFFFCC00,  /* 4: yellow  */
    0xFF44BB44,  /* 5: green   */
    0xFF3388FF,  /* 6: blue    */
    0xFF9933FF,  /* 7: purple  */
    0xFFEEEEEE,  /* 8: white   */
};
#define PAL_COUNT  ((int)(sizeof(g_palette) / sizeof(g_palette[0])))

/* ── State ────────────────────────────────────────────────────────────────── */
static uint32_t *g_px;          /* pixel buffer                */
static int       g_W, g_H;      /* buffer width/height (full)  */
static uint32_t  g_color;       /* current drawing colour      */
static int       g_brush;       /* brush radius 1..8           */
static int       g_tool;        /* current tool                */
static int       g_canvas_w;    /* content area width          */
static int       g_canvas_h;    /* content area height         */
static int       g_prev_mx;     /* previous mouse x (for drag) */
static int       g_prev_my;     /* previous mouse y            */
static int       g_start_mx;    /* drag start x                */
static int       g_start_my;    /* drag start y                */
static int       g_dragging;    /* 1 = left button held        */
static long      g_win;

/* ── Drawing helpers ──────────────────────────────────────────────────────── */
static void fill(int x, int y, int w, int h, uint32_t c) {
    px_fill_rect(g_px, g_W, x, y, w, h, c);
}

static void print(int x, int y, const char *s, uint32_t c) {
    px_str(g_px, g_W, g_H, x, y, s, 1, c);
}

/* Draw a filled circle (brush stamp) into the pixel buffer at (cx, cy). */
static void draw_dot(int cx, int cy, int r, uint32_t c) {
    int x0 = cx - r, x1 = cx + r;
    int y0 = cy - r, y1 = cy + r;
    if (y1 < TOOLBAR_H || y0 >= g_H) return;
    if (y0 < TOOLBAR_H) y0 = TOOLBAR_H;
    for (int y = y0; y <= y1 && y < g_H; y++) {
        for (int x = x0; x <= x1 && x < g_W; x++) {
            if (x < 0 || x >= g_W) continue;
            int dx = x - cx, dy = y - cy;
            if (dx * dx + dy * dy <= r * r)
                g_px[y * g_W + x] = c;
        }
    }
}

/* Draw a thick line from (x0,y0) to (x1,y1) with brush radius r.
 * Uses Bresenham's line algorithm then stamps dots along the line. */
static void draw_thick_line(int x0, int y0, int x1, int y1, int r, uint32_t c) {
    int dx = x1 - x0; if (dx < 0) dx = -dx;
    int dy = y1 - y0; if (dy < 0) dy = -dy;
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    int steps = (dx > dy ? dx : dy);
    if (steps < 1) steps = 1;
    int cx = x0, cy = y0;
    for (int i = 0; i <= steps; i++) {
        draw_dot(cx, cy, r, c);
        int e2 = err * 2;
        if (e2 > -dy) { err -= dy; cx += sx; }
        if (e2 <  dx) { err += dx; cy += sy; }
    }
}

/* Draw a 1-pixel-wide line (Bresenham's) */
static void draw_thin_line(int x0, int y0, int x1, int y1, uint32_t c) {
    int dx = x1 - x0; if (dx < 0) dx = -dx;
    int dy = y1 - y0; if (dy < 0) dy = -dy;
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    while (1) {
        if (x0 >= 0 && x0 < g_W && y0 >= TOOLBAR_H && y0 < g_H)
            g_px[y0 * g_W + x0] = c;
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 <  dx) { err += dx; y0 += sy; }
    }
}

/* Draw a rectangle outline from (x0,y0) to (x1,y1) */
static void draw_rect_outline(int x0, int y0, int x1, int y1, uint32_t c) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (y1 < TOOLBAR_H || y0 >= g_H || x0 >= g_W || x1 < 0) return;
    if (y0 < TOOLBAR_H) y0 = TOOLBAR_H;
    for (int x = x0; x <= x1 && x < g_W; x++) {
        if (x < 0) continue;
        if (y0 >= TOOLBAR_H && y0 < g_H) g_px[y0 * g_W + x] = c;
        if (y1 >= TOOLBAR_H && y1 < g_H) g_px[y1 * g_W + x] = c;
    }
    for (int y = y0; y <= y1 && y < g_H; y++) {
        if (y < TOOLBAR_H) continue;
        if (x0 >= 0 && x0 < g_W) g_px[y * g_W + x0] = c;
        if (x1 >= 0 && x1 < g_W) g_px[y * g_W + x1] = c;
    }
}

/* Draw a filled rectangle from (x0,y0) to (x1,y1) */
static void draw_rect_filled(int x0, int y0, int x1, int y1, uint32_t c) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (y1 < TOOLBAR_H || y0 >= g_H || x0 >= g_W || x1 < 0) return;
    if (y0 < TOOLBAR_H) y0 = TOOLBAR_H;
    for (int y = y0; y <= y1 && y < g_H; y++) {
        if (y < TOOLBAR_H) continue;
        for (int x = x0; x <= x1 && x < g_W; x++) {
            if (x >= 0) g_px[y * g_W + x] = c;
        }
    }
}

/* Draw a circle outline using Bresenham's midpoint algorithm */
static void draw_circle_outline(int cx, int cy, int rx, int ry, uint32_t col) {
    if (ry < 1) ry = 1;
    if (rx < 1) rx = 1;
    int x = 0, y = ry;
    int rx2 = rx * rx, ry2 = ry * ry;
    int p = ry2 - rx2 * ry + (rx2 >> 2);
    /* Region 1 */
    while (2 * x * ry2 < 2 * y * rx2) {
        int pts[][2] = {{ x, y}, {-x, y}, { x,-y}, {-x,-y}};
        for (int i = 0; i < 4; i++) {
            int px = cx + pts[i][0], py = cy + pts[i][1];
            if (px >= 0 && px < g_W && py >= TOOLBAR_H && py < g_H)
                g_px[py * g_W + px] = col;
        }
        x++;
        if (p < 0) p += 2 * ry2 * x + ry2;
        else { y--; p += 2 * ry2 * x - 2 * rx2 * y + ry2; }
    }
    p = ry2 * (x + 0.5f) * (x + 0.5f) + rx2 * (y - 1) * (y - 1) - rx2 * ry2;
    /* Region 2 */
    while (y >= 0) {
        int pts[][2] = {{ x, y}, {-x, y}, { x,-y}, {-x,-y}};
        for (int i = 0; i < 4; i++) {
            int px = cx + pts[i][0], py = cy + pts[i][1];
            if (px >= 0 && px < g_W && py >= TOOLBAR_H && py < g_H)
                g_px[py * g_W + px] = col;
        }
        y--;
        if (p > 0) p -= 2 * rx2 * y + rx2;
        else { x++; p += 2 * ry2 * x - 2 * rx2 * y + rx2; }
    }
}

/* Draw a filled ellipse (scanline fill) */
static void draw_circle_filled(int cx, int cy, int rx, int ry, uint32_t col) {
    if (ry < 1) ry = 1;
    if (rx < 1) rx = 1;
    int rx2 = rx * rx, ry2 = ry * ry;
    for (int y = -ry; y <= ry; y++) {
        int line_y = cy + y;
        if (line_y < TOOLBAR_H || line_y >= g_H) continue;
        int half = (int)(rx * (float)(1.0 - (float)(y * y) / (float)(ry * ry)));
        if (half < 0) half = 0;
        int x0 = cx - half, x1 = cx + half;
        for (int x = x0; x <= x1; x++) {
            if (x >= 0 && x < g_W)
                g_px[line_y * g_W + x] = col;
        }
    }
}

/* ── Toolbar drawing ──────────────────────────────────────────────────────── */

#define SW_SZ  16
#define SW_GAP 3
#define SW_Y   4

static void draw_toolbar(void) {
    /* Background */
    fill(0, 0, g_W, TOOLBAR_H, C_BG);

    /* ── Row 0: colours ── */
    int sw_x = 6;
    for (int i = 0; i < PAL_COUNT; i++) {
        uint32_t col = g_palette[i];
        fill(sw_x, SW_Y, SW_SZ, SW_SZ, col);
        if (col == g_color)
            px_rect(g_px, g_W, sw_x - 1, SW_Y - 1, SW_SZ + 2, SW_SZ + 2, C_SEL);
        else
            px_rect(g_px, g_W, sw_x - 1, SW_Y - 1, SW_SZ + 2, SW_SZ + 2, C_BORDER);
        sw_x += SW_SZ + SW_GAP;
    }

    /* Separator */
    int sep_x = sw_x + 3;
    px_vline(g_px, g_W, sep_x, 2, TOOLBAR_H - 4, C_BORDER);
    sep_x += 6;

    /* Brush size */
    print(sep_x, 5, "Sz", C_TOOLTXT);
    sep_x += 16;
    int dot_r = g_brush;
    for (int dy = -dot_r; dy <= dot_r; dy++)
        for (int dx = -dot_r; dx <= dot_r; dx++)
            if (dx * dx + dy * dy <= dot_r * dot_r) {
                int px = sep_x + dot_r + dx, py = 5 + dot_r + dy;
                if (px >= 0 && px < g_W && py >= 0 && py < TOOLBAR_H)
                    g_px[py * g_W + px] = g_color;
            }
    sep_x += dot_r * 2 + 4;
    char sz_str[3];
    sz_str[0] = (char)('0' + g_brush);
    sz_str[1] = '\0';
    print(sep_x, 5, sz_str, C_TOOLTXT);
    sep_x += 14;

    /* Separator */
    px_vline(g_px, g_W, sep_x, 2, TOOLBAR_H - 4, C_BORDER);
    sep_x += 6;

    /* ── Row 0: tool buttons ── */
    for (int i = 0; i < TOOL_COUNT; i++) {
        int tw = (i < 4) ? 36 : 40;
        int th = 16;
        int tx = sep_x, ty = 4;
        fill(tx, ty, tw, th, (g_tool == i) ? 0xFF3377CC : C_TOOLBTN);
        px_rect(g_px, g_W, tx, ty, tw, th, C_BORDER);
        /* Draw tool key + short name */
        char label[4];
        label[0] = g_tool_keys[i];
        label[1] = ':';
        label[2] = g_tool_names[i][0];
        label[3] = '\0';
        int lx = tx + 3;
        /* For 2-char tools like "F Rect" show the key only on smaller buttons */
        if (i >= 4) { label[1] = '\0'; lx = tx + (tw - 6) / 2; }
        print(lx, ty + 3, label, (g_tool == i) ? 0xFFFFFFFF : C_TOOLTXT);
        sep_x += tw + 3;
    }

    /* Separator */
    px_vline(g_px, g_W, sep_x, 2, TOOLBAR_H - 4, C_BORDER);
    sep_x += 6;

    /* Clear button */
    fill(sep_x, 4, 40, 16, C_TOOLBTN);
    px_rect(g_px, g_W, sep_x, 4, 40, 16, C_BORDER);
    print(sep_x + 4, 7, "Clr", C_TOOLTXT);
    sep_x += 46;

    /* ── Row 1: status / hints ── */
    int r1_y = TOOLBAR_H - 14;
    print(6, r1_y, "Tool:", C_TOOLTXT);
    print(34, r1_y, g_tool_names[g_tool], C_TOOL_SEL);
    print(70, r1_y, "| Q=quit  C=clear  Keys: 1-8=color  []=brush  B/L/R/F/O/E=tool", C_TOOLTXT);

    /* Bottom border */
    px_hline(g_px, g_W, 0, TOOLBAR_H - 1, g_W, C_BORDER);
}

/* ── Canvas initialisation ────────────────────────────────────────────────── */
static void clear_canvas(void) {
    fill(0, TOOLBAR_H, g_W, g_H - TOOLBAR_H, C_CANVAS);
}

/* ── Repaint everything ───────────────────────────────────────────────────── */
static void repaint(void) {
    draw_toolbar();
    wm_present(g_win);
}

/* ── Shape drawing dispatch ────────────────────────────────────────────────── */
static void draw_shape(int x0, int y0, int x1, int y1, int tool, uint32_t c) {
    switch (tool) {
    case TOOL_LINE:
        draw_thick_line(x0, y0, x1, y1, g_brush, c);
        break;
    case TOOL_RECT:
        draw_rect_outline(x0, y0, x1, y1, c);
        break;
    case TOOL_FRECT:
        draw_rect_filled(x0, y0, x1, y1, c);
        break;
    case TOOL_CIRCLE: {
        int rx = (x1 - x0) / 2; if (rx < 0) rx = -rx; if (rx < 1) rx = 1;
        int ry = (y1 - y0) / 2; if (ry < 0) ry = -ry; if (ry < 1) ry = 1;
        int cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
        draw_circle_outline(cx, cy, rx, ry, c);
        break;
    }
    case TOOL_FCIRCLE: {
        int rx = (x1 - x0) / 2; if (rx < 0) rx = -rx; if (rx < 1) rx = 1;
        int ry = (y1 - y0) / 2; if (ry < 0) ry = -ry; if (ry < 1) ry = 1;
        int cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
        draw_circle_filled(cx, cy, rx, ry, c);
        break;
    }
    default: break;
    }
}

/* ── Entry point ──────────────────────────────────────────────────────────── */
int main(void) {
    /* ── Initial state ── */
    g_color  = 0xFF000000;
    g_brush  = 3;
    g_tool   = TOOL_BRUSH;
    g_dragging = 0;

    /* ── Create window ── */
    g_win = wm_create(WIN_X, WIN_Y, WIN_W, WIN_H, "Paint");
    if (g_win < 0) { puts("[paint] wm_create failed\n"); exit(1); }

    wm_buf_t buf;
    if (wm_get_buf(g_win, &buf) < 0) { puts("[paint] wm_get_buf failed\n"); exit(1); }
    g_px = buf.pixels;
    g_W  = buf.w;
    g_H  = buf.h;

    /* ── Initial draw ── */
    clear_canvas();
    repaint();

    /* ── Event loop ── */
    wm_event_t ev;
    while (1) {
        if (wm_poll(&ev)) {
            if (ev.type == WM_EVENT_KEY) {
                uint32_t k = ev.key;

                /* Q — quit */
                if (k == 'q' || k == 'Q') break;

                /* C — clear */
                if (k == 'c' || k == 'C') {
                    clear_canvas();
                    repaint();
                }

                /* 1-8 — pick colour */
                if (k >= '1' && k <= '8') {
                    int idx = (int)(k - '1');
                    if (idx < PAL_COUNT) {
                        g_color = g_palette[idx];
                        repaint();
                    }
                }

                /* [ — decrease brush size (min 1) */
                if (k == '[' && g_brush > 1) {
                    g_brush--;
                    repaint();
                }

                /* ] — increase brush size (max 8) */
                if (k == ']' && g_brush < 8) {
                    g_brush++;
                    repaint();
                }

                /* Tool selection */
                if (k >= 'a' && k <= 'z') k = (uint32_t)(k - 32); /* upper-case */
                for (int i = 0; i < TOOL_COUNT; i++) {
                    if (k == (uint32_t)g_tool_keys[i]) {
                        g_tool = i;
                        g_dragging = 0;  /* cancel any drag in progress */
                        repaint();
                        break;
                    }
                }

            } else if (ev.type == WM_EVENT_MOUSE) {
                int mx = (int)ev.mx;
                int my = (int)ev.my;
                int btn = (int)ev.btn;

                if (btn & 1) {  /* left button down */
                    if (my >= TOOLBAR_H && my < g_H && mx >= 0 && mx < g_W) {
                        if (!g_dragging) {
                            /* Start drag */
                            g_dragging = 1;
                            g_prev_mx  = mx;
                            g_prev_my  = my;
                            g_start_mx = mx;
                            g_start_my = my;

                            if (g_tool == TOOL_BRUSH) {
                                /* Draw the first dot immediately */
                                draw_dot(mx, my, g_brush, g_color);
                                wm_present(g_win);
                            }
                        } else {
                            if (g_tool == TOOL_BRUSH) {
                                /* Freehand drawing */
                                draw_thick_line(g_prev_mx, g_prev_my, mx, my, g_brush, g_color);
                                g_prev_mx = mx;
                                g_prev_my = my;
                                wm_present(g_win);
                            }
                            /* For shape tools: update end position each frame
                             * by redrawing the shape over the canvas.
                             * Save/restore approach: each frame we clear the canvas
                             * area to white and redraw everything? No, that would
                             * erase existing drawings.
                             * Instead, shape tools draw on mouse release only. */
                        }
                    }
                } else {
                    /* Mouse button released */
                    if (g_dragging) {
                        if (g_tool != TOOL_BRUSH && mx >= 0 && mx < g_W && my >= TOOLBAR_H && my < g_H) {
                            draw_shape(g_start_mx, g_start_my, mx, my, g_tool, g_color);
                            wm_present(g_win);
                        }
                        g_dragging = 0;
                    }
                }
            }
        }
        yield();
    }

    wm_destroy(g_win);
    exit(0);
    return 0;
}