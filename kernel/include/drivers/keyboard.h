#pragma once
#include <stdbool.h>

/* Special codes pushed for extended (0xE0) keys — outside printable ASCII */
#define KB_KEY_UP     0x01
#define KB_KEY_DOWN   0x02
#define KB_KEY_LEFT   0x03
#define KB_KEY_RIGHT  0x04

void kb_init(void);
int  kb_available(void);        /* non-zero if a char is waiting AND shell owns input */
char kb_getchar(void);          /* returns 0 if ring empty or WM owns input           */
int  kb_irq_count(void);        /* total IRQ1 firings since boot                      */

/* Keyboard focus routing -------------------------------------------------- */
void kb_push(char c);                         /* push a char into the ring buffer   */
void kb_set_wm_focus(int wm_has_focus); /* 1 = WM owns, 0 = shell owns        */
int  kb_wm_available(void);             /* always checks buffer (WM side)      */
char kb_wm_getchar(void);               /* always pops buffer  (WM side)       */
