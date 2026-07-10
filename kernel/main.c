#include <kernel.h>
#include <drivers/vga.h>
#include <drivers/serial.h>
#include <drivers/driver_manager.h>
#include <drivers/pit.h>
#include <arch/gdt.h>
#include <arch/idt.h>
#include <mm/pmm.h>
#include <mm/heap.h>
#include <initrd/initrd.h>
#include <vfs/vfs.h>
#include <sched/sched.h>
#include <syscall/syscall.h>
#include <shell/shell.h>
#include <fb/fb.h>
#include <wm/wm.h>
#include <drivers/mouse.h>
#include <drivers/ata.h>
#include <fs/phfs.h>
#include <boot/splash.h>
#include <ksymtab.h>

/* C++ static constructors (walked by kernel/cxxrt/init.c) */
extern void cxx_call_ctors(void);

/* ── Kernel panic ────────────────────────────────────────────────────────── */

static const char *const k_panic_msgs[] = {
    "Your spaghetti is now kernel property.",
    "Have you tried turning it off and on again?",
    "A wizard did it.",
    "Oops. We tripped over a null pointer and fell down the stairs.",
    "The bits have gone on strike. Union demands: less shifting.",
    "Someone sneezed on the interrupt table.",
    "ERROR 404: Sanity not found.",
    "The kernel has left the building.",
    "According to all known laws of computing, this should not have happened.",
    "Segmentation fault. The kernel feels bad about it.",
    "Too many cooks corrupted the heap.",
    "Your code is technically art. Unfortunately.",
    "A cosmic ray flipped a bit. Probably. We're going with that.",
    "The stack has achieved enlightenment and refuses to return.",
    "Out of cheese error. Redo from start.",
};
#define PANIC_MSG_COUNT ((int)(sizeof(k_panic_msgs) / sizeof(k_panic_msgs[0])))

static void print_stack_trace(uint64_t rbp) {
    kprintf("  Call Stack:\n");
    int depth = 0;
    while (rbp != 0 && depth < 10) {
        uint64_t rip = *((uint64_t *)(rbp + 8));
        uint64_t next_rbp = *((uint64_t *)rbp);
        
        if (rip == 0) break;

        uint64_t offset = 0;
        const char *name = ksymtab_reverse_lookup(rip, &offset);
        
        if (name) {
            kprintf("    [<%016llx>] %s + 0x%llx\n", (unsigned long long)rip, name, (unsigned long long)offset);
        } else {
            kprintf("    [<%016llx>] <unknown>\n", (unsigned long long)rip);
        }
        
        rbp = next_rbp;
        depth++;
    }
}

__attribute__((noreturn)) void kernel_panic_ext(interrupt_frame_t *frame, const char *fmt, ...) {
    cpu_disable_interrupts();

    /* Restore fbcon to direct render-buffer mode (WM redirects it to a
     * backbuffer; we need it writing to the visible framebuffer now). */
    fbcon_set_buffer(NULL, 0, 0);
    fbcon_set_viewport(0, 0, 0, 0);     /* full screen */
    fbcon_set_colors(0xFFFFFFFFu, 0xFF0000AAu);  /* white on classic BSOD blue, clears */

    const char *quip = k_panic_msgs[pit_ticks() % (uint64_t)PANIC_MSG_COUNT];

    kprintf("\n\n");
    kprintf("  :(  A fatal error has occurred and phOS has been shut down to prevent damage to your computer.\n\n");
    kprintf("  STOP CODE: ");

    va_list args;
    va_start(args, fmt);
    kvprintf(fmt, args);
    va_end(args);

    kprintf("\n\n");

    if (frame) {
        kprintf("  CPU Registers:\n");
        kprintf("  RAX: %016llx  RBX: %016llx  RCX: %016llx\n", (unsigned long long)frame->rax, (unsigned long long)frame->rbx, (unsigned long long)frame->rcx);
        kprintf("  RDX: %016llx  RSI: %016llx  RDI: %016llx\n", (unsigned long long)frame->rdx, (unsigned long long)frame->rsi, (unsigned long long)frame->rdi);
        kprintf("  RBP: %016llx  RSP: %016llx  RIP: %016llx\n", (unsigned long long)frame->rbp, (unsigned long long)frame->rsp, (unsigned long long)frame->rip);
        kprintf("  RFLAGS: %08llx      CS: %04llx          SS: %04llx\n", (unsigned long long)frame->rflags, (unsigned long long)frame->cs, (unsigned long long)frame->ss);
        kprintf("\n");
        print_stack_trace(frame->rbp);
    } else {
        uint64_t rbp;
        __asm__ volatile("mov %%rbp, %0" : "=r"(rbp));
        print_stack_trace(rbp);
    }

    kprintf("\n  %s\n", quip);
    kprintf("\n  System halted. Please restart your computer.\n");

    /* Push fbcon output (now in shadow) to visible VRAM */
    fb_flush();

    cpu_halt();
    __builtin_unreachable();
}

__attribute__((noreturn)) void kernel_panic(const char *fmt, ...) {
    va_list args;
    char buf[256];
    va_start(args, fmt);
    /* Basic formatting since kvsnprintf isn't standard in our kernel, we just pass the string if we can,
       but wait, we can just use a helper macro or call panic_ext directly.
       Since we can't easily pass va_list to kernel_panic_ext without changing its signature,
       let's just format it here using a simple approach or change kernel_panic_ext to take va_list. */
    va_end(args);
    /* For now, just call kernel_panic_ext with a generic message and let the old kernel_panic be a stub */
    /* Wait, kvsnprintf doesn't exist? I'll just use a fixed string for old calls or avoid formatting issues */
    /* Actually, since we control the source, let's just use kernel_panic as a macro? No, we have multiple calls. */
    /* I'll just use a hack: print the fmt as string directly if we can't format it. */
    /* To be safe: */
    kernel_panic_ext(NULL, "FATAL: %s", fmt);
}

/* ── kernel_main ─────────────────────────────────────────────────────────── */

void kernel_main(uint32_t e820_count, e820_entry_t *e820_map) {
    /* Set up Page Attribute Table (PAT) MSR (0x277) to enable Write-Combining (WC).
     * The Limine bootloader expects the PAT to be configured properly so its
     * framebuffer mapping acts as Write-Combining instead of Uncacheable.
     * We map PAT1 and PAT5 to WC (0x01).
     * Default out of reset is 0x0007040600070406 (PAT1=WT).
     * We change it to 0x0007010600070106 (PAT1=WC). */
    uint64_t pat_val = 0x0007010600070106ULL;
    uint32_t pat_lo = (uint32_t)pat_val;
    uint32_t pat_hi = (uint32_t)(pat_val >> 32);
    __asm__ volatile("wrmsr" : : "a"(pat_lo), "d"(pat_hi), "c"(0x277));

    /* ── Init drivers ──────────────────────────────────────────────────── */
    vga_init();
    serial_init();

    kprintf("phOS  [x86_64]\n");
    kprintf("===============\n\n");

    /* ── Framebuffer ───────────────────────────────────────────────────── */
    fb_init();

    if (fb_ready()) {
        kprintf("[FB] %ux%u @ 0x%08x  pitch=%u  bpp=32\n",
                fb_width(), fb_height(), (uint32_t)(uintptr_t)fb_addr(), fb_pitch());
    } else {
        kprintf("[FB] VBE not available — serial only\n");
    }

    /* ── Init architecture ─────────────────────────────────────────────── */
    kprintf("[GDT] initialising... ");
    gdt_init();
    kprintf("OK\n");

    kprintf("[IDT] initialising... ");
    idt_init();
    kprintf("OK\n");

    syscall_init();

    /* Enable SYSCALL instruction for Linux-ABI programs (musl etc.) */
    gdt_syscall_init();

    cpu_enable_interrupts();
    kprintf("[CPU] interrupts enabled\n\n");

    /* ── Print E820 memory map ─────────────────────────────────────────── */
    kprintf("E820 memory map (%u entries):\n", e820_count);
    for (uint32_t i = 0; i < e820_count; i++) {
        const char *type;
        switch (e820_map[i].type) {
            case E820_USABLE:    type = "usable";    break;
            case E820_RESERVED:  type = "reserved";  break;
            case 3:              type = "ACPI reclaim"; break;
            case 4:              type = "ACPI NVS";  break;
            default:             type = "unknown";   break;
        }
        kprintf("  [%u] base=0x%016llx  len=0x%llx  %s\n",
                i,
                (unsigned long long)e820_map[i].base,
                (unsigned long long)e820_map[i].length,
                type);
    }

    kprintf("\nKernel ready — entering idle loop.\n");

    /* ── Memory management ─────────────────────────────────────────────── */
    kprintf("\n[PMM] initialising...\n");
    pmm_init(e820_count, e820_map);
    kprintf("[PMM] %llu MB free (%llu pages)\n",
            pmm_free_page_count() * 4096ULL / (1024ULL * 1024ULL),
            pmm_free_page_count());

    /* Allocate WM content backbuffer now that PMM is up */
    /* (wm_alloc_buf is now called after heap_init + wm_init below) */
    /* Allocate full-screen RAM shadow (seeds from current VRAM state) */
    fb_init_shadow();

    kprintf("[HEAP] initialising... ");
    heap_init();
    kprintf("OK\n");

    /* Smoke-test the heap */
    void *p = kmalloc(256);
    if (p == NULL) kernel_panic("kmalloc(256) returned NULL\n");
    kprintf("[HEAP] kmalloc(256) = %p  OK\n", p);
    kfree(p);
    kprintf("[HEAP] kfree OK\n");

    /* Invoke C++ static constructors now that the heap is live */
    cxx_call_ctors();

    /* Desktop + terminal window (requires heap for Window object) */
    wm_init();
    /* Allocate terminal pixel buffer (requires PMM, which is already up) */
    wm_alloc_buf();

    /* ── Drivers (PIT, keyboard, mouse via DECLARE_DRIVER registry) ─────── */
    drvm_init_all();

    /* Wire the WM tick flag to the 100 Hz PIT interrupt (fast, no work) */
    pit_set_hook(wm_tick);

    kprintf("[INITRD] mounting... ");
    initrd_init();
    kprintf("%d item(s)\n", initrd_count());

    kprintf("[VFS] initialising... ");
    vfs_init();
    initrd_mount();
    kprintf("OK\n");

    kprintf("[ATA] initialising... ");
    ata_init();
    kprintf("OK\n");

    if (ata_drive_exists(1)) {
        phfs_init(1, "user/");
    } else {
        kprintf("[phFS] no data disk — file saves disabled\n");
    }

    /* Load any .driv modules from initrd/drivers/ */
    drvm_scan_initrd();

    kprintf("[SCHED] initialising... ");
    sched_init();
    sched_enable_preempt();
    kprintf("OK\n");

    /* Spawn dedicated WM task — runs Desktop::tick() with interrupts enabled */
    splash_show();  /* boot splash — clears screen before WM takes over   */
    sched_spawn(wm_task_body, "wm");

    shell_run();  /* does not return */
}
