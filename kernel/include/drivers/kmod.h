#pragma once

/*
 * kmod.h — loadable kernel module (.driv) loader
 *
 * kmod_load() reads a .driv file from the VFS, loads the ELF64 ET_REL
 * object into kernel memory, resolves undefined symbols against the kernel
 * symbol table (ksymtab), applies x86-64 relocations, finds the global
 * `driver_entry` symbol, and calls drvm_register() with it.
 *
 * Returns 0 on success, negative errno-like value on error.
 *
 * The .driv source file must export exactly one global symbol:
 *
 *   const driver_ops_t driver_entry = { ... };
 */

int kmod_load(const char *path);
