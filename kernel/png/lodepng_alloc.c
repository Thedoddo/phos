/* lodepng_alloc.c – custom heap allocators for lodepng in kernel space.
 * Compiled when LODEPNG_NO_COMPILE_ALLOCATORS is defined; provides the
 * three symbols that lodepng.c declares as extern. */
#include <stddef.h>
#include <mm/heap.h>

void *lodepng_malloc(size_t size)
{
    return kmalloc(size);
}

void *lodepng_realloc(void *ptr, size_t new_size)
{
    return krealloc(ptr, new_size);
}

void lodepng_free(void *ptr)
{
    kfree(ptr);
}
