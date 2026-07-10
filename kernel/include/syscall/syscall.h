#pragma once

/* Syscall numbers — keep in sync with user/libphos.h */
#define SYS_WRITE       1
#define SYS_YIELD       2    /* voluntarily yield CPU to scheduler          */
#define SYS_EXIT        60

/* Window manager syscalls */
#define SYS_WM_CREATE   10   /* (x|y<<16, w|h<<16) → window_id              */
#define SYS_WM_PRESENT  11   /* (window_id)         → 0                     */
#define SYS_WM_DESTROY  12   /* (window_id)         → 0                     */
#define SYS_WM_POLL     13   /* ()                  → 1 if event, 0 if none */
#define SYS_WM_GET_BUF  14   /* (window_id, *wm_buf_t) → 0 or -1             */
#define SYS_WM_MOUSE_SENS 15 /* (0=get, 1=set, val) → sens                   */

/* File I/O syscalls (use VFS; fd ≤3 = serial/null) */
#define SYS_OPEN        20   /* (path_va, flags)      → vfs_fd or -1        */
#define SYS_READ        21   /* (fd, buf_va, len)     → bytes or -1         */
#define SYS_CLOSE       22   /* (fd)                  → 0                   */
#define SYS_SEEK        23   /* (fd, offset)          → 0 or -1             */
#define SYS_CREAT       24   /* (path_va)             → vfs_fd or -1        */
#define SYS_WRITE_FILE  25   /* (fd, buf_va, len)     → bytes or -1         */
#define SYS_UNLINK      26   /* (path_va)             → 0 or -1             */
#define SYS_STAT        27   /* (path_va, stat_va)    → 0 or -1             */
#define SYS_SBRK        28   /* (increment)           → old_break or -1     */
#define SYS_READDIR     29   /* (path_va, buf_va, max) → entry count or -1   */
#define SYS_GETTIME     30   /* ()                    → seconds since 2000   */
#define SYS_MMAP        31   /* (size, flags=0)       → user_va or -1        */
#define SYS_WAITPID     32   /* (tid, *exit_code_va)  → tid or -1            */
#define SYS_GETTICKS    33   /* ()                    → system ticks (10ms)  */
#define SYS_SLEEP       34   /* (ticks)               → 0                    */

/* Install the int 0x80 syscall gate (DPL=3) and register the dispatcher.
 * Must be called after idt_init(). */
void syscall_init(void);

/* Linux-ABI dispatcher — called from syscall_entry.asm when user code
 * executes the SYSCALL instruction.  Handles Linux x86-64 syscall numbers
 * as used by musl libc and other Linux-targeting toolchains. */
#include <arch/idt.h>
void linux_syscall_dispatch(interrupt_frame_t *frame);
