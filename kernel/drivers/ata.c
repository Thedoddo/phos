/* ata.c — ATA PIO 28-bit LBA driver for the primary IDE bus */

#include <drivers/ata.h>
#include <kernel.h>

/* ── Port map (primary bus) ──────────────────────────────────────────────── */
#define ATA_DATA    0x1F0u
#define ATA_FEAT    0x1F1u
#define ATA_NSECT   0x1F2u
#define ATA_LBAL    0x1F3u
#define ATA_LBAM    0x1F4u
#define ATA_LBAH    0x1F5u
#define ATA_DEVICE  0x1F6u
#define ATA_STATUS  0x1F7u
#define ATA_CMD     0x1F7u
#define ATA_CTRL    0x3F6u   /* alternate status / device control */

/* Status bits */
#define ATA_SR_BSY  0x80u
#define ATA_SR_DRDY 0x40u
#define ATA_SR_DRQ  0x08u
#define ATA_SR_ERR  0x01u

/* Commands */
#define ATA_CMD_READ     0x20u
#define ATA_CMD_WRITE    0x30u
#define ATA_CMD_FLUSH    0xE7u
#define ATA_CMD_IDENTIFY 0xECu

static int g_exists[2] = { 0, 0 };

/* ── Helpers ─────────────────────────────────────────────────────────────── */

static void ata_400ns(void) {
    inb((uint16_t)ATA_CTRL); inb((uint16_t)ATA_CTRL);
    inb((uint16_t)ATA_CTRL); inb((uint16_t)ATA_CTRL);
}

/* Wait for BSY to clear. Returns last status or -1 on timeout. */
static int ata_wait_bsy(void) {
    for (int i = 0; i < 0x80000; i++) {
        uint8_t s = inb((uint16_t)ATA_STATUS);
        if (!(s & ATA_SR_BSY)) return (int)(unsigned)s;
    }
    return -1;
}

/* Wait for DRQ (data ready). Returns last status or -1 on timeout/error. */
static int ata_wait_drq(void) {
    for (int i = 0; i < 0x80000; i++) {
        uint8_t s = inb((uint16_t)ATA_STATUS);
        if (s & ATA_SR_ERR)  return -1;
        if (s & ATA_SR_DRQ)  return (int)(unsigned)s;
    }
    return -1;
}

/* Detect a drive using IDENTIFY. Returns 1 if found, 0 if not. */
static int ata_identify_drive(int drive) {
    uint8_t dev = drive ? 0xB0u : 0xA0u;
    outb((uint16_t)ATA_DEVICE, dev);
    ata_400ns();
    /* Zero all LBA regs */
    outb((uint16_t)ATA_NSECT, 0);
    outb((uint16_t)ATA_LBAL,  0);
    outb((uint16_t)ATA_LBAM,  0);
    outb((uint16_t)ATA_LBAH,  0);
    outb((uint16_t)ATA_CMD, (uint8_t)ATA_CMD_IDENTIFY);
    ata_400ns();
    uint8_t st = inb((uint16_t)ATA_STATUS);
    if (st == 0x00 || st == 0xFF) return 0;  /* no drive */
    if (ata_wait_bsy() < 0) return 0;
    /* Check LBAmid/high — non-zero means ATAPI or other, not plain ATA */
    if (inb((uint16_t)ATA_LBAM) || inb((uint16_t)ATA_LBAH)) return 0;
    if (ata_wait_drq() < 0) return 0;
    /* Drain the 256-word identify buffer */
    for (int i = 0; i < 256; i++) inw((uint16_t)ATA_DATA);
    return 1;
}

/* ── Public API ──────────────────────────────────────────────────────────── */

void ata_init(void) {
    /* Disable ATA IRQs (we use polling) */
    outb((uint16_t)ATA_CTRL, 0x02);

    /* Software reset */
    outb((uint16_t)ATA_CTRL, 0x06);  /* SRST | nIEN */
    io_wait();
    outb((uint16_t)ATA_CTRL, 0x02);  /* clear SRST, keep nIEN */
    ata_400ns();
    ata_wait_bsy();

    g_exists[0] = ata_identify_drive(0);
    g_exists[1] = ata_identify_drive(1);

    kprintf("[ATA] primary master=%s  slave=%s\n",
            g_exists[0] ? "found" : "none",
            g_exists[1] ? "found" : "none");
}

int ata_drive_exists(int drive) {
    if (drive < 0 || drive > 1) return 0;
    return g_exists[drive];
}

int ata_read_sectors(int drive, uint32_t lba, uint32_t count, void *buf) {
    if (!g_exists[drive] || count == 0) return -1;
    uint16_t *p = (uint16_t *)buf;
    uint8_t   drv = drive ? 0xF0u : 0xE0u;

    for (uint32_t s = 0; s < count; s++, lba++) {
        if (ata_wait_bsy() < 0) return -1;
        outb((uint16_t)ATA_DEVICE, (uint8_t)(drv | ((lba >> 24) & 0x0Fu)));
        outb((uint16_t)ATA_NSECT,  1);
        outb((uint16_t)ATA_LBAL,   (uint8_t)(lba         & 0xFFu));
        outb((uint16_t)ATA_LBAM,   (uint8_t)((lba >>  8) & 0xFFu));
        outb((uint16_t)ATA_LBAH,   (uint8_t)((lba >> 16) & 0xFFu));
        outb((uint16_t)ATA_CMD,    (uint8_t)ATA_CMD_READ);
        ata_400ns();
        if (ata_wait_drq() < 0) return -1;
        for (int i = 0; i < 256; i++) p[i] = inw((uint16_t)ATA_DATA);
        p += 256;
    }
    return (int)(count * 512u);
}

int ata_write_sectors(int drive, uint32_t lba, uint32_t count, const void *buf) {
    if (!g_exists[drive] || count == 0) return -1;
    const uint16_t *p = (const uint16_t *)buf;
    uint8_t         drv = drive ? 0xF0u : 0xE0u;

    for (uint32_t s = 0; s < count; s++, lba++) {
        if (ata_wait_bsy() < 0) return -1;
        outb((uint16_t)ATA_DEVICE, (uint8_t)(drv | ((lba >> 24) & 0x0Fu)));
        outb((uint16_t)ATA_NSECT,  1);
        outb((uint16_t)ATA_LBAL,   (uint8_t)(lba         & 0xFFu));
        outb((uint16_t)ATA_LBAM,   (uint8_t)((lba >>  8) & 0xFFu));
        outb((uint16_t)ATA_LBAH,   (uint8_t)((lba >> 16) & 0xFFu));
        outb((uint16_t)ATA_CMD,    (uint8_t)ATA_CMD_WRITE);
        ata_400ns();
        if (ata_wait_drq() < 0) return -1;
        for (int i = 0; i < 256; i++) outw((uint16_t)ATA_DATA, p[i]);
        p += 256;
        /* Flush drive cache */
        outb((uint16_t)ATA_CMD, (uint8_t)ATA_CMD_FLUSH);
        if (ata_wait_bsy() < 0) return -1;
    }
    return (int)(count * 512u);
}
