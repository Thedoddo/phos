#pragma once
#include <kernel.h>

/* ELF64 identification bytes */
#define ELF_MAG0     0x7F
#define ELF_MAG1     'E'
#define ELF_MAG2     'L'
#define ELF_MAG3     'F'
#define ELF_CLASS64  2    /* 64-bit */
#define ELF_DATA2LSB 1    /* little-endian */

/* e_type */
#define ET_REL   1   /* relocatable object (.o / .driv) */
#define ET_EXEC  2

/* e_machine */
#define EM_X86_64 62

/* p_type */
#define PT_LOAD  1

/* p_flags */
#define PF_X 0x1
#define PF_W 0x2
#define PF_R 0x4

typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;       /* entry point virtual address */
    uint64_t e_phoff;       /* program header table offset */
    uint64_t e_shoff;       /* section header table offset */
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} __attribute__((packed)) elf64_ehdr_t;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;   /* offset in file */
    uint64_t p_vaddr;    /* virtual address to load at */
    uint64_t p_paddr;    /* physical address (unused for us) */
    uint64_t p_filesz;   /* bytes in file */
    uint64_t p_memsz;    /* bytes in memory (>= p_filesz, rest is BSS) */
    uint64_t p_align;
} __attribute__((packed)) elf64_phdr_t;

/* Load all PT_LOAD segments into `pml4` (a user-process page table created
 * by vmm_create).  Physical frames are allocated from the PMM and mapped at
 * the virtual addresses specified in the ELF program headers.
 * Returns the entry point virtual address, or 0 on error. */
uint64_t elf_load(const uint8_t *data, uint32_t size, uint64_t pml4);

/* ── ELF64 section-header, symbol, and relocation types (for kmod) ───────── */

/* sh_type */
#define SHT_NULL     0
#define SHT_PROGBITS 1
#define SHT_SYMTAB   2
#define SHT_STRTAB   3
#define SHT_RELA     4
#define SHT_NOBITS   8   /* BSS */

/* sh_flags */
#define SHF_WRITE      0x1
#define SHF_ALLOC      0x2
#define SHF_EXECINSTR  0x4

/* Special section indices */
#define SHN_UNDEF  0
#define SHN_ABS    0xFFF1u

typedef struct {
    uint32_t sh_name;       /* offset into shstrtab */
    uint32_t sh_type;
    uint64_t sh_flags;
    uint64_t sh_addr;
    uint64_t sh_offset;     /* offset in file */
    uint64_t sh_size;
    uint32_t sh_link;       /* e.g. symtab→strtab index */
    uint32_t sh_info;       /* e.g. rela→target section index */
    uint64_t sh_addralign;
    uint64_t sh_entsize;
} __attribute__((packed)) elf64_shdr_t;

/* ELF64 symbol table entry */
#define ELF64_ST_BIND(i)  ((i) >> 4)
#define ELF64_ST_TYPE(i)  ((i) & 0xF)
#define STB_LOCAL   0
#define STB_GLOBAL  1
#define STT_SECTION 3

typedef struct {
    uint32_t st_name;    /* offset in strtab */
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;   /* section index or SHN_UNDEF / SHN_ABS */
    uint64_t st_value;   /* offset within section (for STT_SECTION or local) */
    uint64_t st_size;
} __attribute__((packed)) elf64_sym_t;

/* ELF64 RELA entry */
#define ELF64_R_SYM(i)   ((uint32_t)((i) >> 32))
#define ELF64_R_TYPE(i)  ((uint32_t)((i) & 0xFFFFFFFF))

typedef struct {
    uint64_t r_offset;  /* offset in target section */
    uint64_t r_info;    /* symbol index + type */
    int64_t  r_addend;
} __attribute__((packed)) elf64_rela_t;

/* x86-64 relocation types */
#define R_X86_64_NONE   0
#define R_X86_64_64     1   /* S + A */
#define R_X86_64_PC32   2   /* S + A - P */
#define R_X86_64_PLT32  4   /* S + A - P (treat same as PC32 in kernel) */
#define R_X86_64_32     10  /* (S + A) zero-extended to 32 bits */
#define R_X86_64_32S    11  /* (S + A) sign-extended to 32 bits */
