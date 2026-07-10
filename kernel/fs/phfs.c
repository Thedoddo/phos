/* phfs.c -- phOS filesystem v2 over ATA PIO
 *
 * Disk layout (8 MB default):
 *   Sector 0       : superblock
 *   Sectors 1-4    : free-block bitmap  (4 * 512 * 8 = 16384 bits, 1=free)
 *   Sectors 5-68   : directory table    (512 entries * 64 bytes = 64 sectors)
 *   Sectors 69+    : data area
 */

#include <fs/phfs.h>
#include <drivers/ata.h>
#include <drivers/rtc.h>
#include <vfs/vfs.h>
#include <kernel.h>

/* Layout constants */
#define PHFS_VERSION2       2u
#define PHFS_BMAP_START     1u
#define PHFS_BMAP_SECTS     4u
#define PHFS_DIR_START2     5u
#define PHFS_DIR_SECTS2    64u
#define PHFS_DATA_START2   69u
#define PHFS_MAX_ENTRIES2 512u
#define PHFS_NO_PARENT   0xFFFFu
#define PHFS_TOTAL_SECTS 16384u

typedef struct __attribute__((packed)) {
    uint8_t  magic[4];
    uint32_t version;
    uint32_t total_sects;
    uint32_t bmap_start;
    uint32_t bmap_sects;
    uint32_t dir_start;
    uint32_t dir_sects;
    uint32_t data_start;
    uint32_t max_entries;
    uint8_t  pad[512 - 36];
} phfs_super_t;

typedef struct __attribute__((packed)) {
    char     name[32];
    uint16_t parent;
    uint8_t  type;
    uint8_t  flags;
    uint32_t start;
    uint32_t size;
    uint32_t sectors;
    uint32_t created;
    uint32_t modified;
    uint8_t  pad[8];
} phfs_dirent_t;

static int    s_drive      = -1;
static char   s_prefix[32] = {};
static uint8_t s_sector[512];
static uint8_t s_bmap[2048];
static int     s_bmap_valid = 0;

static int rd(uint32_t lba) { return ata_read_sectors(s_drive, lba, 1, s_sector); }
static int wr(uint32_t lba) { return ata_write_sectors(s_drive, lba, 1, s_sector); }

static int read_dirent(uint32_t idx, phfs_dirent_t *de) {
    if (idx >= PHFS_MAX_ENTRIES2) return -1;
    if (rd(PHFS_DIR_START2 + idx / 8u) < 0) return -1;
    __builtin_memcpy(de, s_sector + (idx % 8u) * 64u, sizeof(phfs_dirent_t));
    return 0;
}

static int write_dirent(uint32_t idx, const phfs_dirent_t *de) {
    if (idx >= PHFS_MAX_ENTRIES2) return -1;
    uint32_t lba = PHFS_DIR_START2 + idx / 8u;
    if (rd(lba) < 0) return -1;
    __builtin_memcpy(s_sector + (idx % 8u) * 64u, de, sizeof(phfs_dirent_t));
    return wr(lba);
}

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int seq(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return *a == '\0' && *b == '\0';
}

static const char *strip_prefix(const char *path) {
    const char *p = s_prefix, *s = path;
    while (*p && *s == *p) { p++; s++; }
    return (*p == '\0') ? s : (const char *)0;
}

static void bmap_load(void) {
    for (uint32_t s = 0; s < PHFS_BMAP_SECTS; s++)
        ata_read_sectors(s_drive, PHFS_BMAP_START + s, 1, s_bmap + s * 512u);
    s_bmap_valid = 1;
}

static void bmap_flush(void) {
    for (uint32_t s = 0; s < PHFS_BMAP_SECTS; s++)
        ata_write_sectors(s_drive, PHFS_BMAP_START + s, 1, s_bmap + s * 512u);
}

static int bmap_alloc_n(uint32_t n, uint32_t *out_start) {
    if (n == 0) { *out_start = 0; return 0; }
    if (!s_bmap_valid) bmap_load();
    uint32_t total = PHFS_TOTAL_SECTS - PHFS_DATA_START2;
    if (total > PHFS_BMAP_SECTS * 512u * 8u) total = PHFS_BMAP_SECTS * 512u * 8u;
    uint32_t run = 0, run_start = 0;
    for (uint32_t bit = 0; bit < total; bit++) {
        if ((s_bmap[bit >> 3u] >> (bit & 7u)) & 1u) {
            if (run == 0) run_start = bit;
            if (++run == n) { *out_start = run_start; goto found; }
        } else { run = 0; }
    }
    return -1;
found:
    for (uint32_t i = run_start; i < run_start + n; i++)
        s_bmap[i >> 3u] &= ~(1u << (i & 7u));
    bmap_flush();
    return 0;
}

static void bmap_free_n(uint32_t start, uint32_t n) {
    if (n == 0) return;
    if (!s_bmap_valid) bmap_load();
    for (uint32_t i = start; i < start + n; i++)
        s_bmap[i >> 3u] |= (1u << (i & 7u));
    bmap_flush();
}

static int find_entry(const char *name, uint16_t parent, uint8_t type) {
    for (uint32_t i = 0; i < PHFS_MAX_ENTRIES2; i++) {
        phfs_dirent_t de;
        if (read_dirent(i, &de) < 0) break;
        if (de.type == 0) continue;
        if (de.parent != parent) continue;
        if (type != 0 && de.type != type) continue;
        if (seq(de.name, name)) return (int)i;
    }
    return -1;
}

static int find_free_slot(void) {
    for (uint32_t i = 0; i < PHFS_MAX_ENTRIES2; i++) {
        phfs_dirent_t de;
        if (read_dirent(i, &de) < 0) break;
        if (de.type == 0) return (int)i;
    }
    return -1;
}

static int resolve_dir_path(const char *dir_path) {
    uint16_t cur_parent = PHFS_NO_PARENT;
    int      cur_idx    = -1;
    const char *p = dir_path;
    while (*p) {
        char comp[33] = {};
        int  j = 0;
        while (*p && *p != '/') { if (j < 32) comp[j++] = *p; p++; }
        if (*p == '/') p++;
        if (!comp[0]) continue;
        int idx = find_entry(comp, cur_parent, 2);
        if (idx < 0) return -1;
        cur_parent = (uint16_t)idx;
        cur_idx    = idx;
    }
    return cur_idx;
}

static int resolve_parent(const char *local, uint16_t *out_parent,
                          const char **out_leaf) {
    int last_slash = -1, len = 0;
    while (local[len]) { if (local[len] == '/') last_slash = len; len++; }
    if (last_slash < 0) { *out_parent = PHFS_NO_PARENT; *out_leaf = local; return 0; }
    char dir_part[64] = {};
    int dp = (last_slash < 63) ? last_slash : 63;
    for (int i = 0; i < dp; i++) dir_part[i] = local[i];
    int idx = resolve_dir_path(dir_part);
    if (idx < 0) return -1;
    *out_parent = (uint16_t)idx;
    *out_leaf   = local + last_slash + 1;
    return 0;
}

void phfs_format(int ata_drive) {
    kprintf("[phFS] formatting drive %d (v2)...\n", ata_drive);
    uint8_t buf[512];
    phfs_super_t sb = {};
    sb.magic[0] = 'P'; sb.magic[1] = 'H'; sb.magic[2] = 'F'; sb.magic[3] = 'S';
    sb.version = PHFS_VERSION2; sb.total_sects = PHFS_TOTAL_SECTS;
    sb.bmap_start = PHFS_BMAP_START; sb.bmap_sects = PHFS_BMAP_SECTS;
    sb.dir_start = PHFS_DIR_START2; sb.dir_sects = PHFS_DIR_SECTS2;
    sb.data_start = PHFS_DATA_START2; sb.max_entries = PHFS_MAX_ENTRIES2;
    __builtin_memcpy(buf, &sb, sizeof(sb));
    ata_write_sectors(ata_drive, 0, 1, buf);
    __builtin_memset(buf, 0xFF, 512);
    for (uint32_t s = 0; s < PHFS_BMAP_SECTS; s++)
        ata_write_sectors(ata_drive, PHFS_BMAP_START + s, 1, buf);
    __builtin_memset(buf, 0, 512);
    for (uint32_t s = 0; s < PHFS_DIR_SECTS2; s++)
        ata_write_sectors(ata_drive, PHFS_DIR_START2 + s, 1, buf);
    kprintf("[phFS] format complete\n");
}

static int phfs_vfs_open(const char *path) {
    const char *local = strip_prefix(path);
    if (!local) return -1;
    char clean[64] = {}; int len = 0;
    while (local[len] && len < 63) { clean[len] = local[len]; len++; }
    while (len > 0 && clean[len-1] == '/') { clean[--len] = '\0'; }
    if (!len) return -1;
    uint16_t parent; const char *leaf;
    if (resolve_parent(clean, &parent, &leaf) < 0) return -1;
    if (!leaf || !leaf[0]) return -1;
    return find_entry(leaf, parent, 1);
}

static int phfs_vfs_read(int bfd, void *buf, uint32_t len, uint32_t offset) {
    if (bfd < 0 || (uint32_t)bfd >= PHFS_MAX_ENTRIES2) return -1;
    phfs_dirent_t de;
    if (read_dirent((uint32_t)bfd, &de) < 0 || de.type != 1) return -1;
    if (offset >= de.size) return 0;
    if (offset + len > de.size) len = de.size - offset;
    if (len == 0) return 0;
    uint8_t *dst = (uint8_t *)buf; uint32_t done = 0;
    while (done < len) {
        uint32_t ab = offset + done, si = ab / 512u, so = ab % 512u;
        uint32_t want = 512u - so; if (want > len - done) want = len - done;
        if (rd(PHFS_DATA_START2 + de.start + si) < 0) return (int)done;
        __builtin_memcpy(dst + done, s_sector + so, want);
        done += want;
    }
    return (int)done;
}

static int phfs_vfs_write(int bfd, const void *buf, uint32_t len, uint32_t offset) {
    if (bfd < 0 || (uint32_t)bfd >= PHFS_MAX_ENTRIES2) return -1;
    phfs_dirent_t de;
    if (read_dirent((uint32_t)bfd, &de) < 0 || de.type != 1) return -1;
    if (len == 0) return 0;
    uint32_t end_byte = offset + len;
    if (end_byte > de.sectors * 512u) {
        uint32_t new_sects = (end_byte + 511u) / 512u;
        uint32_t new_start = 0;
        if (de.sectors > 0) bmap_free_n(de.start, de.sectors);
        if (bmap_alloc_n(new_sects, &new_start) < 0) {
            kprintf("[phFS] write: no free space\n"); return -1;
        }
        if (de.sectors > 0 && new_start != de.start) {
            for (uint32_t s = 0; s < de.sectors; s++) {
                uint8_t tmp[512];
                if (rd(PHFS_DATA_START2 + de.start + s) >= 0) {
                    __builtin_memcpy(tmp, s_sector, 512);
                    ata_write_sectors(s_drive, PHFS_DATA_START2 + new_start + s, 1, tmp);
                }
            }
        }
        de.start = new_start; de.sectors = new_sects;
    }
    const uint8_t *src = (const uint8_t *)buf; uint32_t done = 0;
    while (done < len) {
        uint32_t ab = offset + done, si = ab / 512u, so = ab % 512u;
        uint32_t want = 512u - so; if (want > len - done) want = len - done;
        uint32_t lba = PHFS_DATA_START2 + de.start + si;
        if (so != 0 || want < 512u) { if (rd(lba) < 0) break; }
        else __builtin_memset(s_sector, 0, 512);
        __builtin_memcpy(s_sector + so, src + done, want);
        if (wr(lba) < 0) break;
        done += want;
    }
    if (end_byte > de.size) de.size = end_byte;
    de.modified = rtc_timestamp();
    write_dirent((uint32_t)bfd, &de);
    return (int)done;
}

static void phfs_vfs_close(int bfd) { (void)bfd; }

static int phfs_vfs_stat(const char *path, vfs_stat_t *out) {
    const char *local = strip_prefix(path);
    if (!local) return -1;
    char clean[64] = {}; int len = 0;
    while (local[len] && len < 63) { clean[len] = local[len]; len++; }
    while (len > 0 && clean[len-1] == '/') { clean[--len] = '\0'; }
    if (len == 0) {
        out->type = VFS_DIR; out->size = 0; out->modified = 0;
        int j = 0; while (path[j] && j < VFS_PATH_MAX-1) { out->path[j] = path[j]; j++; }
        out->path[j] = '\0'; return 0;
    }
    uint16_t parent; const char *leaf;
    if (resolve_parent(clean, &parent, &leaf) < 0) return -1;
    if (!leaf || !leaf[0]) return -1;
    int idx = find_entry(leaf, parent, 1);
    if (idx < 0) idx = find_entry(leaf, parent, 2);
    if (idx < 0) return -1;
    phfs_dirent_t de;
    if (read_dirent((uint32_t)idx, &de) < 0) return -1;
    out->type = (de.type == 2) ? VFS_DIR : VFS_FILE;
    out->size = de.size; out->modified = de.modified;
    int j = 0; while (path[j] && j < VFS_PATH_MAX-1) { out->path[j] = path[j]; j++; }
    out->path[j] = '\0'; return 0;
}

static int phfs_vfs_readdir(const char *path, vfs_readdir_fn fn, void *ctx) {
    const char *local = strip_prefix(path);
    if (!local) return -1;
    char clean[64] = {}; int len = 0;
    while (local[len] && len < 63) { clean[len] = local[len]; len++; }
    while (len > 0 && clean[len-1] == '/') { clean[--len] = '\0'; }
    uint16_t list_parent;
    if (len == 0) {
        list_parent = PHFS_NO_PARENT;
    } else {
        int idx = resolve_dir_path(clean);
        if (idx < 0) return -1;
        list_parent = (uint16_t)idx;
    }
    for (uint32_t i = 0; i < PHFS_MAX_ENTRIES2; i++) {
        phfs_dirent_t de;
        if (read_dirent(i, &de) < 0) break;
        if (de.type == 0) continue;
        if (de.parent != list_parent) continue;
        fn(de.name, (de.type == 2) ? VFS_DIR : VFS_FILE, de.size, ctx);
    }
    return 0;
}

static int phfs_vfs_creat(const char *path) {
    const char *local = strip_prefix(path);
    if (!local) return -1;
    char clean[64] = {}; int len = 0;
    while (local[len] && len < 63) { clean[len] = local[len]; len++; }
    while (len > 0 && clean[len-1] == '/') { clean[--len] = '\0'; }
    if (!len) return -1;
    uint16_t parent; const char *leaf;
    if (resolve_parent(clean, &parent, &leaf) < 0) return -1;
    if (!leaf || !leaf[0]) return -1;
    int llen = slen(leaf); if (llen >= 32) return -1;
    int idx = find_entry(leaf, parent, 1);
    if (idx >= 0) {
        phfs_dirent_t de; read_dirent((uint32_t)idx, &de);
        if (de.sectors > 0) bmap_free_n(de.start, de.sectors);
        de.start = 0; de.size = 0; de.sectors = 0;
        de.modified = rtc_timestamp();
        write_dirent((uint32_t)idx, &de); return idx;
    }
    idx = find_free_slot();
    if (idx < 0) { kprintf("[phFS] dir full\n"); return -1; }
    uint32_t now = rtc_timestamp();
    phfs_dirent_t de = {};
    for (int i = 0; i < llen; i++) de.name[i] = leaf[i];
    de.parent = parent; de.type = 1;
    de.created = now; de.modified = now;
    write_dirent((uint32_t)idx, &de);
    return idx;
}

static int phfs_vfs_unlink(const char *path) {
    const char *local = strip_prefix(path);
    if (!local) return -1;
    char clean[64] = {}; int len = 0;
    while (local[len] && len < 63) { clean[len] = local[len]; len++; }
    while (len > 0 && clean[len-1] == '/') { clean[--len] = '\0'; }
    if (!len) return -1;
    uint16_t parent; const char *leaf;
    if (resolve_parent(clean, &parent, &leaf) < 0) return -1;
    int idx = find_entry(leaf, parent, 1);
    if (idx < 0) return -1;
    phfs_dirent_t de;
    if (read_dirent((uint32_t)idx, &de) < 0) return -1;
    if (de.sectors > 0) bmap_free_n(de.start, de.sectors);
    phfs_dirent_t zero = {}; write_dirent((uint32_t)idx, &zero);
    return 0;
}

static int phfs_vfs_mkdir(const char *path) {
    const char *local = strip_prefix(path);
    if (!local) return -1;
    char clean[64] = {}; int len = 0;
    while (local[len] && len < 63) { clean[len] = local[len]; len++; }
    while (len > 0 && clean[len-1] == '/') { clean[--len] = '\0'; }
    if (!len) return -1;
    uint16_t parent; const char *leaf;
    if (resolve_parent(clean, &parent, &leaf) < 0) return -1;
    if (!leaf || !leaf[0]) return -1;
    int llen = slen(leaf); if (llen >= 32) return -1;
    if (find_entry(leaf, parent, 2) >= 0) return 0;
    if (find_entry(leaf, parent, 1) >= 0) return -1;
    int idx = find_free_slot();
    if (idx < 0) { kprintf("[phFS] dir full\n"); return -1; }
    uint32_t now = rtc_timestamp();
    phfs_dirent_t de = {};
    for (int i = 0; i < llen; i++) de.name[i] = leaf[i];
    de.parent = parent; de.type = 2;
    de.created = now; de.modified = now;
    write_dirent((uint32_t)idx, &de);
    kprintf("[phFS] mkdir '%s'\n", clean);
    return 0;
}

static int phfs_vfs_rmdir(const char *path) {
    const char *local = strip_prefix(path);
    if (!local) return -1;
    char clean[64] = {}; int len = 0;
    while (local[len] && len < 63) { clean[len] = local[len]; len++; }
    while (len > 0 && clean[len-1] == '/') { clean[--len] = '\0'; }
    if (!len) return -1;
    uint16_t parent; const char *leaf;
    if (resolve_parent(clean, &parent, &leaf) < 0) return -1;
    int idx = find_entry(leaf, parent, 2);
    if (idx < 0) return -1;
    for (uint32_t i = 0; i < PHFS_MAX_ENTRIES2; i++) {
        phfs_dirent_t de;
        if (read_dirent(i, &de) < 0) break;
        if (de.type != 0 && de.parent == (uint16_t)idx) return -1;
    }
    phfs_dirent_t zero = {}; write_dirent((uint32_t)idx, &zero);
    return 0;
}

static const vfs_ops_t s_phfs_ops = {
    .open    = phfs_vfs_open,
    .read    = phfs_vfs_read,
    .close   = phfs_vfs_close,
    .stat    = phfs_vfs_stat,
    .readdir = phfs_vfs_readdir,
    .write   = phfs_vfs_write,
    .creat   = phfs_vfs_creat,
    .unlink  = phfs_vfs_unlink,
    .mkdir   = phfs_vfs_mkdir,
    .rmdir   = phfs_vfs_rmdir,
};

void phfs_init(int ata_drive, const char *mount_point) {
    s_drive = ata_drive; s_bmap_valid = 0;
    int i = 0;
    while (mount_point[i] && i < 31) { s_prefix[i] = mount_point[i]; i++; }
    s_prefix[i] = '\0';
    if (rd(0) < 0) {
        kprintf("[phFS] cannot read sector 0\n"); phfs_format(ata_drive);
    } else {
        phfs_super_t sb; __builtin_memcpy(&sb, s_sector, sizeof(sb));
        int valid = (sb.magic[0]=='P' && sb.magic[1]=='H' &&
                     sb.magic[2]=='F' && sb.magic[3]=='S' &&
                     sb.version == PHFS_VERSION2);
        if (!valid) { kprintf("[phFS] no v2 fs found, formatting...\n"); phfs_format(ata_drive); }
        else kprintf("[phFS] mounted drive %d at %s (v2, 512 entries)\n", ata_drive, mount_point);
    }
    vfs_mount(mount_point, &s_phfs_ops);
}

void phfs_get_stats(phfs_stats_t *out) {
    if (!out) return;
    out->total_data_sectors = PHFS_TOTAL_SECTS - PHFS_DATA_START2;
    /* Count used sectors via bitmap */
    if (!s_bmap_valid) bmap_load();
    uint32_t used = 0;
    for (uint32_t b = 0; b < out->total_data_sectors; b++) {
        if (!(s_bmap[b / 8u] & (1u << (b % 8u)))) used++; /* 0 = used */
    }
    out->used_data_sectors = used;
    /* Count files and directories */
    out->file_count = 0; out->dir_count = 0;
    phfs_dirent_t de;
    for (uint32_t i = 0; i < PHFS_MAX_ENTRIES2; i++) {
        if (read_dirent(i, &de) < 0) continue;
        if (de.type == 1) out->file_count++;
        else if (de.type == 2) out->dir_count++;
    }
}
