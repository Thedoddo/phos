/* sched.c — cooperative round-robin scheduler for phOS
 *
 * Task 0 is always the kernel/shell context.  Additional tasks are spawned
 * via sched_spawn() and must call sched_yield() periodically.  A task that
 * returns from its entry function is reaped automatically by task_trampoline.
 */

#include <sched/sched.h>
#include <mm/heap.h>
#include <mm/vmm.h>
#include <mm/pmm.h>
#include <arch/gdt.h>
#include <elf/elf.h>
#include <kernel.h>

/* Declared in switch.asm */
void task_switch(uint64_t *old_rsp, uint64_t new_rsp, uint64_t new_cr3);

/* Declared in user_enter.asm */
extern void enter_ring3(uint64_t rip, uint64_t rsp);

/* ── State ─────────────────────────────────────────────────────────────── */

static task_t   g_tasks[MAX_TASKS];   /* BSS-zero → all state=TASK_DEAD    */
static int      g_current  = 0;
static uint32_t g_next_tid = 1;
static volatile int g_preempt_enabled = 0;

/* Boot/kernel CR3 captured in sched_init.  idt.asm reads this to restore the
 * full-4 GB identity-map page tables on every interrupt entry so ring-0 C code
 * can always reach kernel heap / WM data regardless of which user PML4 is
 * currently active.  Zero until sched_init runs; ISR skips the switch then. */
uint64_t g_kernel_cr3 = 0;

/* ── Internal helpers ──────────────────────────────────────────────────── */

/* Called (via ret in task_switch) when a new task first gets the CPU.
   Invokes the task's entry function; if it returns, exits gracefully. */
/* Kernel-side entry point for ring-3 tasks.
 * Runs at CPL=0, on the task's kernel stack.
 * Loads TSS.RSP0 then drops to ring 3 via iretq. */
static void user_task_entry(void) {
    task_t *t = &g_tasks[g_current];
    gdt_set_kernel_stack(t->kernel_stack_top);
    enter_ring3(t->user_rip, t->user_rsp);
    /* iretq never returns */
}

static void task_trampoline(void) {
    /* A new task's first run arrives here with IF=0 (cleared by the
     * sched_yield/sched_exit that triggered the initial task_switch).
     * Re-enable interrupts so the task can be preempted normally. */
    cpu_enable_interrupts();
    g_tasks[g_current].entry();
    sched_exit();
}

static void strncpy_safe(char *dst, const char *src, int max) {
    int i = 0;
    while (i < max - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

/* ── Public API ────────────────────────────────────────────────────────── */

void sched_init(void) {
    extern char _bss_end[];
    /* Register the current execution context as task 0 */
    g_tasks[0].state             = TASK_RUNNING;
    g_tasks[0].tid               = g_next_tid++;
    g_tasks[0].stack             = 0;   /* original kernel stack — not kmalloc'd */
    /* Boot stack top = (_bss_end + 64KB) rounded to 16 bytes, matching entry.asm */
    g_tasks[0].kernel_stack_top  = ((uintptr_t)_bss_end + 65536ULL) & ~(uintptr_t)15;
    /* Capture the boot page tables so we restore them when task 0 runs */
    uint64_t boot_cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(boot_cr3));
    g_tasks[0].cr3 = boot_cr3;
    g_kernel_cr3   = boot_cr3;   /* expose for ISR CR3-switch in idt.asm */
    strncpy_safe(g_tasks[0].name, "kernel", TASK_NAME_LEN);
}

int sched_spawn(void (*fn)(void), const char *name) {
    /* Find a free slot (slot 0 is always the kernel task) */
    int slot = -1;
    for (int i = 1; i < MAX_TASKS; i++) {
        if (g_tasks[i].state == TASK_DEAD) { slot = i; break; }
    }
    if (slot < 0) return -1;

    /* Allocate stack from PMM (page-aligned, freeable with pmm_free_pages) */
    void *stack = pmm_alloc_pages(TASK_STACK_PAGES);
    if (!stack) return -1;
    /* Zero the stack */
    uint8_t *sb = (uint8_t *)PHYS_TO_VIRT(stack);
    for (int i = 0; i < TASK_STACK_PAGES * 4096; i++) sb[i] = 0;

    task_t *t = &g_tasks[slot];
    t->stack      = stack;
    t->entry      = fn;
    t->tid        = g_next_tid++;
    t->state      = TASK_READY;
    t->parent_tid = g_tasks[g_current].tid;
    strncpy_safe(t->name, name, TASK_NAME_LEN);

    /* Kernel tasks share the kernel address space. */
    uint64_t cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    t->cr3 = cr3;

    /* Build the initial stack frame that task_switch expects:
     *
     *   stack_top - 56  ← saved_rsp (points here)
     *     [+0]  r15 = 0
     *     [+8]  r14 = 0
     *     [+16] r13 = 0
     *     [+24] r12 = 0
     *     [+32] rbp = 0
     *     [+40] rbx = 0
     *     [+48] ret → task_trampoline
     */
    uintptr_t stack_top = (uintptr_t)PHYS_TO_VIRT(stack) + (uintptr_t)(TASK_STACK_PAGES * 4096);
    stack_top &= ~(uintptr_t)0xF;  /* 16-byte align */

    t->kernel_stack_top = stack_top;  /* TSS.RSP0 for this task */

    uint64_t *sp = (uint64_t *)stack_top;
    *--sp = (uint64_t)(uintptr_t)task_trampoline;  /* ret address */
    *--sp = 0;  /* rbx */
    *--sp = 0;  /* rbp */
    *--sp = 0;  /* r12 */
    *--sp = 0;  /* r13 */
    *--sp = 0;  /* r14 */
    *--sp = 0;  /* r15 */
    t->saved_rsp = (uint64_t)(uintptr_t)sp;

    return (int)t->tid;
}

int sched_spawn_user(const uint8_t *data, uint32_t size, const char *name) {
    /* Find a free slot */
    int slot = -1;
    for (int i = 1; i < MAX_TASKS; i++) {
        if (g_tasks[i].state == TASK_DEAD) { slot = i; break; }
    }
    if (slot < 0) return -1;

    /* Create a per-process page table pre-wired with kernel huge pages */
    uint64_t pml4 = vmm_create();
    if (!pml4) return -1;

    /* Load the ELF into user address space; returns virtual entry point */
    uint64_t entry = elf_load(data, size, pml4);
    if (!entry) { vmm_destroy(pml4); return -1; }

    /* User stack: USER_STACK_PAGES pages (64 KB) below 0x2000000.
     * RSP starts at 0x2000000 and grows down.
     * The page just below the bottom is never mapped — natural guard. */
    void *ustk = pmm_alloc_pages(USER_STACK_PAGES);
    if (!ustk) { vmm_destroy(pml4); return -1; }
    uint8_t *sb = (uint8_t *)PHYS_TO_VIRT(ustk);
    for (int i = 0; i < USER_STACK_PAGES * 4096; i++) sb[i] = 0;
    for (int i = 0; i < USER_STACK_PAGES; i++) {
        uint64_t vaddr = (0x2000000ULL - (uint64_t)USER_STACK_PAGES * 4096)
                         + (uint64_t)i * 4096;
        uint64_t phys  = (uint64_t)(uintptr_t)ustk + (uint64_t)i * 4096;
        if (vmm_map_4k(pml4, vaddr, phys, VMM_USER_RW_NX) < 0) {
            pmm_free_pages(ustk, USER_STACK_PAGES);
            vmm_destroy(pml4);
            return -1;
        }
    }

    /* Allocate kernel stack from PMM. HHDM handles mapping automatically. */
    void *kstack = pmm_alloc_pages(TASK_STACK_PAGES);
    if (!kstack) { pmm_free_pages(ustk, USER_STACK_PAGES); vmm_destroy(pml4); return -1; }

    task_t *t = &g_tasks[slot];
    t->stack      = kstack;
    t->user_stack = ustk;
    t->entry      = user_task_entry;
    t->tid        = g_next_tid++;
    t->state      = TASK_READY;
    t->parent_tid = g_tasks[g_current].tid;
    t->user_rip   = entry;
    t->user_rsp   = 0x2000000ULL;  /* stack top — grows down through USER_STACK_PAGES */
    t->heap_end   = 0x2100000ULL;    /* heap starts above stack, grows upward */
    t->cr3        = pml4;
    strncpy_safe(t->name, name, TASK_NAME_LEN);

    uintptr_t kstack_top = ((uintptr_t)PHYS_TO_VIRT(kstack) + (uintptr_t)(TASK_STACK_PAGES * 4096))
                           & ~(uintptr_t)0xF;
    t->kernel_stack_top = kstack_top;

    /* Build initial kernel stack frame for task_switch */
    uint64_t *sp = (uint64_t *)kstack_top;
    *--sp = (uint64_t)(uintptr_t)task_trampoline;
    *--sp = 0;  /* rbx */
    *--sp = 0;  /* rbp */
    *--sp = 0;  /* r12 */
    *--sp = 0;  /* r13 */
    *--sp = 0;  /* r14 */
    *--sp = 0;  /* r15 */
    t->saved_rsp = (uint64_t)(uintptr_t)sp;

    return (int)t->tid;
}

void sched_yield(void) {
    /* Disable interrupts for the duration of the switch to prevent a PIT IRQ
     * from re-entering sched_yield while we're mid-switch.  Save RFLAGS first
     * so we restore the caller's interrupt state (IF=1 for cooperative callers,
     * IF=0 for callers inside an IRQ handler) when this task is resumed. */
    uint64_t rflags;
    __asm__ volatile("pushfq; pop %0" : "=r"(rflags));
    cpu_disable_interrupts();

    /* Round-robin: find the next READY task after g_current */
    int next = -1;
    for (int i = 1; i < MAX_TASKS; i++) {
        int c = (g_current + i) % MAX_TASKS;
        if (g_tasks[c].state == TASK_READY) { next = c; break; }
    }
    if (next < 0) {
        /* No other tasks runnable.
         *   Cooperative caller (IF=1): re-enable interrupts and HLT so the
         *     CPU idles until the next IRQ wakes us.
         *   Preemptive caller from IRQ handler (IF=0): just return — the
         *     surrounding isr_common will do iretq to resume the task.
         *     We must NOT hlt with IF=0 (deadlock) or enable IF here (would
         *     allow nested ISR frames to accumulate on the same stack). */
        if (rflags & (1ULL << 9)) {
            cpu_enable_interrupts();
            __asm__ volatile("hlt");
        } else {
            __asm__ volatile("push %0; popfq" :: "r"(rflags) : "cc");
        }
        return;
    }

    int prev = g_current;
    g_tasks[prev].state = TASK_READY;
    g_current           = next;
    g_tasks[next].state = TASK_RUNNING;
    gdt_set_kernel_stack(g_tasks[next].kernel_stack_top);
    task_switch(&g_tasks[prev].saved_rsp, g_tasks[next].saved_rsp, g_tasks[next].cr3);
    /* Rescheduled: reap kernel stacks for DEAD and ZOMBIE tasks (safe now —
     * we are on our own stack, not theirs).  ZOMBIE tasks keep their task_t
     * entry alive (exit_code must be readable by sched_waitpid) but their
     * kernel stack is no longer needed once we've switched away. */
    for (int i = 1; i < MAX_TASKS; i++) {
        if ((g_tasks[i].state == TASK_DEAD || g_tasks[i].state == TASK_ZOMBIE)
            && g_tasks[i].stack) {
            pmm_free_pages(g_tasks[i].stack, TASK_STACK_PAGES);
            g_tasks[i].stack = NULL;
        }
    }
    /* Returns here when this task is rescheduled.  Restore the interrupt flag
     * that was in effect when this task originally called sched_yield(). */
    __asm__ volatile("push %0; popfq" :: "r"(rflags) : "cc");
}

void sched_sleep(uint32_t ticks) {
    uint64_t rflags;
    __asm__ volatile("pushfq; pop %0" : "=r"(rflags));
    cpu_disable_interrupts();
    g_tasks[g_current].state = TASK_SLEEPING;
    g_tasks[g_current].sleep_ticks = ticks;
    sched_yield();
    if (rflags & (1ULL << 9)) {
        cpu_enable_interrupts();
    }
}

__attribute__((noreturn)) void sched_exit_code(int code) {
    cpu_disable_interrupts();   /* prevent preemption while tearing down */

    /* Free user-mode resources immediately — we are on the kernel stack,
     * not the user stack, so it is safe to release these now. */
    if (g_tasks[g_current].user_stack) {
        pmm_free_pages(g_tasks[g_current].user_stack, USER_STACK_PAGES);
        g_tasks[g_current].user_stack = NULL;
    }
    /* Destroy the per-process page table if this was a user task.
     * Must happen before loading the next CR3.  Interrupts are off so
     * no TLB-related race can occur during the brief window between
     * vmm_destroy and vmm_load below. */
    if (g_tasks[g_current].cr3 && g_tasks[g_current].cr3 != g_kernel_cr3) {
        vmm_destroy(g_tasks[g_current].cr3);
        g_tasks[g_current].cr3 = 0;
    }

    g_tasks[g_current].exit_code = (int32_t)code;
    /* Transition to ZOMBIE: keep the task_t entry live (exit_code must be
     * readable by sched_waitpid) but mark it non-runnable.  The kernel
     * stack is freed lazily by the reaper loop in sched_yield once we have
     * safely switched to a different stack. */
    g_tasks[g_current].state = TASK_ZOMBIE;

    /* Find any other runnable task; fall back to task 0 */
    int next = 0;
    for (int i = 1; i < MAX_TASKS; i++) {
        int c = (g_current + i) % MAX_TASKS;
        if (g_tasks[c].state == TASK_READY) { next = c; break; }
    }

    int prev = g_current;
    g_current           = next;
    g_tasks[next].state = TASK_RUNNING;
    gdt_set_kernel_stack(g_tasks[next].kernel_stack_top);
    task_switch(&g_tasks[prev].saved_rsp, g_tasks[next].saved_rsp, g_tasks[next].cr3);

    /* Should be unreachable, but satisfy the compiler */
    for (;;) __asm__ volatile("hlt");
}

__attribute__((noreturn)) void sched_exit(void) {
    sched_exit_code(0);
}

task_t *sched_current(void) {
    return &g_tasks[g_current];
}

uint64_t sched_boot_cr3(void) {
    return g_tasks[0].cr3;
}

/* ── Preemptive tick ──────────────────────────────────────────────────── */

void sched_enable_preempt(void) {
    g_preempt_enabled = 1;
}

/* Called from the PIT IRQ0 handler every 10 ms.  Triggers a round-robin
 * context switch if preemption has been enabled.  Runs with IF=0. */
static uint64_t g_total_ticks = 0;

void sched_tick(void) {
    g_total_ticks++;
    /* Credit tick to the currently running task */
    for (int i = 0; i < MAX_TASKS; i++) {
        if (g_tasks[i].state == TASK_RUNNING) {
            g_tasks[i].run_ticks++;
        }
        
        /* Wake sleeping tasks */
        if (g_tasks[i].state == TASK_SLEEPING) {
            if (g_tasks[i].sleep_ticks > 0) {
                g_tasks[i].sleep_ticks--;
            }
            if (g_tasks[i].sleep_ticks == 0) {
                g_tasks[i].state = TASK_READY;
            }
        }
    }
    if (g_preempt_enabled)
        sched_yield();
}

uint64_t sched_total_ticks(void) { return g_total_ticks; }

int sched_waitpid(int tid, int32_t *out) {
    if (tid <= 0) return -1;
    for (;;) {
        for (int i = 0; i < MAX_TASKS; i++) {
            if (g_tasks[i].tid != (uint32_t)tid) continue;
            if (g_tasks[i].state == TASK_ZOMBIE || g_tasks[i].state == TASK_DEAD) {
                if (out) *out = g_tasks[i].exit_code;
                /* Fully reap: free any remaining kernel stack, clear the slot */
                if (g_tasks[i].stack) {
                    pmm_free_pages(g_tasks[i].stack, TASK_STACK_PAGES);
                    g_tasks[i].stack = NULL;
                }
                g_tasks[i].state = TASK_DEAD;
                g_tasks[i].tid   = 0;
                return 0;
            }
            /* Task is still running/ready — yield and retry */
            sched_yield();
            goto next_check;
        }
        return -1;   /* tid not found */
        next_check:;
    }
}

void sched_ps(void) {
    static const char *state_str[] = { "dead   ", "ready  ", "running", "zombie " };
    kprintf("  TID  STATE    NAME\n");
    for (int i = 0; i < MAX_TASKS; i++) {
        if (g_tasks[i].tid == 0) continue;
        const char *s = ((unsigned)g_tasks[i].state < 4u)
                        ? state_str[g_tasks[i].state] : "?      ";
        kprintf("  %3u  %s  %s\n", g_tasks[i].tid, s, g_tasks[i].name);
    }
}

int sched_snapshot(task_snap_t *out, int max) {
    int n = 0;
    for (int i = 0; i < MAX_TASKS && n < max; i++) {
        if (g_tasks[i].tid == 0) continue;
        out[n].tid       = g_tasks[i].tid;
        out[n].state     = (int)g_tasks[i].state;
        out[n].run_ticks = g_tasks[i].run_ticks;
        strncpy_safe(out[n].name, g_tasks[i].name, TASK_NAME_LEN);
        n++;
    }
    return n;
}

int sched_kill(int tid) {
    if (tid <= 1) return -1;  /* refuse to kill kernel or shell task */
    for (int i = 0; i < MAX_TASKS; i++) {
        if (g_tasks[i].tid == (uint32_t)tid && g_tasks[i].state != TASK_DEAD) {
            cpu_disable_interrupts();
            if (g_tasks[i].user_stack) {
                pmm_free_pages(g_tasks[i].user_stack, USER_STACK_PAGES);
                g_tasks[i].user_stack = NULL;
            }
            if (g_tasks[i].cr3 && g_tasks[i].cr3 != g_kernel_cr3) {
                vmm_destroy(g_tasks[i].cr3);
                g_tasks[i].cr3 = 0;
            }
            if (g_tasks[i].stack) {
                pmm_free_pages(g_tasks[i].stack, TASK_STACK_PAGES);
                g_tasks[i].stack = NULL;
            }
            g_tasks[i].state = TASK_DEAD;
            g_tasks[i].tid   = 0;
            cpu_enable_interrupts();
            return 0;
        }
    }
    return -1;
}

/* ── Per-task stdin ring buffer ─────────────────────────────────────────── */

void sched_task_stdin_push(uint32_t tid, char c) {
    for (int i = 0; i < MAX_TASKS; i++) {
        if (g_tasks[i].tid == tid && g_tasks[i].state != TASK_DEAD) {
            task_t *t = &g_tasks[i];
            int next = (t->stdin_head + 1) % TASK_STDIN_BUF;
            if (next != t->stdin_tail) {   /* drop if full */
                t->stdin_buf[t->stdin_head] = c;
                t->stdin_head = next;
            }
            return;
        }
    }
}

/* Returns -1 if no data available (non-blocking). */
int sched_task_stdin_pop(void) {
    task_t *t = sched_current();
    if (t->stdin_head == t->stdin_tail) return -1;
    unsigned char c = (unsigned char)t->stdin_buf[t->stdin_tail];
    t->stdin_tail = (t->stdin_tail + 1) % TASK_STDIN_BUF;
    return (int)c;
}
