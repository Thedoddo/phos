#pragma once
#include <sched/task.h>

/* Initialise the scheduler.  Must be called after heap_init().
   Registers the current execution context as task 0 ("kernel"). */
void    sched_init(void);

/* Spawn a new task.  Returns the new tid on success, -1 if the task table
   is full or memory allocation fails. */
int     sched_spawn(void (*fn)(void), const char *name);

/* Load the ELF binary at `data`/`size` into a fresh per-process address space
 * and spawn a ring-3 task for it.  Returns the new tid on success, -1 on
 * any failure (bad ELF, OOM, no free task slot). */
int     sched_spawn_user(const uint8_t *data, uint32_t size, const char *name);

/* Voluntarily give up the CPU.  Returns when this task is next scheduled. */
void    sched_yield(void);

/* Sleep for the given number of PIT ticks. */
void    sched_sleep(uint32_t ticks);

/* Mark the current task as a zombie (exit code 0) and switch away.
   Never returns. */
__attribute__((noreturn)) void sched_exit(void);

/* Same as sched_exit but saves `code` as the task's exit code so that a
   parent calling sched_waitpid() can retrieve it. */
__attribute__((noreturn)) void sched_exit_code(int code);

/* Block (yield-spin) until the task with the given tid has exited.
 * If `out` is non-NULL, the task's exit code is stored there.
 * Returns 0 on success, -1 if `tid` is not found. */
int sched_waitpid(int tid, int32_t *out);

/* Return a pointer to the currently running task_t. */
task_t *sched_current(void);

/* Return the physical address of the boot/kernel PML4 (CR3 for task 0). */
uint64_t sched_boot_cr3(void);

/* Print the task table to the kernel console. */
void    sched_ps(void);

/* Task snapshot (for task manager UI — does not print). */
typedef struct {
    uint32_t tid;
    int      state;       /* 0=dead 1=ready 2=running 3=zombie */
    char     name[TASK_NAME_LEN];
    uint64_t run_ticks;   /* cumulative PIT ticks running this task */
} task_snap_t;

/* Fill out[] with up to max live task entries. Returns count filled. */
int     sched_snapshot(task_snap_t *out, int max);

/* Total PIT ticks elapsed since sched_init. */
uint64_t sched_total_ticks(void);

/* Mark the task with given tid as dead. Returns 0 on success, -1 if not found.
 * Refuses to kill tid 0 or 1 (kernel/shell). */
int     sched_kill(int tid);

/* Per-task stdin ring buffer.
 * sched_task_stdin_push: called from WM (any context) when a key is typed in a
 *   focused user window.  Pushes c into the target task's stdin buffer.
 * sched_task_stdin_pop: called from syscall handler (current task context).
 *   Returns the next char (0–255) or -1 if the buffer is empty. */
void    sched_task_stdin_push(uint32_t tid, char c);
int     sched_task_stdin_pop(void);

/* Enable preemptive scheduling (call after sched_init). */
void    sched_enable_preempt(void);

/* Called by the PIT IRQ0 handler every tick to preempt the current task. */
void    sched_tick(void);
