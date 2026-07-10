/* sample_drv.c — phOS sample loadable driver
 *
 * This file lives in drivers/ and is compiled into a .driv ELF module by
 * build.ps1.  Load it at runtime with:
 *
 *   modprobe sample
 *
 * It demonstrates:
 *  - The driver_ops_t interface
 *  - Calling exported kernel functions (kprintf)
 *  - Using inline port I/O from kernel.h (inb/outb — no ksymtab needed)
 */

#include <drivers/driver.h>
#include <kernel.h>

static int sample_init(void) {
    kprintf("[SAMPLE] loadable driver initialised OK\n");
    return 0;
}

static void sample_remove(void) {
    kprintf("[SAMPLE] driver removed\n");
}

/* The kmod loader looks for this exact symbol name. */
const driver_ops_t driver_entry = {
    .name   = "sample",
    .desc   = "Sample loadable .driv driver",
    .init   = sample_init,
    .remove = sample_remove,
};
