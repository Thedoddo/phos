/* crt0.c — C runtime startup for phOS user programs
 *
 * Provides _start which:
 *   1. Walks .init_array to invoke C++ static constructors
 *   2. Calls main()
 *   3. Runs atexit / __cxa_atexit handlers (reverse registration order)
 *   4. Walks .fini_array to invoke C++ static destructors
 *   5. Calls exit() with main's return value
 *
 * Link this object first when building every user program so that _start
 * is the ELF entry point and main() is defined by the user program.
 */
#include "libphos.h"

/* ── .init_array / .fini_array boundaries (provided by user.ld) ─────────── */

extern void (*__init_array_start[])(void);
extern void (*__init_array_end[])(void);
extern void (*__fini_array_start[])(void);
extern void (*__fini_array_end[])(void);

/* ── atexit table ─────────────────────────────────────────────────────────── */

#define _ATEXIT_MAX 32

static struct {
    void (*fn)(void *);
    void *arg;
} _atexit_tbl[_ATEXIT_MAX];

static int _atexit_cnt = 0;

/* ABI symbol required by the C++ compiler for static-object destructors. */
void *__dso_handle = (void *)0;

int __cxa_atexit(void (*fn)(void *), void *arg, void *dso) {
    (void)dso;
    if (_atexit_cnt < _ATEXIT_MAX) {
        _atexit_tbl[_atexit_cnt].fn  = fn;
        _atexit_tbl[_atexit_cnt].arg = arg;
        _atexit_cnt++;
        return 0;
    }
    return -1;
}

/* Plain C atexit — wraps __cxa_atexit. */
int atexit(void (*fn)(void)) {
    return __cxa_atexit((void (*)(void *))fn, (void *)0, (void *)0);
}

/* ── Entry point ─────────────────────────────────────────────────────────── */

extern int main(void);

__attribute__((noreturn))
void _start(void) {
    /* 1. C++ static constructors */
    for (void (**fn)(void) = __init_array_start; fn < __init_array_end; fn++)
        (*fn)();

    /* 2. Run the program */
    int ret = main();

    /* 3. atexit / __cxa_atexit handlers (reverse registration order) */
    for (int i = _atexit_cnt - 1; i >= 0; i--)
        if (_atexit_tbl[i].fn) _atexit_tbl[i].fn(_atexit_tbl[i].arg);

    /* 4. C++ static destructors */
    for (void (**fn)(void) = __fini_array_start; fn < __fini_array_end; fn++)
        (*fn)();

    /* 5. Exit */
    exit(ret);
}
