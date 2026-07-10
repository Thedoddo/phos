#include <stdint.h>
#include <arch/gdt.h>
#include <kernel.h>

/* ── Descriptor types ──────────────────────────────────────────────────────── */

typedef struct {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  gran;       /* limit_high (4 bits) + flags (4 bits) */
    uint8_t  base_high;
} __attribute__((packed)) gdt_entry_t;

/* System (128-bit) descriptor — used for TSS */
typedef struct {
    gdt_entry_t low;
    uint32_t    base_upper;
    uint32_t    reserved;
} __attribute__((packed)) gdt_sys_entry_t;

typedef struct {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed)) gdtr_t;

/* TSS — 64-bit task state segment (minimal, needed for syscall ring-switch) */
typedef struct {
    uint32_t reserved0;
    uint64_t rsp0;       /* kernel stack for ring-0 on interrupt */
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist[7];     /* interrupt-stack-table */
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base;
} __attribute__((packed)) tss_t;

/* ── GDT storage ──────────────────────────────────────────────────────────── */
/*
 * Layout (selector / byte offset):
 *   0x00  null
 *   0x08  kernel code  (ring 0, 64-bit)
 *   0x10  kernel data  (ring 0)
 *   0x18  user   code  (ring 3, 64-bit)
 *   0x20  user   data  (ring 3)
 *   0x28  TSS          (16-byte system descriptor)
 */
#define GDT_ENTRIES 7    /* 5 regular + 2 for TSS (128-bit descriptor) */

static gdt_entry_t gdt[GDT_ENTRIES];
static tss_t       tss;
static gdtr_t      gdtr;

/* ── Helpers ─────────────────────────────────────────────────────────────── */

static void set_entry(int idx, uint32_t base, uint32_t limit,
                      uint8_t access, uint8_t gran) {
    gdt[idx].base_low  = (uint16_t)(base & 0xFFFF);
    gdt[idx].base_mid  = (uint8_t)((base >> 16) & 0xFF);
    gdt[idx].base_high = (uint8_t)((base >> 24) & 0xFF);
    gdt[idx].limit_low = (uint16_t)(limit & 0xFFFF);
    gdt[idx].access    = access;
    gdt[idx].gran      = (uint8_t)((gran & 0xF0) | ((limit >> 16) & 0x0F));
}

static void set_tss_entry(int idx, uint64_t base, uint32_t limit) {
    gdt_sys_entry_t *e = (gdt_sys_entry_t *)&gdt[idx];
    e->low.base_low  = (uint16_t)(base & 0xFFFF);
    e->low.base_mid  = (uint8_t)((base >> 16) & 0xFF);
    e->low.base_high = (uint8_t)((base >> 24) & 0xFF);
    e->low.limit_low = (uint16_t)(limit & 0xFFFF);
    e->low.access    = 0x89;   /* present, ring 0, TSS available */
    e->low.gran      = (uint8_t)((limit >> 16) & 0x0F);
    e->base_upper    = (uint32_t)(base >> 32);
    e->reserved      = 0;
}

/* Defined in gdt.asm — flushes segment registers after lgdt */
extern void gdt_flush(uint64_t gdtr_addr);
extern void tss_flush(void);

/* ── Public API ──────────────────────────────────────────────────────────── */

void gdt_init(void) {
    /* null descriptor */
    set_entry(0, 0, 0, 0, 0);

    /* kernel code — ring 0, 64-bit (L=1, D=0) */
    set_entry(1, 0, 0xFFFFF, 0x9A, 0xA0);

    /* kernel data — ring 0 */
    set_entry(2, 0, 0xFFFFF, 0x92, 0xC0);

    /* user code — ring 3, 64-bit */
    set_entry(3, 0, 0xFFFFF, 0xFA, 0xA0);

    /* user data — ring 3 */
    set_entry(4, 0, 0xFFFFF, 0xF2, 0xC0);

    /* TSS — index 5 & 6 (system / 128-bit descriptor) */
    for (int i = 0; i < (int)sizeof(tss_t); i++)
        ((uint8_t *)&tss)[i] = 0;
    tss.iomap_base = sizeof(tss_t);
    set_tss_entry(5, (uint64_t)&tss, sizeof(tss_t) - 1);

    gdtr.limit = (uint16_t)(sizeof(gdt) - 1);
    gdtr.base  = (uint64_t)&gdt;

    gdt_flush((uint64_t)&gdtr);
    tss_flush();

    /* Enable No-Execute in page tables (EFER.NXE, bit 11 of MSR 0xC0000080).
     * Must be set before any user PML4 with NX PTEs is loaded into CR3. */
    uint32_t efer_lo, efer_hi;
    __asm__ volatile("rdmsr" : "=a"(efer_lo), "=d"(efer_hi) : "c"(0xC0000080U));
    efer_lo |= (1U << 11);
    __asm__ volatile("wrmsr" :: "c"(0xC0000080U), "a"(efer_lo), "d"(efer_hi));
}

/* Kernel RSP used by syscall_entry.asm for the SYSCALL instruction path.
 * Exported so the ASM stub can load it; updated in gdt_set_kernel_stack(). */
uint64_t g_syscall_kernel_rsp;

/* Set the kernel stack pointer in the TSS (called on every context switch).
 * Also updates g_syscall_kernel_rsp so the SYSCALL entry stub uses the
 * correct stack for the running task. */
void gdt_set_kernel_stack(uint64_t rsp) {
    tss.rsp0             = rsp;
    g_syscall_kernel_rsp = rsp;
}

/* Enable the SYSCALL instruction and point LSTAR at our entry stub.
 * Must be called after gdt_init() and before any user task is launched.
 * We use IRETQ for the return path so SYSRET is never executed. */
void gdt_syscall_init(void) {
    extern void syscall_entry(void);

    /* Enable EFER.SCE (bit 0) — allows SYSCALL/SYSRET instructions */
    uint32_t efer_lo, efer_hi;
    __asm__ volatile("rdmsr" : "=a"(efer_lo), "=d"(efer_hi) : "c"(0xC0000080U));
    efer_lo |= 1U;
    __asm__ volatile("wrmsr" :: "c"(0xC0000080U), "a"(efer_lo), "d"(efer_hi));

    /* STAR MSR [0xC0000081]:
     *   bits [47:32] = kernel CS (0x08); kernel SS = 0x08+8 = 0x10
     *   bits [63:48] = user   CS base (0x18) — only needed for SYSRET
     */
    uint64_t star = ((uint64_t)0x0018U << 48) | ((uint64_t)0x0008U << 32);
    __asm__ volatile("wrmsr"
        :: "c"(0xC0000081U),
           "a"((uint32_t)star),
           "d"((uint32_t)(star >> 32)));

    /* LSTAR MSR [0xC0000082]: SYSCALL entry point */
    uint64_t lstar = (uint64_t)(uintptr_t)syscall_entry;
    __asm__ volatile("wrmsr"
        :: "c"(0xC0000082U),
           "a"((uint32_t)lstar),
           "d"((uint32_t)(lstar >> 32)));

    /* SFMASK MSR [0xC0000084]: clear IF (bit 9) and DF (bit 10) on entry */
    __asm__ volatile("wrmsr"
        :: "c"(0xC0000084U), "a"(0x600U), "d"(0U));

    kprintf("[GDT] SYSCALL enabled, LSTAR -> syscall_entry\n");
}
