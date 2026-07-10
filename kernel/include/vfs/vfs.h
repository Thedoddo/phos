#pragma once
#include <kernel.h>

#define VFS_MAX_MOUNTS  4
#define VFS_MAX_FD      16
#define VFS_PATH_MAX    128

typedef enum { VFS_FILE = 0, VFS_DIR = 1 } vfs_node_type_t;

typedef struct {
    char            path[VFS_PATH_MAX];
    vfs_node_type_t type;
    uint32_t        size;
    uint32_t        modified;   /* seconds since 2000-01-01 (0 if unknown) */
} vfs_stat_t;

/* Callback used by vfs_readdir — receives the entry name (not full path),
 * its type, size (0 for dirs), and caller-supplied context pointer. */
typedef void (*vfs_readdir_fn)(const char *name, vfs_node_type_t type,
                               uint32_t size, void *ctx);

/* Each filesystem backend implements this table of ops. */
typedef struct {
    /* Open a file by path; returns backend fd >= 0, or < 0 on error. */
    int  (*open)   (const char *path);
    /* Positional read; returns bytes copied, 0 at EOF, < 0 on error. */
    int  (*read)   (int bfd, void *buf, uint32_t len, uint32_t offset);
    /* Release a backend fd. */
    void (*close)  (int bfd);
    /* Stat a path; returns 0 on success, < 0 if not found. */
    int  (*stat)   (const char *path, vfs_stat_t *out);
    /* List directory contents via callback; returns 0 or < 0 on error. */
    int  (*readdir)(const char *path, vfs_readdir_fn fn, void *ctx);
    /* Write extensions — NULL if backend is read-only. */
    int  (*write)  (int bfd, const void *buf, uint32_t len, uint32_t offset);
    int  (*creat)  (const char *path);   /* create/truncate; returns bfd */
    int  (*unlink) (const char *path);   /* delete file */
    int  (*mkdir)  (const char *path);   /* create directory */
    int  (*rmdir)  (const char *path);   /* remove empty directory */
} vfs_ops_t;

/* Initialise VFS state (zero mount table and fd table). */
void vfs_init   (void);
/* Register a backend; all paths with the given prefix route to it. */
void vfs_mount  (const char *prefix, const vfs_ops_t *ops);

int  vfs_open   (const char *path);
int  vfs_read   (int fd, void *buf, uint32_t len);
void vfs_close  (int fd);
int  vfs_stat   (const char *path, vfs_stat_t *out);
int  vfs_readdir(const char *path, vfs_readdir_fn fn, void *ctx);

/* Write operations (only available if backend supports them) */
int  vfs_creat  (const char *path);               /* create/truncate → writable fd */
int  vfs_write  (int fd, const void *buf, uint32_t len);
int  vfs_unlink (const char *path);               /* delete file */
int  vfs_seek   (int fd, uint32_t pos);           /* reposition fd offset */
int  vfs_mkdir  (const char *path);               /* create directory */
int  vfs_rmdir  (const char *path);               /* remove empty directory */
