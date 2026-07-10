/* sectest.c — Security hardening test suite
 *
 * Tests (in order):
 *   1. malloc / free roundtrip — writes a pattern and reads it back
 *   2. calloc         — verifies zero-initialisation
 *   3. realloc        — verifies data is preserved across resize
 *   4. sbrk           — verifies the syscall advances the break pointer
 *   5. NX heap test   — copies machine code to a heap buffer and calls it;
 *                       if NX is active the CPU raises #PF and the kernel
 *                       kills this task before the next printf fires.
 *
 * Expected serial.log output when everything is working:
 *   [SECTEST] malloc:    PASS
 *   [SECTEST] calloc:    PASS
 *   [SECTEST] realloc:   PASS
 *   [SECTEST] sbrk:      PASS
 *   [SECTEST] --- Positive tests done ---
 *   [SECTEST] NX heap test: executing heap shellcode...
 *   [SECTEST] (task should be killed by #PF right now)
 *   [FAULT] #PF in 'sectest' (tid N)          <-- from kernel IDT handler
 */

#include "libphos.h"

int main(void) {
    printf("[SECTEST] === Security Hardening Test Suite ===\n");

    /* ── 1. malloc / free ─────────────────────────────────────────────── */
    unsigned char *p = malloc(256);
    if (!p) { printf("[SECTEST] malloc:    FAIL (null)\n"); exit(1); }
    for (int i = 0; i < 256; i++) p[i] = (unsigned char)(i & 0xFF);
    int ok = 1;
    for (int i = 0; i < 256; i++)
        if (p[i] != (unsigned char)(i & 0xFF)) { ok = 0; break; }
    free(p);
    printf("[SECTEST] malloc:    %s\n", ok ? "PASS" : "FAIL (data mismatch)");

    /* ── 2. calloc ────────────────────────────────────────────────────── */
    int *arr = calloc(32, sizeof(int));
    if (!arr) { printf("[SECTEST] calloc:    FAIL (null)\n"); exit(1); }
    ok = 1;
    for (int i = 0; i < 32; i++) if (arr[i] != 0) { ok = 0; break; }
    free(arr);
    printf("[SECTEST] calloc:    %s\n", ok ? "PASS" : "FAIL (not zeroed)");

    /* ── 3. realloc ───────────────────────────────────────────────────── */
    char *s = malloc(4);
    if (!s) { printf("[SECTEST] realloc:   FAIL (null)\n"); exit(1); }
    s[0] = 'O'; s[1] = 'K'; s[2] = '\0';
    s = realloc(s, 128);
    ok = (s != (void*)0) && (s[0] == 'O') && (s[1] == 'K');
    if (s) free(s);
    printf("[SECTEST] realloc:   %s\n", ok ? "PASS" : "FAIL (data lost)");

    /* ── 4. sbrk ──────────────────────────────────────────────────────── */
    void *b0 = sbrk(0);      /* query current break  */
    void *b1 = sbrk(4096);   /* advance by one page  */
    void *b2 = sbrk(0);      /* query new break       */
    ok = (b1 == b0) && ((char *)b2 >= (char *)b0 + 4096);
    printf("[SECTEST] sbrk:      %s\n", ok ? "PASS" : "FAIL (break wrong)");

    printf("[SECTEST] --- Positive tests done ---\n");

    /* ── 5. NX heap execute test ──────────────────────────────────────── */
    printf("[SECTEST] NX heap test: executing heap shellcode...\n");
    printf("[SECTEST] (task should be killed by #PF right now)\n");

    unsigned char *buf = malloc(16);
    if (!buf) { printf("[SECTEST] NX test:   FAIL (malloc null)\n"); exit(1); }

    /* x86-64: mov eax, 0x1337 ; ret */
    buf[0] = 0xB8; buf[1] = 0x37; buf[2] = 0x13; buf[3] = 0x00; buf[4] = 0x00;
    buf[5] = 0xC3;

    typedef int (*fn_t)(void);
    fn_t fn = (fn_t)(void *)buf;
    int r = fn();           /* #PF here if NX is active */
    (void)r;

    /* Should never reach here if NX is working */
    printf("[SECTEST] NX heap:   FAIL (executed heap code without fault!)\n");
    exit(2);
    return 0;
}
