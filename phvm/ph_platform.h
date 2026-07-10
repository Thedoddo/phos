/* ph_platform.h — thin OS abstraction for phVM
 *
 * On Windows / Linux: standard C stdio + stdlib
 * On phOS:           libphos.h (syscall wrappers, no stdlib)
 *
 * Include this instead of stdio.h / stdlib.h in all phvm sources.
 */
#pragma once

#ifdef PHOS_TARGET
/* ── phOS build ──────────────────────────────────────────────────────── */
#   include "../user/libphos.h"

    /* libphos printf writes to phOS stdout (SYS_WRITE fd=1) */
    /* malloc/free are in libphos.h via sbrk */
    /* file I/O: libphos fopen/fclose/fread/fwrite */

    static inline void ph_exit(int code) { exit(code); }

#else
/* ── Windows / Linux host build ──────────────────────────────────────── */
#   include <stdio.h>
#   include <stdlib.h>
#   include <string.h>
#   include <stdint.h>
#   include <stdarg.h>

    static inline void ph_exit(int code) { exit(code); }

#endif /* PHOS_TARGET */
