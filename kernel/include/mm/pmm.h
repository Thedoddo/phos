#pragma once
#include <kernel.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Physical Memory Manager — bitmap allocator over the E820 map.
 * Pages are 4 KB.  Physical address == virtual address (identity mapped). */

void     pmm_init(uint32_t count, e820_entry_t *map);

/* Allocate / free n *contiguous* 4-KB pages.
 * pmm_alloc_pages returns NULL on OOM.
 * Returned pointer is the physical (= virtual, identity-mapped) address. */
void    *pmm_alloc_pages(uint64_t n);
void     pmm_free_pages(void *ptr, uint64_t n);

uint64_t pmm_free_page_count(void);

#ifdef __cplusplus
}
#endif
uint64_t pmm_total_page_count(void);
