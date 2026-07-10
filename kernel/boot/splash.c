/* splash.c — phOS boot splash: logo + animated progress bar */

#include <boot/splash.h>
#include <fb/fb.h>
#include <drivers/pit.h>

/* ── Palette ─────────────────────────────────────────────────────────────── */
#define C_BG      0xFF080D16u   /* near-black navy background              */
#define C_LOGO1   0xFFBBCCDDu   /* "PH" — soft blue-white                  */
#define C_LOGO2   0xFF00D4FFu   /* "OS" — bright cyan                      */
#define C_TRACK   0xFF141E2Cu   /* progress bar track                      */
#define C_FILL    0xFF00D4FFu   /* progress bar fill                       */
#define C_GLOW    0xFF90F0FFu   /* leading-edge highlight                  */
#define C_TEXT    0xFF556677u   /* step label (muted)                      */
#define C_DONE    0xFF00D4FFu   /* label color when 100%                   */
#define C_VER     0xFF3A4A5Au   /* version string                          */

/* ── 5×7 pixel font ──────────────────────────────────────────────────────── */
/* Row = 7 bytes, each byte = one scan-line.  Bit 4 = leftmost pixel.       */
static const uint8_t s_font[38][7] = {
    /* A-Z (index = char - 'A') */
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x00}, /* A */
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, /* B */
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, /* C */
    {0x1E,0x09,0x09,0x09,0x09,0x09,0x1E}, /* D */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, /* E */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x00}, /* F */
    {0x0E,0x11,0x10,0x13,0x11,0x11,0x0F}, /* G */
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x00}, /* H */
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, /* I */
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, /* J */
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, /* K */
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, /* L */
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x00}, /* M */
    {0x11,0x19,0x19,0x15,0x13,0x13,0x11}, /* N */
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, /* O */
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x00}, /* P */
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, /* Q */
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, /* R */
    {0x0E,0x11,0x10,0x0E,0x01,0x11,0x0E}, /* S */
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x00}, /* T */
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, /* U */
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, /* V */
    {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, /* W */
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, /* X */
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x00}, /* Y */
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, /* Z */
    /* 0-9 (index = char - '0' + 26) */
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, /* 0 */
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, /* 1 */
    {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F}, /* 2 */
    {0x0E,0x11,0x01,0x06,0x01,0x11,0x0E}, /* 3 */
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, /* 4 */
    {0x1F,0x10,0x10,0x1E,0x01,0x11,0x0E}, /* 5 */
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, /* 6 */
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, /* 7 */
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, /* 8 */
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, /* 9 */
    /* 36 = space, 37 = hyphen */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* space */
    {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}, /* -     */
};

static const uint8_t *get_glyph(char c) {
    if (c >= 'A' && c <= 'Z') return s_font[c - 'A'];
    if (c >= 'a' && c <= 'z') return s_font[c - 'a'];
    if (c >= '0' && c <= '9') return s_font[26 + (c - '0')];
    if (c == '-') return s_font[37];
    return s_font[36];
}

/* Draw one glyph; advance is 6 units per character (5 wide + 1 gap). */
static void draw_glyph(int x, int y, char c, int sc, uint32_t col) {
    const uint8_t *g = get_glyph(c);
    for (int row = 0; row < 7; row++) {
        for (int col5 = 0; col5 < 5; col5++) {
            if (g[row] & (0x10u >> col5))
                fb_fill_rect(x + col5 * sc, y + row * sc,
                             sc - 1, sc - 1, col);
        }
    }
}

static void draw_str(int x, int y, const char *s, int sc, uint32_t col) {
    while (*s) {
        draw_glyph(x, y, *s++, sc, col);
        x += 6 * sc;
    }
}

/* Pixel width of a string (no trailing advance on last char). */
static int str_w(const char *s, int sc) {
    int n = 0;
    while (s[n]) n++;
    return n > 0 ? (n - 1) * 6 * sc + 5 * sc : 0;
}

/* ── Timing ──────────────────────────────────────────────────────────────── */
static void wait_ticks(uint64_t n) {
    uint64_t end = pit_ticks() + n;
    while (pit_ticks() < end) __asm__ volatile("pause");
}

/* ── Logo ─────────────────────────────────────────────────────────────────── */
#define LS  12   /* logo scale: each grid unit = 12 px */

static void draw_logo(int W, int H) {
    /* "PHOS" — 4 chars each 6 units wide → total = 4*6*LS - LS = 276 px */
    int total_w = (4 * 6 * LS) - LS;
    int x = (W - total_w) / 2;
    int y = H / 3 - (7 * LS) / 2;   /* vertically centered in top third */

    draw_glyph(x + 0*(6*LS), y, 'P', LS, C_LOGO1);
    draw_glyph(x + 1*(6*LS), y, 'H', LS, C_LOGO1);
    draw_glyph(x + 2*(6*LS), y, 'O', LS, C_LOGO2);
    draw_glyph(x + 3*(6*LS), y, 'S', LS, C_LOGO2);

    /* Thin accent line under logo */
    int logo_bot = y + 7 * LS + 8;
    int ax = (W - 200) / 2;
    fb_fill_rect(ax, logo_bot, 200, 1, C_LOGO2);
}

/* ── Progress bar ────────────────────────────────────────────────────────── */
#define BAR_W  560
#define BAR_H  8

static void draw_bar_bg(int bx, int by) {
    /* Outer border */
    fb_fill_rect(bx - 2, by - 2, BAR_W + 4, BAR_H + 4, C_VER);
    fb_fill_rect(bx,     by,     BAR_W,       BAR_H,     C_TRACK);
}

static void draw_bar_fill(int bx, int by, int pct) {
    if (pct <= 0) return;
    int fw = BAR_W * pct / 100;
    if (fw < 1) fw = 1;

    /* Body */
    fb_fill_rect(bx, by, fw, BAR_H, C_FILL);

    /* Leading edge glow (3px) */
    if (fw >= 4)
        fb_fill_rect(bx + fw - 3, by, 3, BAR_H, C_GLOW);
}

/* ── Main entry ──────────────────────────────────────────────────────────── */

void splash_show(void) {
    int W = (int)fb_width();
    int H = (int)fb_height();

    /* Fill background */
    fb_fill(C_BG);
    draw_logo(W, H);

    /* Tagline */
    const char *tag = "PERSONAL HOBBY OS";
    int tw = str_w(tag, 2);
    draw_str((W - tw) / 2, H / 3 + 7 * LS / 2 + 22, tag, 2, C_TEXT);

    /* Version */
    const char *ver = "V0-1-0 X86-64";
    int vw = str_w(ver, 1);
    draw_str(W - vw - 16, H - 7 - 8, ver, 1, C_VER);

    /* Bar */
    int bx = (W - BAR_W) / 2;
    int by = H * 5 / 7;
    draw_bar_bg(bx, by);

    /* Initial flush — show static frame first */
    fb_flush();
    wait_ticks(20);   /* ~200 ms before animation starts */

    static const struct { const char *label; int pct; } steps[] = {
        { "MEMORY MANAGEMENT",    20 },
        { "HARDWARE DRIVERS",     40 },
        { "FILE SYSTEMS",         60 },
        { "TASK SCHEDULER",       80 },
        { "LAUNCHING DESKTOP",   100 },
    };

    int label_y = by + BAR_H + 14;
    int prev_pct = 0;

    for (int i = 0; i < 5; i++) {
        int target = steps[i].pct;
        const char *lbl = steps[i].label;

        /* Animate bar from prev to target percent */
        for (int p = prev_pct + 1; p <= target; p++) {
            /* Clear bar area and redraw fill */
            fb_fill_rect(bx, by, BAR_W, BAR_H, C_TRACK);
            draw_bar_fill(bx, by, p);
            fb_flush();
            wait_ticks(1);  /* ~10 ms per percent step */
        }

        /* Update step label */
        fb_fill_rect(0, label_y, W, 7 * 2 + 2, C_BG);
        uint32_t col = (target == 100) ? C_DONE : C_TEXT;
        int lw = str_w(lbl, 2);
        draw_str((W - lw) / 2, label_y, lbl, 2, col);
        fb_flush();

        /* Hold each step */
        wait_ticks(target == 100 ? 100 : 25);
        prev_pct = target;
    }

    /* Hold at 100% with pulsing glow on the bar edge */
    uint64_t end = pit_ticks() + 60;
    while (pit_ticks() < end) {
        uint64_t t = pit_ticks();
        uint32_t glow = (t & 4) ? C_GLOW : C_FILL;
        fb_fill_rect(bx + BAR_W - 3, by, 3, BAR_H, glow);
        fb_flush();
        wait_ticks(2);
    }

    /* Clear to black before WM takes over */
    fb_fill(0xFF000000);
    fb_flush();
}
