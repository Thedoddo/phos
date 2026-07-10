#pragma once

int fb_clip_rect(int screen_w, int screen_h, int *x, int *y, int *w, int *h);
int fb_union_rect(int *x, int *y, int *w, int *h,
                  int ax, int ay, int aw, int ah);
int fb_rect_intersects(int ax, int ay, int aw, int ah,
                       int bx, int by, int bw, int bh);
