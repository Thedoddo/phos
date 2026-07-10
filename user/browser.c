/* browser.c — phOS primitive web browser (ring-3 userspace app)
 *
 * Reads user/http_response.txt (saved by the RTL8139 driver after fetching
 * http://example.com/), strips HTML tags, and renders the page content into
 * a proper WM floating window with a browser chrome.
 *
 * Launch from the phOS shell:  exec browser.elf
 *
 * Controls:
 *   UP / DOWN arrows  — scroll content
 *   Q                 — close
 */
#include "libphos.h"

/* ── Window geometry ──────────────────────────────────────────────────────── */
#define WIN_X     60
#define WIN_Y     30
#define WIN_W    900
#define WIN_H    560

/* ── Layout constants ─────────────────────────────────────────────────────── */
#define CHROME_H   34   /* address bar height in content buffer  */
#define MARGIN     18   /* left/right text margin                */
#define LINE_H     13   /* normal line height (px)               */
#define H1_LINE_H  22   /* h1/h2 line height (px)               */
#define SCROLL_STEP 26  /* pixels scrolled per key press         */

/* ── Colours ──────────────────────────────────────────────────────────────── */
#define C_BG       0xFFFFFFFF   /* page background — white        */
#define C_TEXT     0xFF1A1A1A   /* body text                      */
#define C_HEAD     0xFF1565C0   /* h1/h2 heading blue             */
#define C_LINK     0xFF1565C0   /* hyperlink blue                 */
#define C_HR       0xFFDDDDDD   /* horizontal rule                */
#define C_CHROME   0xFF1C1B1F   /* address bar background         */
#define C_URLBOX   0xFF2D2C31   /* URL input box                  */
#define C_URLTEXT  0xFFE6E0E9   /* URL text                       */
#define C_DIM      0xFF49454F   /* dimmed button icon             */
#define C_NOMSG    0xFFAAAAAA   /* "no page loaded" message       */

/* ── Raw file buffer ──────────────────────────────────────────────────────── */
#define RAW_MAX  65536
static char g_raw[RAW_MAX];
static int  g_raw_len;

/* ── Render state ─────────────────────────────────────────────────────────── */
static uint32_t *g_px;      /* pixel buffer (content area)   */
static int       g_W, g_H;  /* content dimensions            */

/* Current text cursor within the *virtual* page (may exceed g_H) */
static int g_rx, g_ry;

/* Scroll offset: how many pixels of page are hidden above viewport */
static int g_scroll;

/* Current text style */
static int      g_scale;
static uint32_t g_color;
static int      g_at_bol;   /* at beginning of line          */
static int      g_last_ws;  /* last emitted char was a space */

/* ── Links state ──────────────────────────────────────────────────────────── */
#define MAX_LINKS 512
typedef struct {
    int x, y, w, h;
    char url[192];
} link_zone_t;
static link_zone_t g_links[MAX_LINKS];
static int  g_link_count = 0;
static char g_curr_href[192];
static int  g_in_link = 0;

/* ── Render style state ──────────────────────────────────────────────────── */
static int      g_bold         = 0;          /* bold text active              */
static int      g_in_pre       = 0;          /* inside <pre> block            */
static uint32_t g_page_bg      = 0xFFFFFFFF; /* page background colour        */
static uint32_t g_default_text = 0xFF222222; /* body default text colour      */

static int str_len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static int str_eq(const char *a, const char *b) {
    int i = 0; while(a[i] && a[i]==b[i]) i++;
    return a[i] == b[i];
}

/* ── URL bar state ────────────────────────────────────────────────────────── */
static char  g_url[192]  = "http://lite.duckduckgo.com/lite/";
static int   g_editing   = 0;    /* 1 = URL bar focused for input     */
static char  g_input[192];       /* text being typed                  */
static int   g_input_len = 0;

/* Loading state */
static int g_loading = 0;

/* Parsed body pointer into g_raw (past HTTP headers) */
static const char *g_body     = (const char *)0;
static int         g_body_len = 0;

/* Window handle */
static long  g_win;

static void repaint(const char *body, int body_len);

/* ── Search helpers ──────────────────────────────────────────────────────── */

#define SEARCH_BASE "http://lite.duckduckgo.com/lite/?q="

/* Percent-encode src into dst (spaces → '+', rest → %XX). Returns length. */
static int url_encode(const char *src, char *dst, int dst_max) {
    static const char hex[] = "0123456789ABCDEF";
    int d = 0;
    for (int i = 0; src[i] && d < dst_max - 3; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == ' ') {
            dst[d++] = '+';
        } else if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                   (c >= '0' && c <= '9') ||
                   c == '-' || c == '_' || c == '.' || c == '~') {
            dst[d++] = (char)c;
        } else {
            dst[d++] = '%';
            dst[d++] = hex[(c >> 4) & 0xF];
            dst[d++] = hex[c & 0xF];
        }
    }
    dst[d] = '\0';
    return d;
}

/* Returns 1 if the input looks like a search query rather than a URL.
 * Heuristic: has a space, or has no dot and no ':'. */
static int is_search_query(const char *s) {
    int has_dot = 0, has_colon = 0;
    for (int i = 0; s[i]; i++) {
        if (s[i] == ' ') return 1;
        if (s[i] == '.') has_dot = 1;
        if (s[i] == ':') has_colon = 1;
    }
    return (!has_dot && !has_colon);
}

/* ── Pixel helpers ────────────────────────────────────────────────────────── */

static void fill(int x, int y, int w, int h, uint32_t c) {
    px_fill_rect(g_px, g_W, x, y, w, h, c);
}

/* Put one character at (x, y) in the pixel buffer, respecting scroll. */
static void put_char_at(int x, int y, char c, int scale, uint32_t col) {
    int vy = y - g_scroll;   /* viewport y */
    if (vy + 7 * scale < CHROME_H) return;   /* above viewport */
    if (vy >= g_H)            return;         /* below viewport */
    px_char(g_px, g_W, g_H, x, vy, c, scale, col);
}

static void hline_at(int x, int y, int len, uint32_t col) {
    int vy = y - g_scroll;
    if (vy < CHROME_H || vy >= g_H) return;
    px_hline(g_px, g_W, x, vy, len, col);
}

/* ── Text emit ────────────────────────────────────────────────────────────── */

static void emit_newline(void) {
    g_rx = MARGIN;
    g_ry += (g_scale == 2 ? H1_LINE_H : LINE_H);
    g_at_bol  = 1;
    g_last_ws = 1;
}

static void emit_char(char c) {
    int cw = 6 * g_scale;
    if (g_rx + cw > g_W - MARGIN) {
        /* wrap */
        g_rx = MARGIN;
        g_ry += (g_scale == 2 ? H1_LINE_H : LINE_H);
    }
    put_char_at(g_rx, g_ry, c, g_scale, g_color);
    if (g_bold) put_char_at(g_rx + 1, g_ry, c, g_scale, g_color); /* bold */

    /* Track clickable link zone */
    if (g_in_link && g_link_count < MAX_LINKS && c != ' ') {
        int ch = (g_scale == 2 ? H1_LINE_H : LINE_H);
        link_zone_t *lz = (g_link_count > 0) ? &g_links[g_link_count - 1] : (link_zone_t*)0;
        if (lz && lz->y == g_ry && lz->x + lz->w == g_rx && str_eq(lz->url, g_curr_href)) {
            lz->w += cw;
        } else {
            lz = &g_links[g_link_count++];
            lz->x = g_rx; lz->y = g_ry;
            lz->w = cw;   lz->h = ch;
            int ulen = 0;
            while (g_curr_href[ulen] && ulen < 191) {
                lz->url[ulen] = g_curr_href[ulen];
                ulen++;
            }
            lz->url[ulen] = '\0';
        }
    }

    g_rx  += cw;
    g_at_bol  = 0;
    g_last_ws = 0;
}

/* ── HTML helpers ─────────────────────────────────────────────────────────── */

/* True if tag (may start with '/') matches name. */
static int tag_eq(const char *tag, const char *name) {
    const char *t = (tag[0] == '/') ? tag + 1 : tag;
    for (; *name; t++, name++) {
        char c = *t;
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != *name) return 0;
    }
    return !*t || *t == ' ' || *t == '/' || *t == '\t';
}

/* Extract attribute value from tag (e.g. href=). out MUST be max chars. */
static void extract_attr(const char *tag, const char *attr, char *out, int max) {
    out[0] = '\0';
    int alen = 0; while (attr[alen]) alen++;
    for (int i = 0; tag[i]; i++) {
        int match = 1;
        for (int j = 0; j < alen; j++) {
            char tc = tag[i+j];
            if (tc >= 'A' && tc <= 'Z') tc = (char)(tc + 32);
            if (!tag[i+j] || tc != attr[j]) { match = 0; break; }
        }
        if (match) {
            int p = i + alen;
            char quote = 0;
            if (tag[p] == '"' || tag[p] == '\'') { quote = tag[p++]; }
            int o = 0;
            while (tag[p] && o < max - 1) {
                if (quote && tag[p] == quote) break;
                if (!quote && (tag[p] == ' ' || tag[p] == '>')) break;
                out[o++] = tag[p++];
            }
            out[o] = '\0';
            return;
        }
    }
}

/* Resolve possibly relative href against base URL to out buffer */
static void resolve_url(const char *base, const char *href, char *out, int max) {
    if ((href[0]=='h'||href[0]=='H') && (href[1]=='t'||href[1]=='T') &&
        (href[2]=='t'||href[2]=='T') && (href[3]=='p'||href[3]=='P')) {
        int i = 0; while (href[i] && i < max-1) { out[i]=href[i]; i++; } out[i]='\0'; return;
    }
    if (href[0] == '/') {
        if (href[1] == '/') { /* scheme-relative //duckduckgo.com/... */
            out[0]='h'; out[1]='t'; out[2]='t'; out[3]='p'; out[4]=':';
            int o = 5, i = 0; while (href[i] && o < max-1) out[o++] = href[i++]; out[o] = '\0'; return;
        }
        int sl = 0, i = 0;
        for (; base[i] && sl < 3; i++) if (base[i] == '/') sl++;
        int pre = (sl == 3) ? i - 1 : str_len(base);
        int o = 0;
        for (; o < pre && o < max-1; o++) out[o] = base[o];
        for (int k = 0; href[k] && o < max-1; k++) out[o++] = href[k];
        out[o] = '\0'; return;
    }
    if (href[0] == '?') {
        int q = 0; while (base[q] && base[q] != '?') q++;
        int o = 0;
        for (; o < q && o < max-1; o++) out[o] = base[o];
        for (int k = 0; href[k] && o < max-1; k++) out[o++] = href[k];
        out[o] = '\0'; return;
    }
    int last_slash = 0;
    for (int i = 0; base[i]; i++) if (base[i] == '/') last_slash = i;
    if (last_slash < 6) last_slash = str_len(base);
    int o = 0;
    for (; o <= last_slash && o < max-1; o++) out[o] = base[o];
    for (int k = 0; href[k] && o < max-1; k++) out[o++] = href[k];
    out[o] = '\0';
}

/* Skip content until </close>; pos is just past the opening '>'.
 * Returns position past the closing '>'. */
static int skip_block(const char *buf, int pos, int len, const char *close) {
    while (pos + 2 < len) {
        if (buf[pos] == '<' && buf[pos+1] == '/') {
            int j = pos+2, ci = 0, ok = 1;
            for (; close[ci] && j < len; ci++, j++) {
                char c = buf[j];
                if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
                if (c != close[ci]) { ok = 0; break; }
            }
            if (ok && !close[ci]) {
                while (j < len && buf[j] != '>') j++;
                return j + 1;
            }
        }
        pos++;
    }
    return len;
}

/* Decode one HTML entity string (between & and ;). */
static char decode_entity(const char *s, int len) {
    if (len == 3 && s[0]=='a'&&s[1]=='m'&&s[2]=='p')            return '&';
    if (len == 2 && s[0]=='l'&&s[1]=='t')                        return '<';
    if (len == 2 && s[0]=='g'&&s[1]=='t')                        return '>';
    if (len == 4 && s[0]=='n'&&s[1]=='b'&&s[2]=='s'&&s[3]=='p') return ' ';
    if (len == 4 && s[0]=='q'&&s[1]=='u'&&s[2]=='o'&&s[3]=='t') return '"';
    if (len >= 2 && s[0]=='#' && s[1]>='0' && s[1]<='9') {
        int v = 0;
        for (int k = 1; k < len; k++) v = v * 10 + (s[k] - '0');
        return (v >= 0x20 && v <= 0x7E) ? (char)v : '?';
    }
    return 0;  /* unknown */
}

/* ── Colour helpers ──────────────────────────────────────────────────────── */

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + c - 'a';
    if (c >= 'A' && c <= 'F') return 10 + c - 'A';
    return 0;
}

/* Parse CSS/HTML colour string → 0xAARRGGBB.  Returns 0 on failure. */
static uint32_t parse_color(const char *s) {
    while (*s == ' ') s++;
    if (!*s) return 0;
    if (s[0] == '#') {
        s++;
        int n = 0;
        while (s[n] && s[n]!=' ' && s[n]!=';' && s[n]!='"' && s[n]!='\'')
            n++;
        unsigned r=0, g=0, b=0;
        if (n >= 6) {
            r = (hex_val(s[0])<<4)|hex_val(s[1]);
            g = (hex_val(s[2])<<4)|hex_val(s[3]);
            b = (hex_val(s[4])<<4)|hex_val(s[5]);
        } else if (n >= 3) {
            r = hex_val(s[0]) * 17;
            g = hex_val(s[1]) * 17;
            b = hex_val(s[2]) * 17;
        }
        return 0xFF000000 | (r<<16) | (g<<8) | b;
    }
    if (s[0]=='r'&&s[1]=='g'&&s[2]=='b') {
        const char *p = s+3; while (*p&&*p!='(') p++;
        if (*p=='(') p++;
        unsigned r=0,g=0,b=0;
        while (*p>='0'&&*p<='9') r=r*10+(*p++-'0');
        while (*p&&*p!=',') p++; if (*p==',') p++; while (*p==' ') p++;
        while (*p>='0'&&*p<='9') g=g*10+(*p++-'0');
        while (*p&&*p!=',') p++; if (*p==',') p++; while (*p==' ') p++;
        while (*p>='0'&&*p<='9') b=b*10+(*p++-'0');
        return 0xFF000000|(r<<16)|(g<<8)|b;
    }
    /* Named colours (common subset) */
    char lc[16]; int li=0;
    while (s[li]&&s[li]!=' '&&s[li]!=';'&&li<15) {
        char c=s[li]; if(c>='A'&&c<='Z') c=(char)(c+32); lc[li]=(char)c; li++;
    }
    lc[li]='\0';
    if (lc[0]=='w'&&lc[1]=='h') return 0xFFFFFFFF;            /* white   */
    if (lc[0]=='b'&&lc[1]=='l'&&lc[2]=='a') return 0xFF000000;/* black   */
    if (lc[0]=='r'&&lc[1]=='e') return 0xFFFF0000;            /* red     */
    if (lc[0]=='g'&&lc[1]=='r'&&lc[2]=='e'&&lc[3]=='e') return 0xFF008000; /* green */
    if (lc[0]=='b'&&lc[1]=='l'&&lc[2]=='u') return 0xFF0000FF;/* blue    */
    if (lc[0]=='y') return 0xFFFFFF00;                        /* yellow  */
    if (lc[0]=='o'&&lc[1]=='r') return 0xFFFFA500;            /* orange  */
    if (lc[0]=='g'&&lc[1]=='r'&&lc[2]=='a') return 0xFF808080;/* gray    */
    if (lc[0]=='g'&&lc[1]=='r'&&lc[2]=='e'&&lc[3]=='y') return 0xFF808080; /* grey */
    if (lc[0]=='s'&&lc[1]=='i') return 0xFFC0C0C0;            /* silver  */
    if (lc[0]=='n'&&lc[1]=='a') return 0xFF000080;            /* navy    */
    if (lc[0]=='t'&&lc[1]=='e') return 0xFF008080;            /* teal    */
    if (lc[0]=='m'&&lc[1]=='a'&&lc[2]=='r') return 0xFF800000;/* maroon  */
    if (lc[0]=='p'&&lc[1]=='u') return 0xFF800080;            /* purple  */
    if (lc[0]=='l'&&lc[1]=='i'&&lc[2]=='m') return 0xFF00FF00;/* lime    */
    if (lc[0]=='a'&&lc[1]=='q') return 0xFF00FFFF;            /* aqua    */
    if (lc[0]=='c'&&lc[1]=='y') return 0xFF00FFFF;            /* cyan    */
    if (lc[0]=='f'&&lc[1]=='u') return 0xFFFF00FF;            /* fuchsia */
    if (lc[0]=='p'&&lc[1]=='i') return 0xFFFFC0CB;            /* pink    */
    if (lc[0]=='b'&&lc[1]=='r') return 0xFFA52A2A;            /* brown   */
    if (lc[0]=='g'&&lc[1]=='o') return 0xFFFFD700;            /* gold    */
    if (lc[0]=='c'&&lc[1]=='o') return 0xFFFF7F50;            /* coral   */
    return 0;
}

/* Extract one CSS property value from inline style="..." string. */
static void css_prop(const char *style, const char *prop, char *out, int max) {
    out[0] = '\0';
    int plen = 0; while (prop[plen]) plen++;
    for (int i = 0; style[i]; i++) {
        int ok = 1;
        for (int j = 0; j < plen && ok; j++) {
            char c = style[i+j];
            if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
            if (!style[i+j] || c != prop[j]) ok = 0;
        }
        if (!ok) continue;
        int p = i + plen;
        while (style[p]==' ') p++;
        if (style[p]!=':') continue;
        p++; while (style[p]==' ') p++;
        int o = 0;
        while (style[p] && style[p]!=';' && o < max-1) out[o++] = style[p++];
        while (o>0 && out[o-1]==' ') o--;
        out[o] = '\0'; return;
    }
}

/* ── Main HTML render pass ────────────────────────────────────────────────── */

static void render_html(const char *html, int len) {
    int i = 0, in_tag = 0;
    char tag[512]; int tlen = 0;

    /* Reset text cursor to just below the chrome */
    g_rx      = MARGIN;
    g_ry      = CHROME_H + 10;
    g_scale   = 1;
    g_color   = C_TEXT;
    g_at_bol  = 1;
    g_last_ws = 1;
    g_link_count = 0;
    g_in_link = 0;
    g_bold    = 0;
    g_in_pre  = 0;

    while (i < len) {
        char c = html[i];

        if (in_tag) {
            if (c == '>') {
                tag[tlen < 511 ? tlen : 511] = '\0';
                int closing = (tag[0] == '/');

                /* Skip entire block contents */
                if (!closing) {
                    if (tag_eq(tag,"script")){ i=skip_block(html,i+1,len,"script"); in_tag=0; continue; }
                    if (tag_eq(tag,"style")) { i=skip_block(html,i+1,len,"style");  in_tag=0; continue; }
                    if (tag_eq(tag,"head"))  { i=skip_block(html,i+1,len,"head");   in_tag=0; continue; }
                }

                /* Headings */
                if (!closing && (tag_eq(tag,"h1") || tag_eq(tag,"h2"))) {
                    if (!g_at_bol) emit_newline();
                    emit_newline();
                    g_scale = 2; g_bold = 1; g_color = C_HEAD;
                }
                if (closing && (tag_eq(tag,"h1") || tag_eq(tag,"h2"))) {
                    g_scale = 1; g_bold = 0;
                    g_color = g_in_link ? C_LINK : g_default_text;
                    emit_newline();
                    emit_newline();
                }

                /* h3–h5: smaller headings */
                if (!closing && (tag_eq(tag,"h3")||tag_eq(tag,"h4")||tag_eq(tag,"h5"))) {
                    if (!g_at_bol) emit_newline();
                    g_bold = 1; g_color = C_HEAD;
                }
                if (closing && (tag_eq(tag,"h3")||tag_eq(tag,"h4")||tag_eq(tag,"h5"))) {
                    g_bold = 0; g_color = g_in_link ? C_LINK : g_default_text;
                    emit_newline();
                }

                /* Links */
                if (!closing && tag_eq(tag,"a")) {
                    g_color = C_LINK;
                    char raw_href[192];
                    extract_attr(tag, "href=", raw_href, 192);
                    if (raw_href[0]) {
                        resolve_url(g_url, raw_href, g_curr_href, 192);
                        g_in_link = 1;
                    }
                }
                if (closing && tag_eq(tag,"a")) {
                    g_color = g_default_text;
                    g_in_link = 0;
                }

                /* Horizontal rule */
                if (tag_eq(tag,"hr")) {
                    if (!g_at_bol) emit_newline();
                    emit_newline();
                    hline_at(MARGIN, g_ry, g_W - 2 * MARGIN, C_HR);
                    emit_newline();
                    emit_newline();
                }

                /* Bold / strong */
                if (!closing && (tag_eq(tag,"b")||tag_eq(tag,"strong"))) g_bold = 1;
                if ( closing && (tag_eq(tag,"b")||tag_eq(tag,"strong"))) g_bold = 0;

                /* Italic / emphasis — dim colour, no slant in our font */
                if (!closing && (tag_eq(tag,"i")||tag_eq(tag,"em")))
                    g_color = g_in_link ? C_LINK : C_DIM;
                if ( closing && (tag_eq(tag,"i")||tag_eq(tag,"em")))
                    g_color = g_in_link ? C_LINK : g_default_text;

                /* Pre-formatted text */
                if (!closing && tag_eq(tag,"pre")) { if (!g_at_bol) emit_newline(); g_in_pre = 1; }
                if ( closing && tag_eq(tag,"pre")) { g_in_pre = 0; emit_newline(); }

                /* Font tag */
                if (!closing && tag_eq(tag,"font")) {
                    char fc[32]; extract_attr(tag, "color=", fc, 32);
                    if (fc[0]) g_color = parse_color(fc);
                    char fs[8]; extract_attr(tag, "size=", fs, 8);
                    if (fs[0] >= '4') g_scale = 2;
                }
                if ( closing && tag_eq(tag,"font")) {
                    g_color = g_in_link ? C_LINK : g_default_text;
                    g_scale = 1;
                }

                /* Span — inline style colour */
                if (!closing && tag_eq(tag,"span")) {
                    char st[80]; extract_attr(tag, "style=", st, 80);
                    if (st[0]) {
                        char cv[32]; css_prop(st, "color", cv, 32);
                        if (cv[0]) g_color = parse_color(cv);
                    }
                }
                if ( closing && tag_eq(tag,"span"))
                    g_color = g_in_link ? C_LINK : g_default_text;

                /* Body attributes — page bg + default text colour */
                if (!closing && tag_eq(tag,"body")) {
                    char bg[32]; extract_attr(tag, "bgcolor=", bg, 32);
                    if (bg[0]) {
                        g_page_bg = parse_color(bg);
                        fill(0, CHROME_H, g_W, g_H - CHROME_H, g_page_bg);
                    }
                    char tc[32]; extract_attr(tag, "text=", tc, 32);
                    if (tc[0]) { g_default_text = parse_color(tc); g_color = g_default_text; }
                }

                /* Table header cell — bold */
                if (!closing && tag_eq(tag,"th")) { if (!g_at_bol) emit_newline(); g_bold = 1; }
                if ( closing && tag_eq(tag,"th")) { g_bold = 0; if (!g_at_bol) emit_newline(); }

                /* Image placeholder */
                if (!closing && tag_eq(tag,"img")) {
                    char alt[48]; extract_attr(tag, "alt=", alt, 48);
                    uint32_t sv = g_color; g_color = C_DIM;
                    emit_char('[');
                    if (alt[0]) {
                        for (int ai = 0; alt[ai] && ai < 32; ai++)
                            if ((unsigned char)alt[ai] >= 0x20 && (unsigned char)alt[ai] < 0x7F)
                                emit_char(alt[ai]);
                    } else { emit_char('i'); emit_char('m'); emit_char('g'); }
                    emit_char(']');
                    g_color = sv;
                }

                /* Generic block elements */
                if (tag_eq(tag,"p")  || tag_eq(tag,"div") || tag_eq(tag,"br") ||
                    tag_eq(tag,"td") || tag_eq(tag,"tr")  || tag_eq(tag,"dt") ||
                    tag_eq(tag,"dd") || tag_eq(tag,"blockquote")) {
                    if (!g_at_bol) emit_newline();
                }

                /* List items with bullet */
                if (!closing && tag_eq(tag,"li")) {
                    if (!g_at_bol) emit_newline();
                    g_rx = MARGIN + 12;
                    emit_char('-'); emit_char(' ');
                }

                /* Paragraph close — add a blank line */
                if (closing && tag_eq(tag,"p")) emit_newline();

                in_tag = 0; tlen = 0;

            } else if (tlen < 511) {
                tag[tlen++] = c;
            }

        } else {
            if (c == '<') {
                if (i + 3 < len && html[i+1] == '!' && html[i+2] == '-' && html[i+3] == '-') {
                    /* HTML comment — skip until --> */
                    i += 4;
                    while (i + 2 < len && !(html[i] == '-' && html[i+1] == '-' && html[i+2] == '>')) {
                        i++;
                    }
                    if (i + 2 < len) i += 2; /* point to >, loop ++ will move past it */
                    continue;
                }
                in_tag = 1; tlen = 0;
            } else if (c == '&') {
                /* HTML entity */
                char ent[12]; int ei = 0, j = i + 1;
                while (j < len && html[j] != ';' && html[j] != ' ' &&
                       html[j] != '<' && ei < 11)
                    ent[ei++] = html[j++];
                char out = (html[j] == ';') ? decode_entity(ent, ei) : 0;
                if (out) {
                    emit_char(out);
                    i = j + 1;
                } else {
                    emit_char('&');
                    i++;
                }
                continue;
            } else if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                if (g_in_pre) {
                    if      (c == '\n') emit_newline();
                    else if (c == '\r') { /* skip CR */ }
                    else if (c == '\t') {
                        emit_char(' '); emit_char(' '); emit_char(' '); emit_char(' ');
                    } else {
                        g_last_ws = 0; emit_char(' ');
                    }
                } else if (!g_last_ws && !g_at_bol) {
                    emit_char(' ');
                    g_last_ws = 1;
                }
            } else if ((unsigned char)c >= 0x20 && (unsigned char)c < 0x7F) {
                emit_char(c);
            }
        }
        i++;
    }
}

/* ── Browser chrome (address bar drawn in the content pixel buffer) ───────── */

static void draw_chrome(const char *url) {
    /* Dark bar */
    fill(0, 0, g_W, CHROME_H, C_CHROME);
    /* URL input box */
    fill(54, 5, g_W - 64, CHROME_H - 10, C_URLBOX);
    px_str(g_px, g_W, g_H, 62, 12, url, 1, C_URLTEXT);
    /* Back / forward buttons */
    fill(4,  5, 22, CHROME_H - 10, C_URLBOX);
    fill(28, 5, 22, CHROME_H - 10, C_URLBOX);
    px_char(g_px, g_W, g_H, 9,  12, '<', 1, C_URLTEXT);
    px_char(g_px, g_W, g_H, 33, 12, '>', 1, C_DIM);
}

/* Address bar drawn in edit mode — lighter box + white text + cursor */
static void draw_chrome_editing(const char *input) {
    fill(0, 0, g_W, CHROME_H, C_CHROME);
    fill(54, 5, g_W - 64, CHROME_H - 10, 0xFF3D3C42);   /* lighter active box */
    px_str(g_px, g_W, g_H, 62, 12, input, 1, 0xFFFFFFFF);
    int cx = 62 + str_len(input) * 6;
    if (cx < g_W - 14)
        px_vline(g_px, g_W, cx, 7, CHROME_H - 14, 0xFFFFFFFF);
    fill(4,  5, 22, CHROME_H - 10, C_URLBOX);
    fill(28, 5, 22, CHROME_H - 10, C_URLBOX);
    px_char(g_px, g_W, g_H, 9,  12, '<', 1, C_URLTEXT);
    px_char(g_px, g_W, g_H, 33, 12, '>', 1, C_DIM);
}

/* Locate the HTTP body (\r\n\r\n separator) inside g_raw */
static void find_body(void) {
    g_body     = g_raw;
    g_body_len = 0;
    for (int j = 0; j + 3 < g_raw_len; j++) {
        if (g_raw[j]=='\r' && g_raw[j+1]=='\n' &&
            g_raw[j+2]=='\r' && g_raw[j+3]=='\n') {
            g_body     = g_raw + j + 4;
            g_body_len = g_raw_len - (j + 4);
            return;
        }
    }
}

/* (Re-)read the response file and locate the body */

static void fetch_url(const char *url) {
    char host[64];
    char path[128];
    const char *p = url;
    if (p[0]=='h' && p[1]=='t' && p[2]=='t' && p[3]=='p' && p[4]==':' && p[5]=='/' && p[6]=='/') p += 7;
    int hl = 0;
    while (*p && *p != '/' && hl < 63) host[hl++] = *p++;
    host[hl] = '\0';
    int pl = 0;
    if (*p == '/') {
        while (*p && pl < 127) path[pl++] = *p++;
    } else {
        path[0] = '/'; pl = 1;
    }
    path[pl] = '\0';

    uint32_t ip = gethostbyname(host);
    if (!ip) {
        g_raw_len = 0; find_body(); return;
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { g_raw_len = 0; find_body(); return; }

    sockaddr_in_t addr;
    addr.sin_family = AF_INET;
    addr.sin_port = 80;
    addr.sin_addr = ip;

    if (connect(fd, &addr, sizeof(addr)) < 0) {
        g_raw_len = 0; find_body(); return;
    }

    char req[256];
    int reql = 0;
    const char *req1 = "GET ";
    while (*req1) req[reql++] = *req1++;
    for (int i=0; path[i]; i++) req[reql++] = path[i];
    const char *req2 = " HTTP/1.0\r\nHost: ";
    while (*req2) req[reql++] = *req2++;
    for (int i=0; host[i]; i++) req[reql++] = host[i];
    const char *req3 = "\r\nConnection: close\r\n\r\n";
    while (*req3) req[reql++] = *req3++;
    
    send(fd, req, reql, 0);

    g_raw_len = 0;
    int n;
    while ((n = recv(fd, g_raw + g_raw_len, RAW_MAX - 1 - g_raw_len, 0)) > 0) {
        g_raw_len += n;
    }
    g_raw[g_raw_len] = '\0';

    find_body();
}

static void submit_url(void) {
    g_scroll = 0;
    fill(0, CHROME_H, g_W, g_H - CHROME_H, C_BG);
    px_str(g_px, g_W, g_H, MARGIN, CHROME_H + 20, "Loading...", 1, C_NOMSG);
    wm_present(g_win);
    
    fetch_url(g_url);
    
    draw_chrome(g_url);
    repaint(g_body, g_body_len);
    wm_present(g_win);
}
static void repaint(const char *body, int body_len) {
    /* Reset per-page style state and fill background */
    g_page_bg      = 0xFFFFFFFF;
    g_default_text = C_TEXT;
    fill(0, CHROME_H, g_W, g_H - CHROME_H, g_page_bg);

    if (body_len <= 0) {
        px_str(g_px, g_W, g_H, MARGIN, CHROME_H + 20,
               "No page loaded. Wait for the network driver to finish,",
               1, C_NOMSG);
        px_str(g_px, g_W, g_H, MARGIN, CHROME_H + 36,
               "then run:  exec browser.elf",
               1, C_NOMSG);
        return;
    }

    render_html(body, body_len);
}

/* ── Entry point ──────────────────────────────────────────────────────────── */

int main(void) {
    /* ── Load initial HTTP response ── */
    fetch_url(g_url);

    /* ── Create WM window ── */
    g_win = wm_create(WIN_X, WIN_Y, WIN_W, WIN_H, "phOS Browser");
    if (g_win < 0) { puts("[browser] wm_create failed\n"); exit(1); }

    wm_buf_t buf;
    if (wm_get_buf(g_win, &buf) < 0) { puts("[browser] wm_get_buf failed\n"); exit(1); }
    g_px = buf.pixels;
    g_W  = buf.w;
    g_H  = buf.h;
    g_scroll = 0;

    /* ── Initial render ── */
    draw_chrome(g_url);
    repaint(g_body, g_body_len);
    wm_present(g_win);

    /* ── Event loop ── */
    wm_event_t ev;
    while (1) {


        if (wm_poll(&ev)) {
            /* ── Mouse click ── */
            if (ev.type == WM_EVENT_MOUSE && (ev.btn & 1) && !g_loading) {
                if (ev.my >= 5 && ev.my < CHROME_H - 5 &&
                    ev.mx >= 54 && ev.mx < g_W - 10) {
                    /* URL bar click */
                    if (!g_editing) {
                        g_editing   = 1;
                        g_input_len = 0;
                        g_input[0]  = '\0';
                        draw_chrome_editing(g_input);
                        wm_present(g_win);
                    }
                } else if (ev.my >= CHROME_H && !g_editing) {
                    /* Content area click - check links */
                    int vx = ev.mx;
                    int vy = ev.my + g_scroll;
                    for (int i = 0; i < g_link_count; i++) {
                        link_zone_t *lz = &g_links[i];
                        if (vx >= lz->x && vx < lz->x + lz->w &&
                            vy >= lz->y && vy < lz->y + lz->h) {
                            /* Clicked link! */
                            int u = 0;
                            while (lz->url[u] && u < 191) { g_url[u] = lz->url[u]; u++; }
                            g_url[u] = '\0';
                            draw_chrome(g_url);
                            wm_present(g_win);
                            submit_url();
                            break;
                        }
                    }
                }
            } else if (ev.type == WM_EVENT_KEY) {
            uint32_t k = ev.key;

            if (g_editing) {
                /* ── URL bar edit mode ── */
                if (k == 0x1B) {                        /* Escape — cancel */
                    g_editing = 0;
                    draw_chrome(g_url);
                    wm_present(g_win);
                } else if (k == '\r' || k == '\n') {    /* Enter — navigate */
                    g_input[g_input_len] = '\0';
                    if (g_input_len == 0) {
                        /* Empty input — cancel */
                        g_editing = 0;
                        draw_chrome(g_url);
                        wm_present(g_win);
                        goto next_event;
                    }
                    /* Search query? Rewrite to DDG lite URL */
                    if (is_search_query(g_input)) {
                        static char enc[192];
                        url_encode(g_input, enc, 160);
                        static const char base[] = SEARCH_BASE;
                        int bi = 0;
                        for (; base[bi]; bi++) g_input[bi] = base[bi];
                        for (int j = 0; enc[j] && bi < 191; j++) g_input[bi++] = enc[j];
                        g_input[bi] = '\0';
                        g_input_len = bi;
                    } else if (!(g_input[0]=='h' && g_input[1]=='t' &&
                          g_input[2]=='t' && g_input[3]=='p' &&
                          g_input[4]==':')) {
                        /* Prepend "http://" when the scheme is missing */
                        int ni = g_input_len;
                        if (ni + 7 > 191) ni = 191 - 7;
                        for (int i = ni; i >= 0; i--) g_input[i + 7] = g_input[i];
                        g_input[0]='h'; g_input[1]='t'; g_input[2]='t';
                        g_input[3]='p'; g_input[4]=':'; g_input[5]='/'; g_input[6]='/';
                        g_input_len += 7;
                        if (g_input_len > 191) g_input_len = 191;
                    }
                    g_input[g_input_len] = '\0';
                    for (int i = 0; i <= g_input_len; i++) g_url[i] = g_input[i];
                    g_editing = 0;
                    draw_chrome(g_url);
                    wm_present(g_win);
                    submit_url();
                } else if (k == '\b' || k == 127) {     /* Backspace */
                    if (g_input_len > 0) g_input[--g_input_len] = '\0';
                    draw_chrome_editing(g_input);
                    wm_present(g_win);
                } else if (k >= 0x20 && k < 0x7F && g_input_len < 191) {
                    g_input[g_input_len++] = (char)k;
                    g_input[g_input_len]   = '\0';
                    draw_chrome_editing(g_input);
                    wm_present(g_win);
                }

            } else {
                /* ── Normal browse mode ── */
                if (k == 'q' || k == 'Q') break;

                /* L / l / o — focus the URL bar */
                if ((k == 'l' || k == 'L' || k == 'o') && !g_loading) {
                    g_editing    = 1;
                    g_input_len  = 0;
                    g_input[0]   = '\0';
                    draw_chrome_editing(g_input);
                    wm_present(g_win);
                }

                /* Scroll */
                int redraw = 0;
                if (k == 0x48 || k == 'k') {
                    if (g_scroll > 0) {
                        g_scroll -= SCROLL_STEP;
                        if (g_scroll < 0) g_scroll = 0;
                        redraw = 1;
                    }
                } else if (k == 0x50 || k == 'j') {
                    g_scroll += SCROLL_STEP;
                    redraw = 1;
                }
                if (redraw) {
                    draw_chrome(g_url);
                    repaint(g_body, g_body_len);
                    wm_present(g_win);
                }
            }
            } /* end WM_EVENT_KEY */
        }
        next_event:
        yield();
    }

    wm_destroy(g_win);
    exit(0);
    return 0;
}
