/*
 * cxxrt.cpp — minimal C++ runtime for phOS (bare-metal, no libc)
 *
 * Provides:
 *   operator new / delete   backed by kmalloc / kfree
 *   __cxa_pure_virtual       spin on bad vtable dispatch
 *   __cxa_atexit / __dso_handle  no-op stubs (kernel never exits)
 */

#include <stddef.h>
#include <mm/heap.h>

/* ── Heap-backed allocation ─────────────────────────────────────────────── */

void *operator new  (size_t n)           { return kmalloc(n); }
void *operator new[](size_t n)           { return kmalloc(n); }

void  operator delete  (void *p) noexcept { kfree(p); }
void  operator delete[](void *p) noexcept { kfree(p); }
/* Sized-delete (C++14) — just forward to the unsized version */
void  operator delete  (void *p, size_t) noexcept { kfree(p); }
void  operator delete[](void *p, size_t) noexcept { kfree(p); }

/* ── ABI stubs ──────────────────────────────────────────────────────────── */

extern "C" {

/* Called when a pure-virtual function is dispatched (should never happen). */
void __cxa_pure_virtual() { for (;;); }

/* Static-destructor registration — no-op because the kernel never exits. */
void *__dso_handle = nullptr;
int   __cxa_atexit(void (*)(void *), void *, void *) { return 0; }

} /* extern "C" */
