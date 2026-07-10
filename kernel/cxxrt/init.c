/*
 * init.c — walk .init_array to call C++ static constructors.
 *
 * Call cxx_call_ctors() from kernel_main *after* heap_init() so that
 * any constructor using operator new has a working allocator.
 */

extern void (*__init_array_start[])(void);
extern void (*__init_array_end[])(void);

void cxx_call_ctors(void)
{
    for (void (**fn)(void) = __init_array_start; fn < __init_array_end; fn++)
        (*fn)();
}
