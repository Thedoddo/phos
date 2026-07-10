/* vfs.c — Virtual File System core: mount table and open-file table */

#include <vfs/vfs.h>
#include <kernel.h>

/* ── Mount table ─────────────────────────────────────────────────────────── */

typedef struct {
    char             prefix[VFS_PATH_MAX];
    const vfs_ops_t *ops;
    int              used;
} mount_t;

static mount_t g_mounts[VFS_MAX_MOUNTS];

/* ── Open-file table ─────────────────────────────────────────────────────── */

typedef struct {
    const vfs_ops_t *ops;
    int              bfd;     /* backend-specific file descriptor */
    uint32_t         offset;  /* current read position            */
    int              used;
} vfs_fd_t;

static vfs_fd_t g_fds[VFS_MAX_FD];

/* ── Helpers ─────────────────────────────────────────────────────────────── */


static const vfs_ops_t *find_ops(const char *path) {
    const vfs_ops_t *best = 0;
    int best_len = -1;
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (!g_mounts[i].used) continue;
        const char *p = g_mounts[i].prefix, *s = path;
        int len = 0;
        while (*p && *s == *p) { p++; s++; len++; }
        if (*p == '\0' && len > best_len) {   /* longest matching prefix wins */
            best_len = len;
            best = g_mounts[i].ops;
        }
    }
    return best;
}

/* ── Public API ──────────────────────────────────────────────────────────── */

void vfs_init(void) {
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) g_mounts[i].used = 0;
    for (int i = 0; i < VFS_MAX_FD;     i++) g_fds[i].used    = 0;
}

void vfs_mount(const char *prefix, const vfs_ops_t *ops) {
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (!g_mounts[i].used) {
            int j = 0;
            while (prefix[j] && j < VFS_PATH_MAX - 1) {
                g_mounts[i].prefix[j] = prefix[j];
                j++;
            }
            g_mounts[i].prefix[j] = '\0';
            g_mounts[i].ops  = ops;
            g_mounts[i].used = 1;
            return;
        }
    }
}

int vfs_open(const char *path) {
    const vfs_ops_t *ops = find_ops(path);
    if (!ops || !ops->open) return -1;
    int bfd = ops->open(path);
    if (bfd < 0) return -1;
    for (int i = 0; i < VFS_MAX_FD; i++) {
        if (!g_fds[i].used) {
            g_fds[i].ops    = ops;
            g_fds[i].bfd    = bfd;
            g_fds[i].offset = 0;
            g_fds[i].used   = 1;
            return i;
        }
    }
    ops->close(bfd);  /* no free slots; release the backend fd */
    return -1;
}

int vfs_read(int fd, void *buf, uint32_t len) {
    if (fd < 0 || fd >= VFS_MAX_FD || !g_fds[fd].used) return -1;
    vfs_fd_t *e = &g_fds[fd];
    int r = e->ops->read(e->bfd, buf, len, e->offset);
    if (r > 0) e->offset += (uint32_t)r;
    return r;
}

void vfs_close(int fd) {
    if (fd < 0 || fd >= VFS_MAX_FD || !g_fds[fd].used) return;
    g_fds[fd].ops->close(g_fds[fd].bfd);
    g_fds[fd].used = 0;
}

int vfs_stat(const char *path, vfs_stat_t *out) {
    const vfs_ops_t *ops = find_ops(path);
    if (!ops || !ops->stat) return -1;
    return ops->stat(path, out);
}

int vfs_readdir(const char *path, vfs_readdir_fn fn, void *ctx) {
    const vfs_ops_t *ops = find_ops(path);
    if (!ops || !ops->readdir) return -1;
    return ops->readdir(path, fn, ctx);
}

int vfs_creat(const char *path) {
    const vfs_ops_t *ops = find_ops(path);
    if (!ops || !ops->creat) return -1;
    int bfd = ops->creat(path);
    if (bfd < 0) return -1;
    for (int i = 0; i < VFS_MAX_FD; i++) {
        if (!g_fds[i].used) {
            g_fds[i].ops    = ops;
            g_fds[i].bfd    = bfd;
            g_fds[i].offset = 0;
            g_fds[i].used   = 1;
            return i;
        }
    }
    ops->close(bfd);
    return -1;
}

int vfs_write(int fd, const void *buf, uint32_t len) {
    if (fd < 0 || fd >= VFS_MAX_FD || !g_fds[fd].used) return -1;
    vfs_fd_t *e = &g_fds[fd];
    if (!e->ops->write) return -1;
    int r = e->ops->write(e->bfd, buf, len, e->offset);
    if (r > 0) e->offset += (uint32_t)r;
    return r;
}

int vfs_unlink(const char *path) {
    const vfs_ops_t *ops = find_ops(path);
    if (!ops || !ops->unlink) return -1;
    return ops->unlink(path);
}

int vfs_seek(int fd, uint32_t pos) {
    if (fd < 0 || fd >= VFS_MAX_FD || !g_fds[fd].used) return -1;
    g_fds[fd].offset = pos;
    return 0;
}

int vfs_mkdir(const char *path) {
    const vfs_ops_t *ops = find_ops(path);
    if (!ops || !ops->mkdir) return -1;
    return ops->mkdir(path);
}

int vfs_rmdir(const char *path) {
    const vfs_ops_t *ops = find_ops(path);
    if (!ops || !ops->rmdir) return -1;
    return ops->rmdir(path);
}
