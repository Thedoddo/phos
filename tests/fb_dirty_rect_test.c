#include <stdio.h>
#include <stdlib.h>

#include "../kernel/include/fb/fb_rect.h"

static void expect_clip(const char *name,
                        int sw, int sh,
                        int x, int y, int w, int h,
                        int want_ok,
                        int want_x, int want_y, int want_w, int want_h) {
    int ok = fb_clip_rect(sw, sh, &x, &y, &w, &h);
    if (ok != want_ok || x != want_x || y != want_y || w != want_w || h != want_h) {
        fprintf(stderr,
                "%s: got ok=%d rect=(%d,%d %dx%d), want ok=%d rect=(%d,%d %dx%d)\n",
                name, ok, x, y, w, h,
                want_ok, want_x, want_y, want_w, want_h);
        exit(1);
    }
}

static void expect_union(const char *name,
                         int x, int y, int w, int h,
                         int ax, int ay, int aw, int ah,
                         int want_ok,
                         int want_x, int want_y, int want_w, int want_h) {
    int ok = fb_union_rect(&x, &y, &w, &h, ax, ay, aw, ah);
    if (ok != want_ok || x != want_x || y != want_y || w != want_w || h != want_h) {
        fprintf(stderr,
                "%s: got ok=%d rect=(%d,%d %dx%d), want ok=%d rect=(%d,%d %dx%d)\n",
                name, ok, x, y, w, h,
                want_ok, want_x, want_y, want_w, want_h);
        exit(1);
    }
}

static void expect_intersects(const char *name,
                              int ax, int ay, int aw, int ah,
                              int bx, int by, int bw, int bh,
                              int want) {
    int got = fb_rect_intersects(ax, ay, aw, ah, bx, by, bw, bh);
    if (got != want) {
        fprintf(stderr,
                "%s: got intersects=%d, want %d for a=(%d,%d %dx%d) b=(%d,%d %dx%d)\n",
                name, got, want, ax, ay, aw, ah, bx, by, bw, bh);
        exit(1);
    }
}

int main(void) {
    expect_clip("left edge", 10, 8, -5, 2, 10, 3, 1, 0, 2, 5, 3);
    expect_clip("bottom right edge", 10, 8, 8, 5, 5, 5, 1, 8, 5, 2, 3);
    expect_clip("outside left", 10, 8, -12, 1, 2, 4, 0, -12, 1, 2, 4);
    expect_clip("empty width", 10, 8, 2, 2, 0, 4, 0, 2, 2, 0, 4);
    expect_clip("full", 10, 8, 0, 0, 10, 8, 1, 0, 0, 10, 8);

    expect_union("starts empty", 0, 0, 0, 0, 4, 5, 2, 3, 1, 4, 5, 2, 3);
    expect_union("expands existing", 4, 5, 2, 3, 1, 2, 4, 4, 1, 1, 2, 5, 6);
    expect_union("ignores empty add", 4, 5, 2, 3, 8, 9, 0, 2, 1, 4, 5, 2, 3);

    expect_intersects("overlap", 0, 0, 10, 10, 9, 9, 4, 4, 1);
    expect_intersects("touching edge", 0, 0, 10, 10, 10, 0, 5, 5, 0);
    expect_intersects("empty rect", 0, 0, 0, 10, 0, 0, 5, 5, 0);
    expect_intersects("separate", 0, 0, 3, 3, 5, 5, 2, 2, 0);
    puts("fb_dirty_rect_test: ok");
    return 0;
}
