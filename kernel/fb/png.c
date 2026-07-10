#include <fb/png.h>
#include <fb/fb.h>
#include <mm/heap.h>
#include <stdint.h>
#include "../png/lodepng.h"

/* Internal: blit pre-decoded RGBA pixels to the framebuffer at (x,y),
 * clipped to the rectangle [clip_x0,clip_x1) x [clip_y0,clip_y1). */
static void do_blit(const unsigned char *pixels, unsigned w, unsigned h,
                    int x, int y,
                    int clip_x0, int clip_y0, int clip_x1, int clip_y1)
{
    uint32_t fb_w  = fb_width();
    uint32_t fb_h  = fb_height();
    uint32_t pitch = fb_pitch();

    for (unsigned py = 0; py < h; py++) {
        int fy = y + (int)py;
        if (fy < clip_y0) continue;
        if (fy >= clip_y1 || (uint32_t)fy >= fb_h) break;

        uint32_t *row = (uint32_t *)((uint8_t *)fb_addr() + (uint32_t)fy * pitch);

        for (unsigned px = 0; px < w; px++) {
            int fx = x + (int)px;
            if (fx < clip_x0) continue;
            if (fx >= clip_x1 || (uint32_t)fx >= fb_w) break;

            const unsigned char *src = pixels + (py * w + px) * 4;
            uint8_t r = src[0], g = src[1], b = src[2], a = src[3];

            if (a == 0) continue;

            uint32_t col;
            if (a == 255) {
                col = 0xFF000000u | ((uint32_t)r << 16) |
                      ((uint32_t)g << 8) | b;
            } else {
                uint32_t dst_col = row[fx];
                uint8_t dr = (uint8_t)((dst_col >> 16) & 0xFF);
                uint8_t dg = (uint8_t)((dst_col >>  8) & 0xFF);
                uint8_t db = (uint8_t)( dst_col        & 0xFF);
                uint8_t nr = (uint8_t)((r * a + dr * (255u - a)) / 255u);
                uint8_t ng = (uint8_t)((g * a + dg * (255u - a)) / 255u);
                uint8_t nb = (uint8_t)((b * a + db * (255u - a)) / 255u);
                col = 0xFF000000u | ((uint32_t)nr << 16) |
                      ((uint32_t)ng << 8) | nb;
            }
            row[fx] = col;
        }
    }
}

int png_blit(int x, int y, const void *data, size_t size)
{
    unsigned char *pixels = (void *)0;
    unsigned w = 0, h = 0;
    unsigned err = lodepng_decode32(&pixels, &w, &h,
                                    (const unsigned char *)data, size);
    if (err) return (int)err;

    do_blit(pixels, w, h, x, y,
            0, 0, (int)fb_width(), (int)fb_height());
    kfree(pixels);
    return 0;
}

int png_blit_centered(int ax, int ay, int aw, int ah,
                      const void *data, size_t size)
{
    unsigned char *pixels = (void *)0;
    unsigned w = 0, h = 0;
    unsigned err = lodepng_decode32(&pixels, &w, &h,
                                    (const unsigned char *)data, size);
    if (err) return (int)err;

    /* Center within the given area; clamp so top-left stays inside */
    int x = ax + (aw - (int)w) / 2;
    int y = ay + (ah - (int)h) / 2;
    if (x < ax) x = ax;
    if (y < ay) y = ay;

    do_blit(pixels, w, h, x, y,
            ax, ay, ax + aw, ay + ah);
    kfree(pixels);
    return 0;
}
