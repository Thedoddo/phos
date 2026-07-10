#pragma once

/*
 * splash.h — phOS boot splash screen
 *
 * Call splash_show() near the end of kernel_main, just before spawning
 * the WM task.  It draws a full-screen animated logo + progress bar to the
 * framebuffer shadow, flushing each frame via fb_flush(), then clears to
 * black and returns.
 */
void splash_show(void);
