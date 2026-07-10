/* ksymtab.c — kernel symbol export table for .driv module resolution
 *
 * Add a row here for every non-inline kernel function that loadable drivers
 * are allowed to call.  inb/outb/inw/outw are static-inline in kernel.h,
 * so drivers get them compiled directly into their own object — no entry
 * needed for those.
 */

#include <ksymtab.h>
#include <kernel.h>
#include <mm/heap.h>
#include <arch/idt.h>
#include <drivers/driver_manager.h>
#include <drivers/pit.h>
#include <fb/fb.h>
#include <vfs/vfs.h>
#include <vfs/vfs.h>
#include <mm/pmm.h>
#include <drivers/keyboard.h>
#include <net/netif.h>
#include <net/net.h>

/* Forward-declare kprintf / kputchar (defined in kprintf.c) */
void kputchar(char c);
int  kprintf(const char *fmt, ...);

static const ksym_t g_ksyms[] = {
    /* ── Kernel output ───────────────────────────────────────────────── */
    { "kprintf",           (uint64_t)(uintptr_t)kprintf           },
    { "kputchar",          (uint64_t)(uintptr_t)kputchar          },

    /* ── Kernel heap ─────────────────────────────────────────────────── */
    { "kmalloc",           (uint64_t)(uintptr_t)kmalloc           },
    { "kfree",             (uint64_t)(uintptr_t)kfree             },
    { "kcalloc",           (uint64_t)(uintptr_t)kcalloc           },
    { "krealloc",          (uint64_t)(uintptr_t)krealloc          },

    /* ── Physical memory ─────────────────────────────────────────────── */
    { "pmm_alloc_pages",   (uint64_t)(uintptr_t)pmm_alloc_pages   },
    { "pmm_free_pages",    (uint64_t)(uintptr_t)pmm_free_pages    },

    /* ── Keyboard ────────────────────────────────────────────────────── */
    { "kb_push",            (uint64_t)(uintptr_t)kb_push            },

    /* ── Interrupts / PIC ────────────────────────────────────────────── */
    { "idt_set_handler",   (uint64_t)(uintptr_t)idt_set_handler   },
    { "pic_eoi",           (uint64_t)(uintptr_t)pic_eoi           },
    { "pic_unmask",        (uint64_t)(uintptr_t)pic_unmask        },
    { "pic_mask",          (uint64_t)(uintptr_t)pic_mask          },

    /* ── Driver manager ──────────────────────────────────────────────── */
    { "drvm_register",     (uint64_t)(uintptr_t)drvm_register     },
    { "drvm_find",         (uint64_t)(uintptr_t)drvm_find         },

    /* ── Framebuffer ─────────────────────────────────────────────────── */
    { "fb_ready",          (uint64_t)(uintptr_t)fb_ready          },
    { "fb_width",          (uint64_t)(uintptr_t)fb_width          },
    { "fb_height",         (uint64_t)(uintptr_t)fb_height         },
    { "fb_pitch",          (uint64_t)(uintptr_t)fb_pitch          },
    { "fb_addr",           (uint64_t)(uintptr_t)fb_addr           },
    { "fb_put_pixel",      (uint64_t)(uintptr_t)fb_put_pixel      },
    { "fb_fill",           (uint64_t)(uintptr_t)fb_fill           },
    { "fb_fill_rect",      (uint64_t)(uintptr_t)fb_fill_rect      },
    { "fbcon_putchar",     (uint64_t)(uintptr_t)fbcon_putchar     },
    { "fb_draw_str",       (uint64_t)(uintptr_t)fb_draw_str      },
    { "fbcon_set_fg",      (uint64_t)(uintptr_t)fbcon_set_fg     },
    { "fbcon_set_colors",  (uint64_t)(uintptr_t)fbcon_set_colors },
    { "fbcon_set_viewport",(uint64_t)(uintptr_t)fbcon_set_viewport},

    /* ── PIT timer ───────────────────────────────────────────────────── */
    { "pit_set_hook2",     (uint64_t)(uintptr_t)pit_set_hook2     },

    /* ── VFS ─────────────────────────────────────────────────────────── */
    { "vfs_open",          (uint64_t)(uintptr_t)vfs_open          },
    { "vfs_read",          (uint64_t)(uintptr_t)vfs_read          },
    { "vfs_close",         (uint64_t)(uintptr_t)vfs_close         },
    { "vfs_stat",          (uint64_t)(uintptr_t)vfs_stat          },
    { "vfs_readdir",       (uint64_t)(uintptr_t)vfs_readdir       },
    { "vfs_creat",          (uint64_t)(uintptr_t)vfs_creat         },
    { "vfs_write",          (uint64_t)(uintptr_t)vfs_write         },
    { "vfs_seek",           (uint64_t)(uintptr_t)vfs_seek          },
    { "vfs_unlink",         (uint64_t)(uintptr_t)vfs_unlink        },

    /* ── Networking ──────────────────────────────────────────────────── */
    { "netif_register",     (uint64_t)(uintptr_t)netif_register    },
    { "net_rx",             (uint64_t)(uintptr_t)net_rx            },
    { "sock_init",          (uint64_t)(uintptr_t)sock_init         },
    { "arp_request",        (uint64_t)(uintptr_t)arp_request       },
    { "tcp_tick",           (uint64_t)(uintptr_t)tcp_tick          },
};

#define KSYM_COUNT  ((int)(sizeof(g_ksyms) / sizeof(g_ksyms[0])))

static int ks_streq(const char *a, const char *b) {
    while (*a && *b) if (*a++ != *b++) return 0;
    return *a == *b;
}

uint64_t ksymtab_lookup(const char *name) {
    for (int i = 0; i < KSYM_COUNT; i++) {
        if (ks_streq(g_ksyms[i].name, name)) return g_ksyms[i].addr;
    }
    return 0;
}

const char *ksymtab_reverse_lookup(uint64_t addr, uint64_t *offset) {
    const char *best_name = NULL;
    uint64_t best_addr = 0;

    for (int i = 0; i < KSYM_COUNT; i++) {
        if (g_ksyms[i].addr <= addr && g_ksyms[i].addr > best_addr) {
            best_addr = g_ksyms[i].addr;
            best_name = g_ksyms[i].name;
        }
    }

    if (best_name) {
        if (offset) *offset = addr - best_addr;
        return best_name;
    }

    return NULL;
}
