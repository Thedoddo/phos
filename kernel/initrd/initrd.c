/* initrd.c — flat in-memory ramdisk parser */

#include <initrd/initrd.h>
#include <kernel.h>

static int g_count = -1;

static const initrd_hdr_t *hdr_next(const initrd_hdr_t *h) {
    return (const initrd_hdr_t *)
        ((const uint8_t *)h + sizeof(initrd_hdr_t) + h->size);
}

static int nameq(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return (*a == '\0') && (*b == '\0');
}

void initrd_init(void) {
    int n = 0;
    const initrd_hdr_t *h = (const initrd_hdr_t *)_initrd_data;
    while (h->name[0]) { n++; h = hdr_next(h); }
    g_count = n;
}

int initrd_count(void) { return g_count; }

void initrd_each(initrd_each_fn fn, void *ctx) {
    const initrd_hdr_t *h = (const initrd_hdr_t *)_initrd_data;
    while (h->name[0]) {
        fn(h->name, h->type, h->size,
           (const uint8_t *)h + sizeof(initrd_hdr_t), ctx);
        h = hdr_next(h);
    }
}

const uint8_t *initrd_open(const char *name, uint32_t *size_out) {
    const initrd_hdr_t *h = (const initrd_hdr_t *)_initrd_data;
    while (h->name[0]) {
        if (h->type == INITRD_TYPE_FILE && nameq(name, h->name)) {
            if (size_out) *size_out = h->size;
            return (const uint8_t *)h + sizeof(initrd_hdr_t);
        }
        h = hdr_next(h);
    }
    return NULL;
}
