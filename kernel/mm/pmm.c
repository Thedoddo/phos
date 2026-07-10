/* pmm.c — Physical Memory Manager (bitmap over E820 map)
 *
 * Layout:
 *   1 bit per 4-KB page, covering up to 4 GB of physical memory.
 *   1 = USED,  0 = FREE.
 *   Bitmap lives in .bss → automatically covered by the kernel reservation.
 *
 * Reservation policy (set in pmm_init):
 *   The first 2 MB [0x000000, 0x200000) is permanently marked USED, which
 *   covers the IVT/BDA, BIOS, VGA, bootloader stages, page tables, the
 *   kernel binary + BSS (including this bitmap), and the kernel stack.
 */

#include <mm/pmm.h>
#include <kernel.h>

#define PAGE_SIZE     4096ULL
#define PMM_MAXPAGES  (1ULL << 20)          /* 4 GB / 4 KB = 1 M pages  */
#define BITMAP_WORDS  (PMM_MAXPAGES / 64)   /* 16 384 uint64_t = 128 KB */

/* 1 = used / reserved,  0 = free */
static uint64_t pmm_bitmap[BITMAP_WORDS];   /* 128 KB in .bss           */

/* Linker-provided end of BSS (everything below this is kernel image) */
extern char _bss_end[];

static uint64_t pmm_nfree  = 0;
static uint64_t pmm_ntotal = 0;

/* ── Bit helpers ─────────────────────────────────────────────────────────── */

static inline void pmm_set(uint64_t page) {
    pmm_bitmap[page >> 6] |=  (1ULL << (page & 63));
}
static inline void pmm_clr(uint64_t page) {
    pmm_bitmap[page >> 6] &= ~(1ULL << (page & 63));
}
static inline int pmm_get(uint64_t page) {
    return (int)((pmm_bitmap[page >> 6] >> (page & 63)) & 1);
}

/* ── Init ────────────────────────────────────────────────────────────────── */

void pmm_init(uint32_t count, e820_entry_t *map) {
    /* Start: every page is used */
    for (uint64_t i = 0; i < BITMAP_WORDS; i++)
        pmm_bitmap[i] = 0xFFFFFFFFFFFFFFFFULL;

    /* Free pages that fall inside usable E820 regions */
    for (uint32_t i = 0; i < count; i++) {
        if (map[i].type != E820_USABLE) continue;

        uint64_t base = ALIGN_UP(map[i].base,                PAGE_SIZE);
        uint64_t end  = ALIGN_DOWN(map[i].base + map[i].length, PAGE_SIZE);

        for (uint64_t a = base; a < end; a += PAGE_SIZE) {
            uint64_t pg = a / PAGE_SIZE;
            if (pg < PMM_MAXPAGES) {
                pmm_clr(pg);
                pmm_nfree++;
                pmm_ntotal++;
            }
        }
    }

    /* Re-mark everything below the kernel reservation boundary as used.
     * The reservation covers: IVT/BDA/BIOS, page tables, kernel binary,
     * all of BSS (including LVGL draw buffers and PMM bitmap), and the
     * 64 KB kernel boot stack placed just above BSS by entry.asm. */
    uint64_t phys_bss_end = (uint64_t)(uintptr_t)_bss_end;
    if (phys_bss_end >= 0xffffffff80000000ULL) {
        phys_bss_end -= 0xffffffff80000000ULL;
    }
    uint64_t reserve_end = (phys_bss_end + 65536ULL + PAGE_SIZE - 1)
                           & ~(PAGE_SIZE - 1);
    for (uint64_t a = 0; a < reserve_end; a += PAGE_SIZE) {
        uint64_t pg = a / PAGE_SIZE;
        if (pg < PMM_MAXPAGES && !pmm_get(pg)) {
            pmm_set(pg);
            pmm_nfree--;
        }
    }
}

/* ── Allocate N contiguous pages ─────────────────────────────────────────── */

void *pmm_alloc_pages(uint64_t n) {
    if (n == 0) return NULL;

    uint64_t rflags;
    __asm__ volatile("pushfq; pop %0" : "=r"(rflags));
    cpu_disable_interrupts();

    uint64_t run_start = 0, run_len = 0;

    for (uint64_t i = 0; i < PMM_MAXPAGES; ) {
        /* Fast-skip fully-used 64-page blocks */
        if (run_len == 0 && (i & 63) == 0 &&
            pmm_bitmap[i >> 6] == 0xFFFFFFFFFFFFFFFFULL) {
            i += 64;
            continue;
        }

        if (!pmm_get(i)) {
            if (run_len == 0) run_start = i;
            if (++run_len == n) {
                /* Found a run of n free pages — mark them used */
                for (uint64_t j = run_start; j < run_start + n; j++)
                    pmm_set(j);
                pmm_nfree -= n;
                if (rflags & (1ULL << 9)) cpu_enable_interrupts();
                return (void *)(uintptr_t)(run_start * PAGE_SIZE);
            }
            i++;
        } else {
            run_len = 0;
            i++;
        }
    }

    if (rflags & (1ULL << 9)) cpu_enable_interrupts();
    return NULL; /* OOM */
}

/* ── Free N pages ────────────────────────────────────────────────────────── */

void pmm_free_pages(void *ptr, uint64_t n) {
    if (ptr == NULL) return;
    
    uint64_t rflags;
    __asm__ volatile("pushfq; pop %0" : "=r"(rflags));
    cpu_disable_interrupts();

    uint64_t pg = (uint64_t)(uintptr_t)ptr / PAGE_SIZE;
    for (uint64_t i = pg; i < pg + n; i++) {
        if (i < PMM_MAXPAGES && pmm_get(i)) {
            pmm_clr(i);
            pmm_nfree++;
        }
    }

    if (rflags & (1ULL << 9)) cpu_enable_interrupts();
}

/* ── Statistics ──────────────────────────────────────────────────────────── */

uint64_t pmm_free_page_count(void)  { return pmm_nfree;  }
uint64_t pmm_total_page_count(void) { return pmm_ntotal; }
