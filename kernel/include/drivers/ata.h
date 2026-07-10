#pragma once
#include <stdint.h>

/* ── ATA PIO 28-bit LBA driver ───────────────────────────────────────────── */
/* Only the primary bus (0x1F0) is supported.                                 */
/* Drive 0 = primary master, Drive 1 = primary slave.                        */

void ata_init(void);
int  ata_drive_exists(int drive);  /* 1 if drive present, 0 if not */

/* Read/write 'count' 512-byte sectors starting at 'lba'.
 * buf must be count*512 bytes.
 * Returns bytes transferred, or -1 on error. */
int  ata_read_sectors (int drive, uint32_t lba, uint32_t count, void *buf);
int  ata_write_sectors(int drive, uint32_t lba, uint32_t count, const void *buf);
