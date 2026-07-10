/* pit.c — Intel 8253/8254 Programmable Interval Timer driver
 *
 * Channel 0 is programmed in Mode 2 (rate generator) to produce IRQ0
 * at a configurable frequency.  The tick counter is incremented in the
 * IRQ handler and is usable for coarse delays via pit_sleep_ms().
 */

#include <kernel.h>
#include <arch/idt.h>
#include <drivers/pit.h>
#include <sched/sched.h>

#define PIT_CH0      0x40   /* Channel 0 data port    */
#define PIT_CMD      0x43   /* Mode / Command register */
#define PIT_BASE_HZ  1193182

static volatile uint64_t  g_ticks = 0;
static          uint32_t  g_hz    = 0;
static void (*g_tick_hook)(void)  = (void *)0;
static void (*g_tick_hook2)(void) = (void *)0;

void pit_set_hook(void (*fn)(void))  { g_tick_hook  = fn; }
void pit_set_hook2(void (*fn)(void)) { g_tick_hook2 = fn; }

static void pit_handler(interrupt_frame_t *frame) {
    (void)frame;
    g_ticks++;
    pic_eoi(0);
    if (g_tick_hook)  g_tick_hook();
    if (g_tick_hook2) g_tick_hook2();
    sched_tick();   /* preemptive round-robin if enabled */
}

void pit_init(uint32_t hz) {
    g_hz = hz;
    uint32_t divisor = PIT_BASE_HZ / hz;

    /* Channel 0 | lobyte/hibyte | Mode 2 (rate generator) | binary */
    outb(PIT_CMD, 0x34);
    outb(PIT_CH0, (uint8_t)(divisor & 0xFF));
    outb(PIT_CH0, (uint8_t)((divisor >> 8) & 0xFF));

    idt_set_handler(IRQ_BASE + 0, pit_handler);
    pic_unmask(0);
}

/* ── Driver registration ─────────────────────────────────────────────────── */

#include <drivers/driver.h>

static int pit_drv_init(void) { pit_init(100); return 0; }

static const driver_ops_t pit_ops = {
    .name   = "pit",
    .desc   = "8253/8254 PIT timer (100 Hz, IRQ0)",
    .init   = pit_drv_init,
    .remove = (void *)0,
};
DECLARE_DRIVER(pit_ops);

uint64_t pit_ticks(void) { return g_ticks; }

void pit_sleep_ms(uint64_t ms) {
    uint64_t target = g_ticks + (ms * (uint64_t)g_hz) / 1000ULL + 1;
    while (g_ticks < target)
        __asm__ volatile("hlt");
}
