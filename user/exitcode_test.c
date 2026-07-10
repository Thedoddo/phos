/* exitcode_test.c — exercises SYS_WAITPID / sched_exit_code
 *
 * When launched via `exec exitcode_test.elf` from the shell:
 *  - prints its own tid
 *  - sleeps ~half a second via yield loop
 *  - exits with code 42
 *
 * Shell should then print:
 *   exec: [tid=N] exited  code=42
 */
#include "libphos.h"

int main(void) {
    printf("exitcode_test: hello from ring-3\n");

    /* yield ~50 times (~half a second at 100 Hz preemption) to ensure
     * the shell is genuinely blocked in sched_waitpid, not just lucky. */
    for (int i = 0; i < 50; i++)
        yield();

    printf("exitcode_test: exiting with code 42\n");
    exit(42);
    return 0;
}
