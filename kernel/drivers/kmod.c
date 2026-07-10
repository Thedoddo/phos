/* kmod.c — phOS loadable kernel module loader (.driv files)
 *
 * .driv files are ELF64 ET_REL objects (compiled with -c, no linking).
 * They must export one global symbol: `driver_entry` of type driver_ops_t.
 *
 * Loading steps:
 *  1. Read file from VFS into a temporary buffer.
 *  2. Validate the ELF header (ET_REL, x86-64, little-endian).
 *  3. Allocate kernel heap memory for every SHF_ALLOC section.
 *  4. Copy (or zero-fill) section data into the allocated buffers.
 *  5. Process all SHT_RELA sections, resolving symbols:
 *       - Local/section symbols → section_base[shndx] + st_value
 *       - Undefined globals     → ksymtab_lookup(name)
 *     and patch the six standard x86-64 relocation types.
 *  6. Find the `driver_entry` symbol, extract its resolved address.
 *  7. Call drvm_register() with that address.
 *
 * Limitations:
 *  - Only RELA relocations are supported (Clang always emits RELA for x86-64).
 *  - The module code must fit within ±2 GB of the kernel heap
 *    (required for PC32/PLT32 — true for a small OS with <256 MB RAM).
 *  - No unloading: once loaded, a module's memory is never freed.
 */

#include <drivers/kmod.h>
#include <drivers/driver.h>
#include <drivers/driver_manager.h>
#include <ksymtab.h>
#include <elf/elf.h>
#include <vfs/vfs.h>
#include <mm/heap.h>
#include <mm/pmm.h>
#include <kernel.h>

/* Maximum size of a single .driv file */
#define KMOD_MAX_SIZE   (256 * 1024)   /* 256 KB */
/* Maximum number of sections in a .driv */
#define KMOD_MAX_SECTS  64

/* ── Internal helpers ────────────────────────────────────────────────────── */

static int km_streq(const char *a, const char *b) {
    while (*a && *b) if (*a++ != *b++) return 0;
    return *a == *b;
}

/* Read entire VFS file into a kmalloc'd buffer.  Returns size or <0 on error. */
static int read_file(const char *path, uint8_t **out) {
    vfs_stat_t st;
    if (vfs_stat(path, &st) < 0 || st.type != VFS_FILE) return -1;

    uint32_t sz = st.size;
    if (sz == 0 || sz > KMOD_MAX_SIZE) {
        kprintf("  kmod: %s: size %u out of range\n", path, (unsigned)sz);
        return -2;
    }

    uint8_t *buf = (uint8_t *)kmalloc(sz);
    if (!buf) { kprintf("  kmod: OOM reading %s\n", path); return -3; }

    int fd = vfs_open(path);
    if (fd < 0) { kfree(buf); return -4; }

    uint32_t got = 0;
    int n;
    while ((n = vfs_read(fd, buf + got, sz - got)) > 0) got += (uint32_t)n;
    vfs_close(fd);

    *out = buf;
    return (int)got;
}

/* ── Main loader ─────────────────────────────────────────────────────────── */

int kmod_load(const char *path) {
    uint8_t *data = (uint8_t *)0;
    int      fsize = read_file(path, &data);
    if (fsize < 0) { kprintf("  kmod: cannot read %s\n", path); return -1; }

    /* ── Validate ELF header ──────────────────────────────────────────── */
    if ((uint32_t)fsize < sizeof(elf64_ehdr_t)) goto bad_elf;
    const elf64_ehdr_t *hdr = (const elf64_ehdr_t *)data;
    if (hdr->e_ident[0] != ELF_MAG0 || hdr->e_ident[1] != ELF_MAG1 ||
        hdr->e_ident[2] != ELF_MAG2 || hdr->e_ident[3] != ELF_MAG3) goto bad_elf;
    if (hdr->e_ident[4] != ELF_CLASS64)  goto bad_elf;
    if (hdr->e_ident[5] != ELF_DATA2LSB) goto bad_elf;
    if (hdr->e_type    != ET_REL)         goto bad_elf;
    if (hdr->e_machine != EM_X86_64)      goto bad_elf;
    if (hdr->e_shoff   == 0 || hdr->e_shnum == 0) goto bad_elf;
    if (hdr->e_shnum > KMOD_MAX_SECTS) {
        kprintf("  kmod: too many sections (%u)\n", hdr->e_shnum); goto fail;
    }

    /* ── Section header table ─────────────────────────────────────────── */
    const elf64_shdr_t *shdrs =
        (const elf64_shdr_t *)(data + hdr->e_shoff);
    uint16_t nsect = hdr->e_shnum;

    /* section_bases[i] = pointer to section i's data in kernel memory */
    uint8_t *sect_mem[KMOD_MAX_SECTS];
    for (int i = 0; i < KMOD_MAX_SECTS; i++) sect_mem[i] = (uint8_t *)0;

    /* ── Pass 1: allocate + populate SHF_ALLOC sections ──────────────── */
    for (uint16_t i = 0; i < nsect; i++) {
        const elf64_shdr_t *sh = &shdrs[i];
        if (!(sh->sh_flags & SHF_ALLOC)) continue;
        if (sh->sh_size == 0) continue;

        uint8_t *mem = (uint8_t *)kmalloc((uint32_t)sh->sh_size);
        if (!mem) {
            kprintf("  kmod: OOM for section %u\n", (unsigned)i);
            goto free_sects;
        }
        sect_mem[i] = mem;

        if (sh->sh_type == SHT_NOBITS) {
            /* BSS — zero fill */
            for (uint64_t j = 0; j < sh->sh_size; j++) mem[j] = 0;
        } else {
            /* Copy from file */
            const uint8_t *src = data + sh->sh_offset;
            for (uint64_t j = 0; j < sh->sh_size; j++) mem[j] = src[j];
        }
    }

    /* ── Pass 2: apply RELA relocations ──────────────────────────────── */
    for (uint16_t si = 0; si < nsect; si++) {
        const elf64_shdr_t *rsh = &shdrs[si];
        if (rsh->sh_type != SHT_RELA) continue;

        /* Target section (sh_info) and symbol table section (sh_link) */
        uint32_t tgt_si  = rsh->sh_info;
        uint32_t sym_si  = rsh->sh_link;

        if (tgt_si >= nsect || sym_si >= nsect) continue;
        if (!sect_mem[tgt_si]) continue;   /* non-alloc target — skip */

        const elf64_shdr_t *sym_sh  = &shdrs[sym_si];
        const elf64_shdr_t *str_sh  = &shdrs[sym_sh->sh_link];
        const elf64_sym_t  *symtab  = (const elf64_sym_t  *)(data + sym_sh->sh_offset);
        const char         *strtab  = (const char          *)(data + str_sh->sh_offset);
        const elf64_rela_t *relas   = (const elf64_rela_t  *)(data + rsh->sh_offset);
        uint32_t            nrela   = (uint32_t)(rsh->sh_size / sizeof(elf64_rela_t));

        for (uint32_t ri = 0; ri < nrela; ri++) {
            const elf64_rela_t *r    = &relas[ri];
            uint32_t            rsym = ELF64_R_SYM(r->r_info);
            uint32_t            rtyp = ELF64_R_TYPE(r->r_info);

            /* Resolve symbol value S */
            uint64_t S = 0;
            if (rsym != 0) {
                const elf64_sym_t *sym = &symtab[rsym];

                if (sym->st_shndx == SHN_UNDEF) {
                    /* External symbol — look up in ksymtab */
                    const char *sname = strtab + sym->st_name;
                    S = ksymtab_lookup(sname);
                    if (S == 0) {
                        kprintf("  kmod: undefined symbol: %s\n", sname);
                        goto free_sects;
                    }
                } else if (sym->st_shndx == SHN_ABS) {
                    S = sym->st_value;
                } else if (ELF64_ST_TYPE(sym->st_info) == STT_SECTION) {
                    /* Section symbol — value is 0, section base is in sect_mem */
                    uint16_t si2 = (uint16_t)sym->st_shndx;
                    if (!sect_mem[si2]) { S = 0; }
                    else { S = (uint64_t)(uintptr_t)sect_mem[si2]; }
                } else {
                    /* Local or global defined symbol */
                    uint16_t si2 = (uint16_t)sym->st_shndx;
                    if (!sect_mem[si2]) { S = sym->st_value; }
                    else { S = (uint64_t)(uintptr_t)sect_mem[si2] + sym->st_value; }
                }
            }

            uint64_t A = (uint64_t)(int64_t)r->r_addend;
            uint8_t *P = sect_mem[tgt_si] + r->r_offset;
            uint64_t Pv = (uint64_t)(uintptr_t)P;

            switch (rtyp) {
            case R_X86_64_NONE:
                break;
            case R_X86_64_64:
                *(uint64_t *)P = S + A;
                break;
            case R_X86_64_PC32:
            case R_X86_64_PLT32: {
                int64_t val = (int64_t)(S + A - Pv);
                if (val < -0x80000000LL || val > 0x7FFFFFFFLL) {
                    kprintf("  kmod: PC32 overflow in %s\n", path);
                    goto free_sects;
                }
                *(int32_t *)P = (int32_t)val;
                break;
            }
            case R_X86_64_32:
                *(uint32_t *)P = (uint32_t)(S + A);
                break;
            case R_X86_64_32S:
                *(int32_t *)P = (int32_t)(S + A);
                break;
            default:
                kprintf("  kmod: unsupported reloc type %u\n", (unsigned)rtyp);
                goto free_sects;
            }
        }
    }

    /* ── Pass 3: find `driver_entry` symbol ──────────────────────────── */
    {
        /* Locate the symbol table section */
        const elf64_shdr_t *sym_sh  = (const elf64_shdr_t *)0;
        const char         *strtab  = (const char *)0;

        for (uint16_t i = 0; i < nsect; i++) {
            if (shdrs[i].sh_type == SHT_SYMTAB) {
                sym_sh = &shdrs[i];
                strtab = (const char *)(data + shdrs[sym_sh->sh_link].sh_offset);
                break;
            }
        }

        if (!sym_sh) {
            kprintf("  kmod: %s: no symbol table\n", path);
            goto free_sects;
        }

        const elf64_sym_t *syms = (const elf64_sym_t *)(data + sym_sh->sh_offset);
        uint32_t           nsym = (uint32_t)(sym_sh->sh_size / sizeof(elf64_sym_t));
        const driver_ops_t *entry = (const driver_ops_t *)0;

        for (uint32_t i = 0; i < nsym; i++) {
            if (syms[i].st_shndx == SHN_UNDEF) continue;
            if (syms[i].st_shndx == SHN_ABS)   continue;
            const char *name = strtab + syms[i].st_name;
            if (!km_streq(name, "driver_entry")) continue;

            uint16_t si2 = (uint16_t)syms[i].st_shndx;
            if (!sect_mem[si2]) continue;
            entry = (const driver_ops_t *)
                    (sect_mem[si2] + syms[i].st_value);
            break;
        }

        if (!entry) {
            kprintf("  kmod: %s: missing driver_entry symbol\n", path);
            goto free_sects;
        }

        kfree(data);

        /* Hand off to driver manager — it calls init() and logs the result */
        int r = drvm_register(entry);
        return r;
    }

bad_elf:
    kprintf("  kmod: %s: not a valid ELF64 ET_REL for x86-64\n", path);
    goto fail;

free_sects:
    for (int i = 0; i < KMOD_MAX_SECTS; i++) {
        if (sect_mem[i]) kfree(sect_mem[i]);
    }
fail:
    if (data) kfree(data);
    return -1;
}
