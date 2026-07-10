#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * fb.h — linear framebuffer interface
 *
 * fb_init() reads the VBE info block left by the bootloader at physical
 * address 0x1200 and initialises the global framebuffer state.
 *
 * All colours are 0xAARRGGBB (alpha byte ignored by the hardware but used
 * by LVGL's LV_COLOR_DEPTH 32 format).
 */

/* Called once from kernel_main after the memory map is printed. */
void fb_init(void);

/* Returns 1 if fb_init() succeeded (VBE mode was set by the bootloader). */
int fb_ready(void);

/* Framebuffer geometry */
uint32_t fb_width (void);
uint32_t fb_height(void);
uint32_t fb_pitch (void);   /* bytes per scan-line */

/* Raw pointer to the linear framebuffer (needed by LVGL flush callback) */
void *fb_addr(void);

/* Shadow buffer — allocate after pmm_init(); all drawing goes to RAM,
 * fb_flush() copies shadow → VRAM with vsync.                           */
void     fb_init_shadow(void);      /* alloc W×H shadow from PMM, seed from VRAM */
void     fb_flush(void);            /* vsync + copy shadow → VRAM                */
void     fb_flush_rect(int x, int y, int w, int h); /* copy clipped shadow rect */
void    *fb_render_buf(void);       /* shadow ptr when active, else VRAM base    */
uint32_t fb_render_pitch(void);     /* shadow pitch (w*4) or VRAM pitch          */

/* ── Drawing primitives ─────────────────────────────────────────────────── */

/* Fill the entire screen with one colour */
void fb_fill(uint32_t color);

/* Filled rectangle */
void fb_fill_rect(int x, int y, int w, int h, uint32_t color);

/* Outline rectangle (1 pixel border) */
void fb_draw_rect(int x, int y, int w, int h, uint32_t color);

/* Single pixel */
void     fb_put_pixel(int x, int y, uint32_t color);
uint32_t fb_get_pixel(int x, int y);

/* ── Framebuffer console ────────────────────────────────────────────────── */
/* Write one character to the scrolling framebuffer text console.
 * Call from kputchar() so all kprintf output is visible in the SDL window. */
void fbcon_putchar(char c);

/* Set foreground (text) and background colors, then clear the terminal area.
 * Colors are 0xFFRRGGBB (alpha byte is ignored by the hardware). */
void fbcon_set_fg(uint32_t fg);     /* change foreground color only, no clear */
void fbcon_set_colors(uint32_t fg, uint32_t bg);

/* Draw (show=1) or erase (show=0) an underline cursor at the current
 * fbcon cursor position.  Writing to the terminal always erases the old
 * cursor implicitly because fc_draw_char repaints the full cell. */
void fbcon_draw_cursor(int show);

/* Call once per WM tick.  ticks = pit_ticks().  focused = 1 when terminal
 * window is focused and visible; 0 hides the cursor immediately. */
void fbcon_cursor_tick(uint64_t ticks, int focused);

/* Restrict the fbcon to lines at or below y_off pixels from the top.
 * Clears the new terminal area to the current background color. */
void fbcon_set_y_offset(int y_off);

/* Set the fbcon to an arbitrary rectangle (x, y, w, h).
 * Pass w=0 or h=0 to use the full screen width / height-from-y.
 * Clears the viewport area and resets the cursor. */
void fbcon_set_viewport(int x, int y, int w, int h);

/* Clear the terminal viewport without touching anything outside it. */
void fbcon_clear(void);

/* Redirect fbcon output to an off-screen RAM buffer (w×h pixels).
 * All subsequent fbcon_putchar / scroll operations write to buf instead of
 * VRAM.  Pass buf=NULL to restore direct-to-VRAM mode.
 * Clears the buffer to the current background colour on entry. */
void fbcon_set_buffer(uint32_t *buf, uint32_t w, uint32_t h);
int  fbcon_take_dirty(void);   /* returns 1 if buffer was written since last call */
void fb_wait_vsync(void);      /* block until next vertical blanking interval */

/* Draw a NUL-terminated string at pixel (x,y) using the built-in bitmap font.
 * Does NOT affect fbcon cursor state — safe to call from window-manager code. */
void fb_draw_str(int x, int y, const char *s, uint32_t fg, uint32_t bg);

/* ── Char cell dimensions (FC_SCALE=2) ──────────────────────────────────── */
/* Useful for centering text drawn with fb_draw_str().                       */
#define FC_CHAR_W  12u   /* pixels per character cell  (5+1 cols × 2)      */
#define FC_CHAR_H  14u   /* pixels per character glyph (7 rows × 2)        */

#ifdef __cplusplus
}
#endif
