#pragma once
#include <stdint.h>

/* Virtual Memory Manager — per-process 4-level page table management.
 *
 * All kernel physical addresses equal their virtual addresses (identity map).
 * Each user process gets its own PML4 built from PMM-allocated pages.
 *
 * Kernel region layout in every user PML4:
 *   0x000000 – 0x1FFFFF  2 MB huge page, P|R/W, U/S=0  (kernel code/data)
 *   0x200000 – 0x3FFFFF  2 MB huge page, P|R/W, U/S=0  (kernel heap/stack)
 *
 * User regions are added via vmm_map_4k with U/S=1.
 */

/* Allocate a fresh user-process PML4 pre-wired with the two kernel huge
 * pages above.  Returns the physical address of the PML4 page, or 0 on OOM. */
uint64_t vmm_create(void);

/* Map the 4 KB page at virtual address `virt` to physical frame `phys`
 * inside the page table rooted at `pml4_phys`.
 * `flags` = desired low-12 PTE bits (P is always forced on).
 * Intermediate table pages are allocated from the PMM as needed.
 * Returns 0 on success, -1 on allocation failure or huge-page conflict. */
int vmm_map_4k(uint64_t pml4_phys, uint64_t virt, uint64_t phys, uint64_t flags);

/* Clear the PTE for virtual address `virt` inside the page table rooted at
 * `pml4_phys` and issue an INVLPG.  Does NOT free the physical frame —
 * that is the caller's responsibility.
 * Returns 0 on success, -1 if the address is not mapped at 4 KB granularity
 * (e.g. huge page, or simply not present). */
int vmm_unmap_4k(uint64_t pml4_phys, uint64_t virt);

/* Free all page-table structure pages owned by pml4_phys
 * (PML4, PDPTs, PDs, PTs).  The physical frames the leaf PTEs point to are
 * NOT freed here — that is the caller's responsibility. */
void vmm_destroy(uint64_t pml4_phys);

/* Walk the page table rooted at pml4_phys and return the physical address
 * for virtual address virt.  Returns 0 if the address is not mapped.
 * Handles 4 KB pages, 2 MB huge pages, and 1 GB huge pages. */
uint64_t vmm_translate(uint64_t pml4_phys, uint64_t virt);

/* Return the raw 64-bit PTE for the given virtual address, or 0 if not mapped. */
uint64_t vmm_get_pte(uint64_t pml4_phys, uint64_t virt);

/* Load CR3 with pml4_phys, flushing the whole TLB. */
static inline void vmm_load(uint64_t pml4_phys) {
    __asm__ volatile("mov %0, %%cr3" : : "r"(pml4_phys) : "memory");
}

/* PTE flag presets -------------------------------------------------------- */
#define VMM_USER_OWNED  (1ULL << 9)            /* Custom bit: physical page is owned by user task */
#define VMM_USER_RW     (0x07ULL)              /* P | R/W | U/S            */
#define VMM_USER_RO     (0x05ULL)              /* P | R/O | U/S            */
#define VMM_NX          (1ULL << 63)           /* No-Execute (requires NXE in EFER) */
#define VMM_USER_RW_NX  (VMM_USER_RW | VMM_NX | VMM_USER_OWNED) /* data pages: user R/W, no-exec, owned */
#define VMM_USER_RO_NX  (VMM_USER_RO | VMM_NX | VMM_USER_OWNED) /* rodata: user R/O, no-exec, owned */
