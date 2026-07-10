/* kernel/drivers/mouse.c — PS/2 auxiliary (mouse) driver
 *
 * Uses the Intel 8042 PS/2 controller to enable the mouse port, then
 * registers an IRQ12 handler that assembles 3-byte standard PS/2 packets.
 * Tracks an absolute screen position by integrating relative deltas.
 *
 * Packet format (standard 3-byte PS/2):
 *   Byte 0: [Y_OVF|X_OVF|Y_SIGN|X_SIGN|1|MIDDLE|RIGHT|LEFT]
 *   Byte 1: X delta (two's complement)
 *   Byte 2: Y delta (two's complement, positive = up — inverted for screen)
 */

#include <kernel.h>
#include <arch/idt.h>
#include <drivers/mouse.h>
#include <fb/fb.h>

#define PS2_DATA   0x60
#define PS2_STATUS 0x64
#define PS2_CMD    0x64

#define SCREEN_W   1280
#define SCREEN_H   720

/* ── State ───────────────────────────────────────────────────────────────── */
static int g_mouse_sens = 10; /* 10 = 1.0x */
static volatile int32_t g_mx  = SCREEN_W / 2;
static volatile int32_t g_my  = SCREEN_H / 2;
static volatile int32_t g_mx_sub = (SCREEN_W / 2) * 10;
static volatile int32_t g_my_sub = (SCREEN_H / 2) * 10;
static volatile uint8_t g_btn = 0;

/* ── 8042 helpers ────────────────────────────────────────────────────────── */
static void ps2_cmd(uint8_t cmd) {
    while (inb(PS2_STATUS) & 0x02);   /* wait: input buffer empty */
    outb(PS2_CMD, cmd);
}

static void ps2_data(uint8_t d) {
    while (inb(PS2_STATUS) & 0x02);
    outb(PS2_DATA, d);
}

static uint8_t ps2_recv(void) {
    for (int i = 0; i < 100000; i++) {
        if (inb(PS2_STATUS) & 0x01)
            return inb(PS2_DATA);
    }
    return 0; /* timeout */
}

/* Send a command byte directly to the mouse (routes via 0xD4) */
static void mouse_cmd(uint8_t cmd) {
    ps2_cmd(0xD4);
    ps2_data(cmd);
    ps2_recv(); /* discard ACK */
}


/* ── IRQ12 handler ───────────────────────────────────────────────────────── */
void mouse_irq(interrupt_frame_t *frame) {
    (void)frame;

    static uint8_t pkt[3];
    static int     idx = 0;

    uint8_t st = inb(PS2_STATUS);
    if (!(st & 0x01)) { pic_eoi(12); return; }
    uint8_t b = inb(PS2_DATA);

    /* Byte 0 must have bit 3 set — use it to re-sync on desync */
    if (idx == 0 && !(b & 0x08)) { pic_eoi(12); return; }

    pkt[idx++] = b;

    if (idx == 3) {
        idx = 0;
        g_btn = pkt[0] & 0x07;

        int dx = pkt[1] - ((pkt[0] << 4) & 0x100);
        int dy = pkt[2] - ((pkt[0] << 3) & 0x100);

        g_mx_sub += dx * g_mouse_sens;
        g_my_sub -= dy * g_mouse_sens;

        int32_t nx = g_mx_sub / 10;
        int32_t ny = g_my_sub / 10;

        int32_t max_x = fb_ready() ? (int32_t)fb_width()  : SCREEN_W;
        int32_t max_y = fb_ready() ? (int32_t)fb_height() : SCREEN_H;

        if (nx < 0)           { nx = 0;           g_mx_sub = 0; }
        if (nx >= max_x)      { nx = max_x - 1;   g_mx_sub = nx * 10; }
        if (ny < 0)           { ny = 0;           g_my_sub = 0; }
        if (ny >= max_y)      { ny = max_y - 1;   g_my_sub = ny * 10; }

        g_mx = nx;
        g_my = ny;
    }

    pic_eoi(12);
}

/* ── Public API ──────────────────────────────────────────────────────────── */
int32_t mouse_x(void)   { return g_mx; }
int32_t mouse_y(void)   { return g_my; }
uint8_t mouse_btn(void) { return g_btn; }

void mouse_set_sens(int sens) {
    if (sens < 1) sens = 1;
    if (sens > 50) sens = 50;
    g_mouse_sens = sens;
}
int mouse_get_sens(void) { return g_mouse_sens; }

void mouse_init(void) {
    /* Flush any stale bytes from the output buffer */
    for (int i = 0; i < 16; i++) {
        if (!(inb(PS2_STATUS) & 0x01)) break;
        (void)inb(PS2_DATA);
    }

    /* Enable auxiliary device */
    ps2_cmd(0xA8);

    /* Read Compaq status byte; enable IRQ12 + IRQ1, enable mouse clock */
    ps2_cmd(0x20);
    uint8_t cfg = ps2_recv();
    cfg |= 0x43;    /* bit 0 = keyboard IRQ, bit 1 = mouse IRQ, bit 6 = translate */
    cfg &= ~0x20;   /* bit 5 = disable mouse clock → clear to enable */
    ps2_cmd(0x60);
    ps2_data(cfg);

    /* Tell mouse to use default settings */
    mouse_cmd(0xF6);
    /* Enable data reporting */
    mouse_cmd(0xF4);

    /* Discard any leftover junk (ACKs, etc.) */
    for (int i = 0; i < 16; i++) {
        if (!(inb(PS2_STATUS) & 0x01)) break;
        (void)inb(PS2_DATA);
    }

    /* Wire IRQ12 */
    idt_set_handler(IRQ_BASE + 12, mouse_irq);
    pic_unmask(12);
}

/* ── Driver registration ─────────────────────────────────────────────────── */

#include <drivers/driver.h>

static int mouse_drv_init(void) { mouse_init(); return 0; }

static const driver_ops_t mouse_ops = {
    .name   = "mouse",
    .desc   = "PS/2 mouse (IRQ12, 3-byte packet)",
    .init   = mouse_drv_init,
    .remove = (void *)0,
};
DECLARE_DRIVER(mouse_ops);
