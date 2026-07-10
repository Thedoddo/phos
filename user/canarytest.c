/* canarytest.c — Heap canary corruption detection test
 *
 * Deliberately overwrites a heap block's magic field, then calls free().
 * The free() implementation in libphos.h checks the magic and calls exit(-1)
 * on mismatch, which terminates this task via SYS_EXIT.
 *
 * Expected serial.log output when heap canaries are working:
 *   [CANARY] Allocated block OK
 *   [CANARY] Corrupting header magic...
 *   [CANARY] Calling free() -- canary check should fire
 *   (task exits cleanly via exit(-1), no kernel panic)
 *
 * If the canary check is NOT working, the last line printed is:
 *   [CANARY] FAIL: free() did not detect corruption
 */

#include "libphos.h"

/* Mirror of the internal _hblk_t so we can access the magic field.
 * Must match the layout in libphos.h exactly. */
#define _CANARY_MAGIC 0xFEEDF00DFEEDD00DUL
typedef struct _ch {
    unsigned long magic;
    unsigned long size;
    int           free;
    struct _ch   *next;
} _ch_t;

int main(void) {
    printf("[CANARY] Heap canary corruption test\n");

    void *p = malloc(64);
    if (!p) { printf("[CANARY] malloc failed\n"); exit(1); }
    printf("[CANARY] Allocated block OK\n");

    _ch_t *hdr = (_ch_t *)p - 1;
    printf("[CANARY] Header magic: 0x%x%x (expect FEEDD00DFEEDD00D)\n",
           (unsigned)(hdr->magic >> 32), (unsigned)(hdr->magic & 0xFFFFFFFF));

    printf("[CANARY] Corrupting header magic...\n");
    hdr->magic = 0xDEADBEEFDEADBEEFUL;

    printf("[CANARY] Calling free() -- canary check should fire\n");
    free(p);    /* libphos.h free() calls exit(-1) on magic mismatch */

    /* Should never reach here */
    printf("[CANARY] FAIL: free() did not detect corruption\n");
    exit(3);
    return 0;
}
