/* initrd_backend.c — VFS backend backed by the built-in ramdisk */

#include <vfs/vfs.h>
#include <initrd/initrd.h>
#include <kernel.h>

/* ── String helpers ──────────────────────────────────────────────────────── */

static uint32_t slen(const char *s) {
    uint32_t n = 0; while (s[n]) n++; return n;
}

static int startswith(const char *s, const char *pfx) {
    while (*pfx) if (*s++ != *pfx++) return 0; return 1;
}

static int has_slash(const char *s) {
    while (*s) if (*s++ == '/') return 1; return 0;
}

static int nameq(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return (*a == '\0') && (*b == '\0');
}

static void scopy(char *dst, const char *src, uint32_t n) {
    uint32_t i = 0;
    while (i < n - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

/* ── Open-file table ─────────────────────────────────────────────────────── */

#define INITRD_MAX_OPEN 8

typedef struct {
    const uint8_t *data;
    uint32_t       size;
    int            used;
} initrd_ofe_t;

static initrd_ofe_t g_open[INITRD_MAX_OPEN];

/* ── Backend ops ─────────────────────────────────────────────────────────── */

static int ib_open(const char *path) {
    const initrd_hdr_t *h = (const initrd_hdr_t *)_initrd_data;
    while (h->name[0]) {
        if (h->type == INITRD_TYPE_FILE && nameq(h->name, path)) {
            for (int i = 0; i < INITRD_MAX_OPEN; i++) {
                if (!g_open[i].used) {
                    g_open[i].data = (const uint8_t *)h + sizeof(initrd_hdr_t);
                    g_open[i].size = h->size;
                    g_open[i].used = 1;
                    return i;
                }
            }
            return -1;  /* no free open slots */
        }
        h = (const initrd_hdr_t *)
            ((const uint8_t *)h + sizeof(initrd_hdr_t) + h->size);
    }
    return -1;  /* not found */
}

static int ib_read(int bfd, void *buf, uint32_t len, uint32_t offset) {
    if (bfd < 0 || bfd >= INITRD_MAX_OPEN || !g_open[bfd].used) return -1;
    if (offset >= g_open[bfd].size) return 0;
    uint32_t avail = g_open[bfd].size - offset;
    uint32_t n = (len < avail) ? len : avail;
    const uint8_t *src = g_open[bfd].data + offset;
    uint8_t *dst = (uint8_t *)buf;
    for (uint32_t i = 0; i < n; i++) dst[i] = src[i];
    return (int)n;
}

static void ib_close(int bfd) {
    if (bfd >= 0 && bfd < INITRD_MAX_OPEN) g_open[bfd].used = 0;
}

static int ib_stat(const char *path, vfs_stat_t *out) {
    /* Special-case: root path "" */
    if (*path == '\0') {
        out->path[0] = '\0';
        out->type    = VFS_DIR;
        out->size    = 0;
        return 0;
    }
    const initrd_hdr_t *h = (const initrd_hdr_t *)_initrd_data;
    while (h->name[0]) {
        if (nameq(h->name, path)) {
            scopy(out->path, h->name, VFS_PATH_MAX);
            out->type = (h->type == INITRD_TYPE_DIR) ? VFS_DIR : VFS_FILE;
            out->size = h->size;
            return 0;
        }
        h = (const initrd_hdr_t *)
            ((const uint8_t *)h + sizeof(initrd_hdr_t) + h->size);
    }
    return -1;
}

/* Context threaded through initrd_each for readdir */
typedef struct {
    const char     *dir;
    uint32_t        dlen;
    vfs_readdir_fn  fn;
    void           *ctx;
} rd_ctx_t;

static void rd_cb(const char *name, uint8_t type, uint32_t size,
                  const uint8_t *data, void *ud) {
    (void)data;
    rd_ctx_t *rc = (rd_ctx_t *)ud;
    if (rc->dlen == 0) {
        /* Root listing: emit entries with no '/' in name */
        if (!has_slash(name))
            rc->fn(name, (vfs_node_type_t)type, size, rc->ctx);
    } else {
        /* Subdir listing: emit entries under "dir/" with no further '/' */
        if (!startswith(name, rc->dir)) return;
        if (name[rc->dlen] != '/') return;
        const char *rest = name + rc->dlen + 1;
        if (*rest == '\0') return;
        if (!has_slash(rest))
            rc->fn(rest, (vfs_node_type_t)type, size, rc->ctx);
    }
}

static int ib_readdir(const char *path, vfs_readdir_fn fn, void *ctx) {
    /* Validate non-root path is a known directory */
    if (*path != '\0') {
        const initrd_hdr_t *h = (const initrd_hdr_t *)_initrd_data;
        int found = 0;
        while (h->name[0]) {
            if (h->type == INITRD_TYPE_DIR && nameq(h->name, path)) {
                found = 1; break;
            }
            h = (const initrd_hdr_t *)
                ((const uint8_t *)h + sizeof(initrd_hdr_t) + h->size);
        }
        if (!found) return -1;
    }
    rd_ctx_t rc = { path, slen(path), fn, ctx };
    initrd_each(rd_cb, &rc);
    return 0;
}

/* ── Mount ───────────────────────────────────────────────────────────────── */

static const vfs_ops_t g_initrd_ops = {
    .open    = ib_open,
    .read    = ib_read,
    .close   = ib_close,
    .stat    = ib_stat,
    .readdir = ib_readdir,
};

void initrd_mount(void) {
    vfs_mount("", &g_initrd_ops);
}
