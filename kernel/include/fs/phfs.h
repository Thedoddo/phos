#pragma once
#include <stdint.h>

/* phFS v2 - phOS filesystem with subdirectories
 *
 * Disk layout (512-byte sectors):
 *   Sector 0       : superblock (version 2)
 *   Sectors 1-4    : free-block bitmap (1 bit per data sector, 1=free)
 *   Sectors 5-68   : directory table (512 entries x 64 bytes)
 *   Sectors 69+    : file data
 *
 * Mount point : "user/"
 * Max entries : 512 (files + directories combined)
 * Max disk    : ~4 GB (28-bit LBA)
 */

/* Mount phFS on ata_drive at mount_point; auto-formats on blank/old disk. */
void phfs_init(int ata_drive, const char *mount_point);

/* Erase and initialise a v2 filesystem on ata_drive. */
void phfs_format(int ata_drive);

/* Disk usage statistics. */
typedef struct {
    uint32_t total_data_sectors;
    uint32_t used_data_sectors;
    uint32_t file_count;
    uint32_t dir_count;
} phfs_stats_t;
void phfs_get_stats(phfs_stats_t *out);
