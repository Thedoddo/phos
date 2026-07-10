#pragma once
#include <kernel.h>

#define MAX_TASKS         16
#define TASK_STACK_PAGES  4        /* 16 KB kernel stack per task       */
#define USER_STACK_PAGES  16       /* 64 KB user stack (grows down)     */
#define TASK_NAME_LEN    16

/* 0 must be DEAD so BSS-zeroed uninitialised slots are never picked by the
   scheduler. */
typedef enum {
    TASK_DEAD    = 0,
    TASK_READY   = 1,
    TASK_RUNNING = 2,
    TASK_ZOMBIE  = 3,   /* exited; waiting for sched_waitpid to reap the slot */
    TASK_SLEEPING = 4,
} task_state_t;

typedef struct {
    uint64_t     saved_rsp;         /* saved kernel stack pointer (context switch) */
    void        *stack;             /* kmalloc'd kernel stack base; NULL for task 0 */
    void        *user_stack;        /* kmalloc'd user-mode stack; NULL for kernel tasks */
    void       (*entry)(void);      /* kernel-side entry function */
    uint64_t     user_rip;          /* ring-3 entry point (0 for kernel tasks) */
    uint64_t     user_rsp;          /* ring-3 stack top (0 for kernel tasks) */
    uint64_t     kernel_stack_top;  /* top of kernel stack — written to TSS.RSP0 on switch */
    uint64_t     cr3;               /* physical address of PML4 (0 = boot page tables) */
    task_state_t state;
    uint32_t     tid;               /* 0 = slot unused */
    uint32_t     parent_tid;        /* tid of the task that spawned this one (0 = kernel root) */
    int32_t      exit_code;         /* set by sched_exit_code(); read by sched_waitpid() */
    char         name[TASK_NAME_LEN];
    uint64_t     run_ticks;         /* PIT ticks spent running this task */
    uint64_t     heap_end;          /* userspace heap break (0 for kernel tasks) */
    uint64_t     mmap_end;          /* next anonymous mmap address (0 = use default 0x40000000) */

    /* Per-task stdin ring buffer — filled by WM when window has focus */
#define TASK_STDIN_BUF 64
    char         stdin_buf[TASK_STDIN_BUF];
    int          stdin_head;
    int          stdin_tail;
    
    uint32_t     sleep_ticks;       /* remaining ticks to sleep */
} task_t;
