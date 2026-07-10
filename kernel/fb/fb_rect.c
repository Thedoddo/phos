#include <fb/fb_rect.h>
#include <stdint.h>

int fb_clip_rect(int screen_w, int screen_h, int *x, int *y, int *w, int *h)
{
    if (!x || !y || !w || !h) return 0;
    if (screen_w <= 0 || screen_h <= 0) return 0;
    if (*w <= 0 || *h <= 0) return 0;

    int64_t x0 = *x;
    int64_t y0 = *y;
    int64_t x1 = x0 + *w;
    int64_t y1 = y0 + *h;

    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > screen_w)  x1 = screen_w;
    if (y1 > screen_h) y1 = screen_h;

    if (x0 >= x1 || y0 >= y1) return 0;

    *x = (int)x0;
    *y = (int)y0;
    *w = (int)(x1 - x0);
    *h = (int)(y1 - y0);
    return 1;
}

int fb_union_rect(int *x, int *y, int *w, int *h,
                  int ax, int ay, int aw, int ah)
{
    if (!x || !y || !w || !h) return 0;
    if (aw <= 0 || ah <= 0) return (*w > 0 && *h > 0) ? 1 : 0;

    if (*w <= 0 || *h <= 0) {
        *x = ax;
        *y = ay;
        *w = aw;
        *h = ah;
        return 1;
    }

    int64_t x0 = *x;
    int64_t y0 = *y;
    int64_t x1 = x0 + *w;
    int64_t y1 = y0 + *h;
    int64_t ax1 = (int64_t)ax + aw;
    int64_t ay1 = (int64_t)ay + ah;

    if (ax < x0) x0 = ax;
    if (ay < y0) y0 = ay;
    if (ax1 > x1) x1 = ax1;
    if (ay1 > y1) y1 = ay1;

    *x = (int)x0;
    *y = (int)y0;
    *w = (int)(x1 - x0);
    *h = (int)(y1 - y0);
    return 1;
}

int fb_rect_intersects(int ax, int ay, int aw, int ah,
                       int bx, int by, int bw, int bh)
{
    if (aw <= 0 || ah <= 0 || bw <= 0 || bh <= 0) return 0;

    int64_t ax1 = (int64_t)ax + aw;
    int64_t ay1 = (int64_t)ay + ah;
    int64_t bx1 = (int64_t)bx + bw;
    int64_t by1 = (int64_t)by + bh;

    return ax < bx1 && ax1 > bx && ay < by1 && ay1 > by;
}
