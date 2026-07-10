/* keyboard.c — PS/2 keyboard driver (Scan Code Set 1, US QWERTY)
 *
 * IRQ1 handler reads a scancode from port 0x60, converts it to ASCII
 * using a lookup table, and pushes the result into a small ring buffer.
 * Extended-key prefixes (0xE0) are consumed and the following byte is
 * ignored, which is enough for a basic shell.
 */

#include <kernel.h>
#include <arch/idt.h>
#include <drivers/keyboard.h>

#define KBD_DATA   0x60
#define KB_BUF     64

/* ── Scan-code-set-1 → ASCII tables (index = scancode) ─────────────────── */

/* Normal (unshifted) */
static const char sc_normal[128] = {
/*00*/  0,   27,  '1', '2', '3', '4', '5', '6',
/*08*/ '7', '8', '9', '0', '-', '=', '\b','\t',
/*10*/ 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i',
/*18*/ 'o', 'p', '[', ']', '\n', 0,  'a', 's',
/*20*/ 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';',
/*28*/'\'', '`',  0,  '\\','z', 'x', 'c', 'v',
/*30*/ 'b', 'n', 'm', ',', '.', '/',  0,  '*',
/*38*/  0,  ' ',  0,   0,   0,   0,   0,   0,
/*40*/  0,   0,   0,   0,   0,   0,   0,  '7',
/*48*/ '8', '9', '-', '4', '5', '6', '+', '1',
/*50*/ '2', '3', '0', '.',  0,   0,   0,   0,
/*58*/  0,   0,   0,   0,   0,   0,   0,   0,
/*60*/  0,   0,   0,   0,   0,   0,   0,   0,
/*68*/  0,   0,   0,   0,   0,   0,   0,   0,
/*70*/  0,   0,   0,   0,   0,   0,   0,   0,
/*78*/  0,   0,   0,   0,   0,   0,   0,   0,
};

/* Shifted */
static const char sc_shift[128] = {
/*00*/  0,   27,  '!', '@', '#', '$', '%', '^',
/*08*/ '&', '*', '(', ')', '_', '+', '\b','\t',
/*10*/ 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I',
/*18*/ 'O', 'P', '{', '}', '\n', 0,  'A', 'S',
/*20*/ 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':',
/*28*/ '"', '~',  0,  '|', 'Z', 'X', 'C', 'V',
/*30*/ 'B', 'N', 'M', '<', '>', '?',  0,  '*',
/*38*/  0,  ' ',  0,   0,   0,   0,   0,   0,
/*40*/  0,   0,   0,   0,   0,   0,   0,  '7',
/*48*/ '8', '9', '-', '4', '5', '6', '+', '1',
/*50*/ '2', '3', '0', '.',  0,   0,   0,   0,
/*58*/  0,   0,   0,   0,   0,   0,   0,   0,
/*60*/  0,   0,   0,   0,   0,   0,   0,   0,
/*68*/  0,   0,   0,   0,   0,   0,   0,   0,
/*70*/  0,   0,   0,   0,   0,   0,   0,   0,
/*78*/  0,   0,   0,   0,   0,   0,   0,   0,
};

/* ── Ring buffer ─────────────────────────────────────────────────────────── */

static volatile char kb_buf[KB_BUF];
static volatile int  kb_head = 0;
static volatile int  kb_tail = 0;

void kb_push(char c) {
    int next = (kb_head + 1) % KB_BUF;
    if (next != kb_tail) {          /* drop if full */
        kb_buf[kb_head] = c;
        kb_head = next;
    }
}

/* When set, kb_available/kb_getchar return nothing (WM owns the keyboard) */
static volatile int s_wm_owns = 0;

void kb_set_wm_focus(int wm_has_focus) { s_wm_owns = wm_has_focus; }

extern void kb_handler(interrupt_frame_t *frame);
extern void mouse_irq(interrupt_frame_t *frame);

/* Shell-side: blocked when WM owns input */
int  kb_available(void) { 
    /* Force poll */
    if (inb(0x64) & 0x01) {
        if (inb(0x64) & 0x20) mouse_irq((void*)0); else kb_handler((void*)0);
    }
    return (!s_wm_owns) && (kb_head != kb_tail); 
}

char kb_getchar(void) {
    if (s_wm_owns || kb_head == kb_tail) return 0;
    char c = kb_buf[kb_tail];
    kb_tail = (kb_tail + 1) % KB_BUF;
    return c;
}

/* WM-side: always reads regardless of ownership flag */
int  kb_wm_available(void) { 
    /* Force poll */
    if (inb(0x64) & 0x01) {
        if (inb(0x64) & 0x20) mouse_irq((void*)0); else kb_handler((void*)0);
    }
    return kb_head != kb_tail; 
}

char kb_wm_getchar(void) {
    if (kb_head == kb_tail) return 0;
    char c = kb_buf[kb_tail];
    kb_tail = (kb_tail + 1) % KB_BUF;
    return c;
}

/* ── IRQ1 handler ────────────────────────────────────────────────────────── */

static int g_shift    = 0;
static int g_extended = 0;   /* set after receiving 0xE0 prefix */
static volatile int g_kb_irqs = 0;  /* total IRQ1 firings for debugging */

int kb_irq_count(void) { return g_kb_irqs; }

void kb_handler(interrupt_frame_t *frame) {
    (void)frame;
    g_kb_irqs++;
    uint8_t st = inb(0x64);
    if (!(st & 0x01)) { pic_eoi(1); return; }
    uint8_t sc = inb(KBD_DATA);

    /* Extended key prefix — map arrow keys to KB_KEY_* codes */
    if (sc == 0xE0) { g_extended = 1; pic_eoi(1); return; }
    if (g_extended) {
        g_extended = 0;
        if (!(sc & 0x80)) {             /* key press, not release */
            switch (sc & 0x7F) {
                case 0x48: kb_push(KB_KEY_UP);    break;  /* Up    */
                case 0x50: kb_push(KB_KEY_DOWN);  break;  /* Down  */
                case 0x4B: kb_push(KB_KEY_LEFT);  break;  /* Left  */
                case 0x4D: kb_push(KB_KEY_RIGHT); break;  /* Right */
                case 0x53: kb_push('\x7F');       break;  /* Del   */
                default: break;
            }
        }
        pic_eoi(1);
        return;
    }

    int released = (sc & 0x80) != 0;
    sc &= 0x7F;

    if (sc == 0x2A || sc == 0x36) {   /* LSHIFT / RSHIFT */
        g_shift = !released;
        pic_eoi(1);
        return;
    }

    if (!released) {
        char c = g_shift ? sc_shift[sc] : sc_normal[sc];
        if (c) kb_push(c);
    }

    pic_eoi(1);
}

#include <drivers/driver.h>

/* ── Init ────────────────────────────────────────────────────────────────── */

void kb_init(void) {
    /* Drain any stale bytes in the output buffer */
    while (inb(0x64) & 0x01)
        (void)inb(KBD_DATA);

    /* Explicitly enable keyboard interrupts at the 8042 level.
     * Bit 0 of the command byte (0x64/0x20) must be set for the 8042
     * to assert IRQ1.  PIC unmasking alone is not enough. */
    while (inb(0x64) & 0x02);          /* wait: input buffer empty   */
    outb(0x64, 0x20);                   /* request command byte       */
    while (!(inb(0x64) & 0x01));        /* wait: output buffer full   */
    uint8_t cfg = inb(0x60);
    cfg |= 0x41;    /* bit 0 = keyboard interrupt enable, bit 6 = scan-set 2→1 translate */
    cfg &= ~0x10;   /* bit 4 = 0  → keyboard clock enabled */
    while (inb(0x64) & 0x02);
    outb(0x64, 0x60);                   /* write command byte command */
    while (inb(0x64) & 0x02);
    outb(0x60, cfg);
    
    /* Discard any leftover junk */
    while (inb(0x64) & 0x01) inb(KBD_DATA);

    idt_set_handler(IRQ_BASE + 1, kb_handler);
    pic_unmask(1);
}

/* ── Driver registration ─────────────────────────────────────────────────── */

static int kbd_drv_init(void) { kb_init(); return 0; }

static const driver_ops_t kbd_ops = {
    .name   = "keyboard",
    .desc   = "PS/2 keyboard (IRQ1, scan-set 1)",
    .init   = kbd_drv_init,
    .remove = (void *)0,
};
DECLARE_DRIVER(kbd_ops);
