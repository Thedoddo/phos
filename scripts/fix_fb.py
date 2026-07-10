import sys

replacement = """/* Shadow accessors: return shadow buffer (packed w*4 pitch) when active,
 * otherwise fall back to the real VRAM base/pitch.                        */
void    *fb_render_buf  (void) { return g_shadow ? (void *)g_shadow : (void *)g_addr; }
uint32_t fb_render_pitch(void) { return g_shadow ? g_w * 4u : g_pitch; }

/* Allocate a full-screen RAM shadow.  Must be called after pmm_init().
 * Seeds the shadow by copying current VRAM content so the initial display
 * state is preserved.                                                     */
void fb_init_shadow(void)
{
    if (!g_ready || g_shadow) return;
    uint32_t pixels = g_w * g_h;
    uint32_t pages  = (pixels * 4u + 4095u) / 4096u;
    g_shadow = (uint32_t *)PHYS_TO_VIRT(pmm_alloc_pages((int)pages));
    if (!g_shadow) return;
    /* Seed shadow from current VRAM */
    for (uint32_t y = 0; y < g_h; y++) {
        const uint32_t *src = (const uint32_t *)((const uint8_t *)g_addr + y * g_pitch);
        uint32_t       *dst = g_shadow + y * g_w;
        for (uint32_t x = 0; x < g_w; x++) dst[x] = src[x];
    }
}

/* Copy shadow -> VRAM (optionally after waiting for vertical blank).
 * Does nothing when no shadow buffer has been allocated.                  */
void fb_flush(void)
{
    if (!g_shadow || !g_ready) return;
    /* Wait out current vsync, then wait for the next one to start */
    uint32_t n;
    for (n = 0; n < 0x200000u && (inb(0x3DA) & 0x08u); n++);
    for (n = 0; n < 0x200000u && !(inb(0x3DA) & 0x08u); n++);
    /* Transfer shadow -> VRAM one row at a time */
    for (uint32_t y = 0; y < g_h; y++) {
        const uint32_t *src = g_shadow + y * g_w;
        uint32_t       *dst = (uint32_t *)((uint8_t *)g_addr + y * g_pitch);
        uint32_t        w   = g_w;
        __asm__ volatile (
            "rep movsd"
            : "+D"(dst), "+S"(src), "+c"(w)
            :
            : "memory"
        );
    }
}

void fb_flush_rect(int x, int y, int w, int h)
{
    if (!g_shadow || !g_ready) return;
    if (!fb_clip_rect((int)g_w, (int)g_h, &x, &y, &w, &h)) return;

    for (int row = 0; row < h; row++) {
        uint32_t yy = (uint32_t)(y + row);
        const uint32_t *src = g_shadow + yy * g_w + (uint32_t)x;
        uint32_t *dst = (uint32_t *)((uint8_t *)g_addr + yy * g_pitch) + (uint32_t)x;
        uint32_t num = (uint32_t)w;
        __asm__ volatile (
            "rep movsd"
            : "+D"(dst), "+S"(src), "+c"(num)
            :
            : "memory"
        );
    }
}
"""

with open("kernel/fb/fb.c", "r") as f:
    lines = f.read().split("\n")

new_lines = lines[:54] + replacement.split("\n") + lines[94:]

with open("kernel/fb/fb.c", "w") as f:
    f.write("\n".join(new_lines))
