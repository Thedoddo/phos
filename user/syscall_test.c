/*
 * syscall_test.c — Linux-ABI syscall instruction test for phOS
 *
 * Compiled as a normal phOS user program (crt0 + libphos), but exercises
 * the new `syscall` instruction path (syscall_entry.asm → linux_compat.c)
 * via inline asm.
 *
 * printf() uses int $0x80 → visible on screen.
 * Inline `syscall` asm → exercises the Linux-ABI kernel path.
 */
#include "libphos.h"

/* ── raw Linux syscall helpers ─────────────────────────────────────────── */
static inline long __lsc1(long nr, long a0) {
    long r;
    __asm__ volatile("syscall"
        : "=a"(r) : "0"(nr), "D"(a0) : "rcx", "r11", "memory");
    return r;
}

static inline long __lsc3(long nr, long a0, long a1, long a2) {
    long r;
    __asm__ volatile("syscall"
        : "=a"(r) : "0"(nr), "D"(a0), "S"(a1), "d"(a2)
        : "rcx", "r11", "memory");
    return r;
}

/* Linux syscall numbers */
#define LNX_write   1
#define LNX_brk     12
#define LNX_getpid  39

int main(void) {
    printf("=== syscall instruction test ===\n");

    /* ── write via Linux syscall ───────────────────────────────────────── */
    const char *msg = "[linux] write(1) via syscall -> serial\n";
    long wret = __lsc3(LNX_write, 1, (long)msg, 39);
    printf("[linux] write returned %ld\n", wret);

    /* ── getpid via Linux syscall ─────────────────────────────────────── */
    long pid = __lsc1(LNX_getpid, 0);
    printf("[linux] getpid = %ld\n", pid);

    /* ── brk(0) — query heap end ──────────────────────────────────────── */
    long heap = __lsc1(LNX_brk, 0);
    printf("[linux] brk(0) = 0x%lx  %s\n",
           heap, heap > 0 ? "OK" : "FAIL");

    /* ── brk extend by one page ───────────────────────────────────────── */
    long new_heap = __lsc1(LNX_brk, heap + 4096);
    printf("[linux] brk extend: %s\n",
           new_heap == heap + 4096 ? "OK" : "FAIL");

    /* ── write to the newly mapped page (crash if mapping failed) ─────── */
    if (new_heap == heap + 4096) {
        volatile char *p = (volatile char *)(unsigned long)heap;
        p[0] = 0x42;
        printf("[linux] page write: OK (got 0x%x)\n", (unsigned)p[0]);
    }

    printf("=== done ===\n");
    return 0;
}
