#pragma once
#include <drivers/driver.h>

/*
 * driver_manager.h — driver registry and lifecycle manager
 *
 * drvm_init_all()   initialises all built-in drivers declared via
 *                   DECLARE_DRIVER() and any previously registered external
 *                   drivers.
 *
 * drvm_register()   adds a driver to the registry and calls its init().
 *                   Used by kmod_load() for .driv modules.
 *
 * drvm_scan_initrd() scans initrd/drivers/ for *.driv ELF modules and
 *                   loads each one.  Call after VFS is ready.
 *
 * drvm_list()       prints all registered drivers and their status.
 *
 * drvm_find()       returns the ops struct for a named driver, or NULL.
 *
 * drvm_remove()     calls remove() on a driver and unregisters it.
 */

void drvm_init_all(void);
int  drvm_register(const driver_ops_t *ops);
void drvm_scan_initrd(void);
void drvm_list(void);
const driver_ops_t *drvm_find(const char *name);
int  drvm_remove(const char *name);
