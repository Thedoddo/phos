/* elf.c — ELF64 static executable loader for phOS
 *
 * Each PT_LOAD segment gets its own set of PMM-allocated 4 KB physical frames
 * that are mapped into the caller-supplied per-process page table via
 * vmm_map_4k.  BSS regions (memsz > filesz) are zeroed automatically.
 */

#include <elf/elf.h>
#include <mm/vmm.h>
#include <mm/pmm.h>
#include <kernel.h>

static int elf_valid(const elf64_ehdr_t *hdr, uint32_t size) {
    if (size < sizeof(elf64_ehdr_t))        { kprintf("  elf: file too small\n");          return 0; }
    if (hdr->e_ident[0] != ELF_MAG0 ||
        hdr->e_ident[1] != ELF_MAG1 ||
        hdr->e_ident[2] != ELF_MAG2 ||
        hdr->e_ident[3] != ELF_MAG3)       { kprintf("  elf: bad magic\n");               return 0; }
    if (hdr->e_ident[4] != ELF_CLASS64)    { kprintf("  elf: not 64-bit\n");              return 0; }
    if (hdr->e_ident[5] != ELF_DATA2LSB)   { kprintf("  elf: not little-endian\n");       return 0; }
    if (hdr->e_type     != ET_EXEC)         { kprintf("  elf: not an executable\n");       return 0; }
    if (hdr->e_machine  != EM_X86_64)       { kprintf("  elf: not x86_64\n");              return 0; }
    if (hdr->e_phoff    == 0 ||
        hdr->e_phnum    == 0)               { kprintf("  elf: no program headers\n");      return 0; }
    return 1;
}

/* Load all PT_LOAD segments into `pml4`; return the entry point or 0. */
uint64_t elf_load(const uint8_t *data, uint32_t size, uint64_t pml4) {
    const elf64_ehdr_t *hdr = (const elf64_ehdr_t *)data;
    if (!elf_valid(hdr, size)) return 0;

    /* ── Pass 1: find the virtual extent of all PT_LOAD segments ── */
    uint64_t vmin = ~(uint64_t)0, vmax = 0;
    for (uint16_t i = 0; i < hdr->e_phnum; i++) {
        const elf64_phdr_t *ph = (const elf64_phdr_t *)
            (data + hdr->e_phoff + (uint64_t)i * hdr->e_phentsize);
        if (ph->p_type != PT_LOAD || ph->p_memsz == 0) continue;
        if (ph->p_vaddr < vmin) vmin = ph->p_vaddr;
        if (ph->p_vaddr + ph->p_memsz > vmax) vmax = ph->p_vaddr + ph->p_memsz;
    }
    if (vmin == ~(uint64_t)0) return 0;

    uint64_t vbase  = vmin & ~(uint64_t)0xFFF;
    uint64_t npages = (vmax - vbase + 0xFFFULL) >> 12;

    /* ── Allocate and zero physical frames ── */
    void *frames = pmm_alloc_pages(npages);
    if (!frames) { kprintf("  elf: OOM\n"); return 0; }
    uint8_t *fb = (uint8_t *)PHYS_TO_VIRT(frames);
    for (uint64_t i = 0; i < npages * 4096ULL; i++) fb[i] = 0;

    /* ── Map pages into the user address space (U/S=1, R/W=1, P=1) ── */
    for (uint64_t i = 0; i < npages; i++) {
        uint64_t vaddr = vbase + i * 4096ULL;
        uint64_t phys  = (uint64_t)(uintptr_t)frames + i * 4096ULL;
        if (vmm_map_4k(pml4, vaddr, phys, VMM_USER_RW | VMM_USER_OWNED) < 0) {
            kprintf("  elf: page map failed\n");
            pmm_free_pages(frames, npages);
            return 0;
        }
    }

    /* ── Pass 2: copy file data into the physical frames ── */
    for (uint16_t i = 0; i < hdr->e_phnum; i++) {
        const elf64_phdr_t *ph = (const elf64_phdr_t *)
            (data + hdr->e_phoff + (uint64_t)i * hdr->e_phentsize);
        if (ph->p_type != PT_LOAD || ph->p_memsz == 0) continue;

        if (ph->p_offset + ph->p_filesz > (uint64_t)size) {
            kprintf("  elf: segment %u out of bounds\n", (unsigned)i);
            pmm_free_pages(frames, npages);
            return 0;
        }

        uint8_t       *dst = fb + (ph->p_vaddr - vbase);
        const uint8_t *src = data + ph->p_offset;
        for (uint64_t j = 0; j < ph->p_filesz; j++) dst[j] = src[j];
        /* BSS (memsz > filesz) is already zeroed from the alloc step above */

        kprintf("  elf: seg[%u] vaddr=0x%llx  filesz=%llu  memsz=%llu\n",
                (unsigned)i,
                (unsigned long long)ph->p_vaddr,
                (unsigned long long)ph->p_filesz,
                (unsigned long long)ph->p_memsz);
    }

    return hdr->e_entry;
}
