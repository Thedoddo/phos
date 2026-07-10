#pragma once
#include <stdint.h>

/*
 * ksymtab.h — kernel symbol export table for .driv module resolution
 *
 * ksymtab_lookup(name) searches the static kernel symbol table and returns
 * the virtual address of the named symbol, or 0 if not found.
 *
 * EXPORT_SYMBOL is reserved for future linker-section-based export;
 * symbols are currently registered by hand in kernel/drivers/ksymtab.c.
 */

typedef struct {
    const char *name;
    uint64_t    addr;
} ksym_t;

uint64_t ksymtab_lookup(const char *name);
const char *ksymtab_reverse_lookup(uint64_t addr, uint64_t *offset);
