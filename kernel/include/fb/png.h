#pragma once
#include <stddef.h>

/**
 * Decode a PNG from memory and blit it to the framebuffer at (x, y).
 *
 * @param x     Left edge in pixels (may be negative — clipped).
 * @param y     Top  edge in pixels (may be negative — clipped).
 * @param data  Pointer to the raw PNG bytes in memory.
 * @param size  Size of the PNG data in bytes.
 * @return      0 on success, non-zero lodepng error code on failure.
 */
int png_blit(int x, int y, const void *data, size_t size);

/**
 * Decode a PNG from memory, center it within the rectangle
 * (ax, ay, aw, ah), and blit it to the framebuffer.
 * Pixels outside the area are clipped.
 * Returns 0 on success, non-zero lodepng error code on failure.
 */
int png_blit_centered(int ax, int ay, int aw, int ah,
                      const void *data, size_t size);
