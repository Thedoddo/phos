/* driver_manager.c — phOS driver registry and lifecycle manager */

#include <drivers/driver.h>
#include <drivers/driver_manager.h>
#include <drivers/kmod.h>
#include <vfs/vfs.h>
#include <kernel.h>

/* ── Built-in driver section (populated by DECLARE_DRIVER macro) ─────────── */

extern const driver_ops_t *__drivers_start;
extern const driver_ops_t *__drivers_end;

/* ── Dynamic registry (built-ins + .driv modules) ────────────────────────── */

#define DRVM_MAX  64

typedef struct {
    const driver_ops_t *ops;
    int                 state;  /* 0=registered, 1=loaded OK, -1=failed */
} drv_entry_t;

static drv_entry_t g_drv[DRVM_MAX];
static int         g_ndrv = 0;

/* ── Internal helpers ────────────────────────────────────────────────────── */

static int str_eq(const char *a, const char *b) {
    while (*a && *b) if (*a++ != *b++) return 0;
    return *a == *b;
}

/* Register without calling init — used internally and by kmod */
static int drvm_add(const driver_ops_t *ops) {
    if (g_ndrv >= DRVM_MAX) {
        kprintf("[DRVM] registry full, cannot add %s\n", ops->name);
        return -1;
    }
    /* Reject duplicates */
    for (int i = 0; i < g_ndrv; i++) {
        if (str_eq(g_drv[i].ops->name, ops->name)) {
            kprintf("[DRVM] duplicate driver: %s\n", ops->name);
            return -1;
        }
    }
    g_drv[g_ndrv].ops   = ops;
    g_drv[g_ndrv].state = 0;
    g_ndrv++;
    return 0;
}

/* ── Public API ──────────────────────────────────────────────────────────── */

/*
 * drvm_init_all — initialise all built-in drivers listed in the .drivers
 * linker section (i.e. those declared with DECLARE_DRIVER).
 */
void drvm_init_all(void) {
    const driver_ops_t **p   = (const driver_ops_t **)&__drivers_start;
    const driver_ops_t **end = (const driver_ops_t **)&__drivers_end;

    for (; p < end; p++) {
        const driver_ops_t *ops = *p;
        kprintf("[DRV] %s: %s ... ", ops->name, ops->desc ? ops->desc : "");

        if (drvm_add(ops) < 0) continue;   /* duplicate or full */

        int idx = g_ndrv - 1;
        int r   = ops->init();
        if (r == 0) {
            g_drv[idx].state = 1;
            kprintf("OK\n");
        } else {
            g_drv[idx].state = -1;
            kprintf("FAIL (%d)\n", r);
        }
    }
}

/*
 * drvm_register — register and initialise a driver.
 * Called by kmod_load() after successfully loading a .driv module.
 */
int drvm_register(const driver_ops_t *ops) {
    if (!ops || !ops->name || !ops->init) return -1;

    if (drvm_add(ops) < 0) return -1;

    int idx = g_ndrv - 1;
    int r   = ops->init();
    if (r == 0) {
        g_drv[idx].state = 1;
        kprintf("[DRV] %s: %s ... OK\n", ops->name, ops->desc ? ops->desc : "");
    } else {
        g_drv[idx].state = -1;
        kprintf("[DRV] %s: init FAIL (%d)\n", ops->name, r);
    }
    return r;
}

/*
 * drvm_scan_initrd — scan the VFS path "drivers/" for *.driv files and
 * load each one with kmod_load().  Call after vfs_init() / initrd_mount().
 */
static void scan_cb(const char *name, vfs_node_type_t type,
                    uint32_t size, void *ctx) {
    (void)size; (void)ctx;
    if (type != VFS_FILE) return;

    int len = 0;
    while (name[len]) len++;
    if (len < 6) return;
    if (name[len-5] != '.' || name[len-4] != 'd' ||
        name[len-3] != 'r' || name[len-2] != 'i' ||
        name[len-1] != 'v') return;

    char path[128];
    int pi = 0;
    const char *pfx = "drivers/";
    while (*pfx) path[pi++] = *pfx++;
    for (int ni = 0; ni < len && pi < 126; ni++) path[pi++] = name[ni];
    path[pi] = '\0';

    kprintf("[DRVM] loading module %s\n", path);
    kmod_load(path);
}

void drvm_scan_initrd(void) {
    /* silently skip if no drivers/ directory in initrd */
    vfs_readdir("drivers", scan_cb, (void *)0);
}

/*
 * drvm_list — print the driver registry table.
 */
void drvm_list(void) {
    if (g_ndrv == 0) {
        kprintf("  (no drivers registered)\n");
        return;
    }
    kprintf("  %-12s  %-6s  %s\n", "NAME", "STATE", "DESCRIPTION");
    kprintf("  %-12s  %-6s  %s\n", "------------", "------", "-----------");
    for (int i = 0; i < g_ndrv; i++) {
        const char *st = g_drv[i].state  == 1  ? "loaded"
                       : g_drv[i].state  == -1 ? "fail"
                       :                          "reg'd";
        kprintf("  %-12s  %-6s  %s\n",
                g_drv[i].ops->name,
                st,
                g_drv[i].ops->desc ? g_drv[i].ops->desc : "");
    }
}

/*
 * drvm_find — look up a driver by name.
 */
const driver_ops_t *drvm_find(const char *name) {
    for (int i = 0; i < g_ndrv; i++) {
        if (str_eq(g_drv[i].ops->name, name)) return g_drv[i].ops;
    }
    return (const driver_ops_t *)0;
}

/*
 * drvm_remove — call remove() on a driver and mark it unloaded.
 */
int drvm_remove(const char *name) {
    for (int i = 0; i < g_ndrv; i++) {
        if (!str_eq(g_drv[i].ops->name, name)) continue;
        if (g_drv[i].state != 1) return -1;
        if (g_drv[i].ops->remove) g_drv[i].ops->remove();
        g_drv[i].state = 0;
        return 0;
    }
    return -1;   /* not found */
}
