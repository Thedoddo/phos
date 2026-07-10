#pragma once
#include <stdint.h>

/*
 * driver.h — phOS driver ABI
 *
 * Every driver (built-in or loadable .driv file) exposes a driver_ops_t
 * struct that the driver manager uses to probe, initialise, and tear down
 * the device.
 *
 * Built-in drivers register via the DECLARE_DRIVER() macro, which places a
 * pointer into the ".drivers" linker section so the manager can discover
 * them at boot without any manual bookkeeping.
 *
 * External / loadable drivers are ELF64 ET_REL objects stored in the initrd
 * under drivers/.  They MUST export a global symbol named `driver_entry` of
 * type `const driver_ops_t`.  The kmod loader resolves symbols against the
 * kernel's ksymtab and calls drvm_register() automatically.
 *
 * Usage (built-in):
 *
 *   #include <drivers/driver.h>
 *
 *   static int my_init(void)   { ... return 0; }
 *   static void my_remove(void){ ... }
 *
 *   static const driver_ops_t my_ops = {
 *       .name   = "mydrv",
 *       .desc   = "My device driver",
 *       .init   = my_init,
 *       .remove = my_remove,
 *   };
 *   DECLARE_DRIVER(my_ops);
 */

typedef struct {
    const char *name;      /* short identifier, e.g. "keyboard"         */
    const char *desc;      /* human description                          */
    int       (*init)(void);     /* required — return 0 on success      */
    void      (*remove)(void);   /* optional — may be NULL               */
} driver_ops_t;

/*
 * DECLARE_DRIVER(ops)
 *
 * Places a pointer to `ops` in the ".drivers" ELF section.  The driver
 * manager iterates __drivers_start...__drivers_end at boot to find all
 * registered built-in drivers.
 *
 * The macro generates a unique symbol name using __COUNTER__ so multiple
 * DECLARE_DRIVER() calls in the same translation unit don't collide.
 */
#define DECLARE_DRIVER(ops) \
    static const driver_ops_t * const __drv_ptr_##ops \
        __attribute__((section(".drivers"), used)) = &(ops)
