#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* ── Port I/O ────────────────────────────────────────────────────────────── */

static inline void outb(uint16_t port, uint8_t val) {
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port) : "memory");
}
static inline uint8_t inb(uint16_t port) {
    uint8_t r;
    __asm__ volatile("inb %1, %0" : "=a"(r) : "Nd"(port) : "memory");
    return r;
}
static inline void outw(uint16_t port, uint16_t val) {
    __asm__ volatile("outw %0, %1" : : "a"(val), "Nd"(port) : "memory");
}
static inline uint16_t inw(uint16_t port) {
    uint16_t r;
    __asm__ volatile("inw %1, %0" : "=a"(r) : "Nd"(port) : "memory");
    return r;
}
static inline void outl(uint16_t port, uint32_t val) {
    __asm__ volatile("outl %0, %1" : : "a"(val), "Nd"(port) : "memory");
}
static inline uint32_t inl(uint16_t port) {
    uint32_t r;
    __asm__ volatile("inl %1, %0" : "=a"(r) : "Nd"(port) : "memory");
    return r;
}
/* Small I/O delay — write to an unused port */
static inline void io_wait(void) { outb(0x80, 0); }

/* ── CPU helpers ─────────────────────────────────────────────────────────── */

__attribute__((noreturn)) static inline void cpu_halt(void) {
    for (;;) __asm__ volatile("cli; hlt");
    __builtin_unreachable();
}
static inline void cpu_enable_interrupts(void)  { __asm__ volatile("sti"); }
static inline void cpu_disable_interrupts(void) { __asm__ volatile("cli"); }

/* ── Kernel panic ────────────────────────────────────────────────────────── */

#ifdef __cplusplus
extern "C" {
#endif

#include <arch/idt.h>

/* Advanced Kernel Panic (BSOD) */
__attribute__((noreturn)) void kernel_panic_ext(interrupt_frame_t *frame, const char *fmt, ...);
__attribute__((noreturn)) void kernel_panic(const char *fmt, ...);

/* PANIC(msg): halt with file + line context */
#define PANIC(msg) \
    kernel_panic("%s  (at %s:%d)", (msg), __FILE__, __LINE__)

/* ASSERT(cond): panic if condition is false */
#define ASSERT(cond) \
    do { if (!(cond)) kernel_panic("Assertion failed: %s  (at %s:%d)", \
        #cond, __FILE__, __LINE__); } while (0)

/* ── kprintf ─────────────────────────────────────────────────────────────── */

#include <stdarg.h>
int  kprintf(const char *fmt, ...);
int  kvprintf(const char *fmt, va_list args);
void kputchar(char c);

/* ── E820 memory map (passed from bootloader) ───────────────────────────── */

typedef struct {
    uint64_t base;
    uint64_t length;
    uint32_t type;       /* 1 = usable, 2 = reserved, 3 = ACPI reclaimable … */
    uint32_t acpi_ext;
} __attribute__((packed)) e820_entry_t;

#define E820_USABLE     1
#define E820_RESERVED   2

/* ── Useful macros ───────────────────────────────────────────────────────── */

#define ARRAY_LEN(a)    (sizeof(a) / sizeof((a)[0]))
#define ALIGN_UP(x, a)  (((x) + (a) - 1) & ~((a) - 1))
#define ALIGN_DOWN(x,a) ((x) & ~((a) - 1))

#define HHDM_OFFSET 0xffff800000000000ULL
#define PHYS_TO_VIRT(pa) ((void *)(uintptr_t)((uint64_t)(pa) + HHDM_OFFSET))
#define VIRT_TO_PHYS(va) ((uint64_t)(uintptr_t)(va) - HHDM_OFFSET)

#ifdef __cplusplus
}
#endif
