/* vmm.c — per-process virtual memory manager for phOS
 *
 * Builds 4-level (PML4 → PDPT → PD → PT) page table trees using PMM pages.
 * The kernel region (0–4 MB) is represented as two 2 MB huge-page PD entries
 * so no PT pages are needed for the kernel; all non-huge PT entries belong to
 * user-space and can be freed by vmm_destroy.
 */

#include <mm/vmm.h>
#include <mm/pmm.h>
#include <kernel.h>

/* ── helpers ─────────────────────────────────────────────────────────────── */

/* Allocate one 4 KB page from PMM and zero it.  Returns physical address. */
static uint64_t alloc_pt_page(void) {
    void *p = pmm_alloc_pages(1);
    if (!p) return 0;
    uint64_t *w = (uint64_t *)PHYS_TO_VIRT(p);
    for (int i = 0; i < 512; i++) w[i] = 0;
    return (uint64_t)(uintptr_t)p;
}

/* ── public API ──────────────────────────────────────────────────────────── */

uint64_t vmm_create(void) {
    uint64_t pml4 = alloc_pt_page();
    if (!pml4) return 0;

    uint64_t *pml4v = (uint64_t *)PHYS_TO_VIRT(pml4);

    /* Copy Limine's boot CR3 completely to get identity mappings and higher half kernel */
    extern uint64_t g_kernel_cr3;
    uint64_t *kernel_pml4 = (uint64_t *)PHYS_TO_VIRT(g_kernel_cr3);
    for (int i = 0; i < 512; i++) {
        pml4v[i] = kernel_pml4[i];
    }

    uint64_t pdpt = alloc_pt_page();
    if (!pdpt) { pmm_free_pages((void *)(uintptr_t)pml4, 1); return 0; }
    
    uint64_t *pdptv = (uint64_t *)PHYS_TO_VIRT(pdpt);
    
    /* Copy kernel's PDPT at index 0 */
    if (kernel_pml4[0] & 1) {
        uint64_t *kpdpt = (uint64_t *)PHYS_TO_VIRT(kernel_pml4[0] & ~(uint64_t)0xFFF);
        for (int i = 0; i < 512; i++) pdptv[i] = kpdpt[i];
    }
    
    pml4v[0] = pdpt | 0x07; /* User access allowed to this PDPT */

    return pml4;
}

int vmm_map_4k(uint64_t pml4_phys, uint64_t virt,
               uint64_t phys,      uint64_t flags) {
    flags |= 0x01;  /* force P */

    uint64_t *pml4  = (uint64_t *)PHYS_TO_VIRT(pml4_phys);
    uint64_t  idx4  = (virt >> 39) & 0x1FF;
    uint64_t  pdpt_phys;

    if (pml4[idx4] & 1) {
        pdpt_phys = pml4[idx4] & ~(uint64_t)0xFFF;
    } else {
        pdpt_phys = alloc_pt_page();
        if (!pdpt_phys) { kprintf("[VMM] OOM alloc PDPT\n"); return -1; }
        pml4[idx4] = pdpt_phys | 0x07;
    }

    uint64_t *pdpt  = (uint64_t *)PHYS_TO_VIRT(pdpt_phys);
    uint64_t  idx3  = (virt >> 30) & 0x1FF;
    uint64_t  pd_phys;

    if (pdpt[idx3] & 1) {
        pd_phys = pdpt[idx3] & ~(uint64_t)0xFFF;
    } else {
        pd_phys = alloc_pt_page();
        if (!pd_phys) { kprintf("[VMM] OOM alloc PD\n"); return -1; }
        pdpt[idx3] = pd_phys | 0x07;
    }

    uint64_t *pd    = (uint64_t *)PHYS_TO_VIRT(pd_phys);
    uint64_t  idx2  = (virt >> 21) & 0x1FF;

    if (pd[idx2] & 0x80) { kprintf("[VMM] huge page conflict va=0x%llx pd[%llu]=0x%llx\n", (unsigned long long)virt, (unsigned long long)idx2, (unsigned long long)pd[idx2]); return -1; }

    uint64_t pt_phys;
    if (pd[idx2] & 1) {
        pt_phys = pd[idx2] & ~(uint64_t)0xFFF;
    } else {
        pt_phys = alloc_pt_page();
        if (!pt_phys) { kprintf("[VMM] OOM alloc PT\n"); return -1; }
        pd[idx2] = pt_phys | 0x07;
    }

    uint64_t *pt    = (uint64_t *)PHYS_TO_VIRT(pt_phys);
    uint64_t  idx1  = (virt >> 12) & 0x1FF;
    pt[idx1] = (phys & ~(uint64_t)0xFFF) | flags;

    return 0;
}

uint64_t vmm_translate(uint64_t pml4_phys, uint64_t virt) {
    uint64_t pte = vmm_get_pte(pml4_phys, virt);
    if (!pte) return 0;
    
    /* 1 GB huge page */
    if (pte & (1ULL << 7) && (virt >> 30) == ((virt >> 30) & 0x1FF))
        return (pte & ~(uint64_t)0x3FFFFFFF) | (virt & 0x3FFFFFFF);
        
    /* 2 MB huge page */
    if (pte & (1ULL << 7) && (virt >> 21) == ((virt >> 21) & 0x1FF))
        return (pte & ~(uint64_t)0x1FFFFF) | (virt & 0x1FFFFF);

    /* 4 KB page */
    return (pte & 0x000FFFFFFFFFF000ULL) | (virt & 0xFFF);
}

uint64_t vmm_get_pte(uint64_t pml4_phys, uint64_t virt) {
    uint64_t idx4 = (virt >> 39) & 0x1FF;
    uint64_t idx3 = (virt >> 30) & 0x1FF;
    uint64_t idx2 = (virt >> 21) & 0x1FF;
    uint64_t idx1 = (virt >> 12) & 0x1FF;

    uint64_t *pml4 = (uint64_t *)PHYS_TO_VIRT(pml4_phys);
    if (!(pml4[idx4] & 1)) return 0;

    uint64_t *pdpt = (uint64_t *)PHYS_TO_VIRT(pml4[idx4] & ~(uint64_t)0xFFF);
    if (!(pdpt[idx3] & 1)) return 0;
    /* 1 GB huge page */
    if (pdpt[idx3] & (1ULL << 7))
        return pdpt[idx3];

    uint64_t *pd = (uint64_t *)PHYS_TO_VIRT(pdpt[idx3] & ~(uint64_t)0xFFF);
    if (!(pd[idx2] & 1)) return 0;
    /* 2 MB huge page */
    if (pd[idx2] & (1ULL << 7))
        return pd[idx2];

    uint64_t *pt = (uint64_t *)PHYS_TO_VIRT(pd[idx2] & ~(uint64_t)0xFFF);
    if (!(pt[idx1] & 1)) return 0;
    
    return pt[idx1];
}

int vmm_unmap_4k(uint64_t pml4_phys, uint64_t virt) {
    uint64_t *pml4 = (uint64_t *)PHYS_TO_VIRT(pml4_phys);
    uint64_t  idx4 = (virt >> 39) & 0x1FF;
    if (!(pml4[idx4] & 1)) return -1;

    uint64_t *pdpt = (uint64_t *)PHYS_TO_VIRT(pml4[idx4] & ~(uint64_t)0xFFF);
    uint64_t  idx3 = (virt >> 30) & 0x1FF;
    if (!(pdpt[idx3] & 1) || (pdpt[idx3] & 0x80)) return -1; /* absent or 1GB huge */

    uint64_t *pd   = (uint64_t *)PHYS_TO_VIRT(pdpt[idx3] & ~(uint64_t)0xFFF);
    uint64_t  idx2 = (virt >> 21) & 0x1FF;
    if (!(pd[idx2] & 1) || (pd[idx2] & 0x80)) return -1;     /* absent or 2MB huge */

    uint64_t *pt   = (uint64_t *)PHYS_TO_VIRT(pd[idx2] & ~(uint64_t)0xFFF);
    uint64_t  idx1 = (virt >> 12) & 0x1FF;
    if (!(pt[idx1] & 1)) return -1;    /* page not present */

    pt[idx1] = 0;   /* clear PTE */
    /* Invalidate TLB for this single virtual page */
    __asm__ volatile("invlpg (%0)" :: "r"(virt) : "memory");
    return 0;
}

void vmm_destroy(uint64_t pml4_phys) {
    uint64_t *pml4 = (uint64_t *)PHYS_TO_VIRT(pml4_phys);
    /* Only free the user half of PML4 (indices 0 to 255) to avoid freeing kernel mappings */
    for (int i4 = 0; i4 < 256; i4++) {
        if (!(pml4[i4] & 1)) continue;
        uint64_t *pdpt = (uint64_t *)PHYS_TO_VIRT(pml4[i4] & ~(uint64_t)0xFFF);
        for (int i3 = 0; i3 < 512; i3++) {
            if (!(pdpt[i3] & 1)) continue;
            
            /* DO NOT free Limine identity mappings! In phOS, we only map user stuff with U/S=1 (0x04) */
            if (!(pdpt[i3] & 0x04)) continue;
            
            uint64_t *pd = (uint64_t *)PHYS_TO_VIRT(pdpt[i3] & ~(uint64_t)0xFFF);
            for (int i2 = 0; i2 < 512; i2++) {
                if (!(pd[i2] & 1) || (pd[i2] & 0x80)) continue; /* absent or huge */
                if (!(pd[i2] & 0x04)) continue; /* skip kernel/identity pages */
                
                uint64_t *pt = (uint64_t *)PHYS_TO_VIRT(pd[i2] & ~(uint64_t)0xFFF);
                for (int i1 = 0; i1 < 512; i1++) {
                    if (!(pt[i1] & 1)) continue;
                    if (!(pt[i1] & VMM_USER_OWNED)) continue; /* skip non-owned pages */
                    pmm_free_pages((void *)(uintptr_t)(pt[i1] & ~(uint64_t)0xFFF), 1);
                }
                pmm_free_pages((void *)(uintptr_t)(pd[i2] & ~(uint64_t)0xFFF), 1);
            }
            pmm_free_pages((void *)(uintptr_t)(pdpt[i3] & ~(uint64_t)0xFFF), 1);
        }
        pmm_free_pages((void *)(uintptr_t)(pml4[i4] & ~(uint64_t)0xFFF), 1);
    }
    pmm_free_pages((void *)(uintptr_t)pml4_phys, 1);
}
