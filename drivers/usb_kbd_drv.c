/* usb_kbd_drv.c — USB HID Keyboard loadable driver for phOS
 *
 * Provides keyboard input via USB on real hardware where the internal
 * keyboard is USB (not PS/2).  Uses a minimal EHCI USB 2.0 stack.
 *
 * Requires:
 *   - EHCI USB controller (PCI class 0x0C / subclass 0x03 / prog-if 0x20)
 *   - USB keyboard connected to a root hub port
 *
 * Build:
 *   x86_64-elf-gcc -c -std=c11 -ffreestanding -O2 -Wall -Wextra \
 *     -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -Ikernel \
 *     -o usb_kbd_drv.o drivers/usb_kbd_drv.c
 *
 * Usage in phOS:
 *   Place usb_kbd_drv.driv in the initrd under drivers/
 */

#include <drivers/driver.h>
#include <arch/idt.h>
#include <kernel.h>

/* ── Kernel ABI (resolved from ksymtab at load time) ────────────────────── */

extern int   kprintf(const char *fmt, ...);
extern void *kmalloc(size_t n);
extern void  kfree(void *ptr);
extern void *pmm_alloc_pages(int n);
extern void  pmm_free_pages(void *ptr, int n);
extern void  idt_set_handler(uint8_t num, isr_handler_t h);
extern void  pic_eoi(uint8_t irq);
extern void  pic_unmask(uint8_t irq);
extern void  pic_mask(uint8_t irq);
extern void  pit_set_hook2(void (*fn)(void));
extern void  kb_push(char c);

/* ── PCI helpers ─────────────────────────────────────────────────────────── */

#define PCI_ADDR        0xCF8
#define PCI_DATA        0xCFC
#define PCI_REG_VID     0x00
#define PCI_REG_CMD     0x04
#define PCI_REG_BAR0    0x10
#define PCI_REG_CLASS   0x08
#define PCI_REG_INTLINE 0x3C
#define PCI_CMD_IO      0x0001
#define PCI_CMD_MASTER  0x0004
#define PCI_CMD_MEM     0x0002

static uint32_t pci_r32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) {
    outl(PCI_ADDR, (1u << 31) | ((uint32_t)bus << 16) |
                   ((uint32_t)dev << 11) | ((uint32_t)fn << 8) |
                   (off & 0xFC));
    return inl(PCI_DATA);
}
static uint8_t pci_r8(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) {
    return (uint8_t)(pci_r32(bus, dev, fn, off & ~3u) >> ((off & 3u) * 8u));
}
static void pci_w32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint32_t v) {
    outl(PCI_ADDR, (1u << 31) | ((uint32_t)bus << 16) |
                   ((uint32_t)dev << 11) | ((uint32_t)fn << 8) |
                   (off & 0xFC));
    outl(PCI_DATA, v);
}

/* ── EHCI register definitions ──────────────────────────────────────────── */

/* Capability registers (offset from BAR0) */
#define EHCI_CAPLENGTH  0x00   /* 8-bit: length of capability registers */
#define EHCI_HCIVERSION 0x02   /* 16-bit: EHCI version */
#define EHCI_HCSPARAMS  0x04   /* 32-bit: structural parameters */
#define EHCI_HCCPARAMS  0x08   /* 32-bit: capability parameters */

/* Operational registers (offset = CAPLENGTH + BAR0) */
#define EHCI_USBCMD     0x00   /* 32-bit: USB command */
#define EHCI_USBSTS     0x04   /* 32-bit: USB status */
#define EHCI_USBINTR    0x08   /* 32-bit: USB interrupt enable */
#define EHCI_FRINDEX    0x0C   /* 32-bit: frame index */
#define EHCI_CTRLDSSEG  0x10   /* 32-bit: control data structure segment */
#define EHCI_PERLISTBASE 0x14  /* 32-bit: periodic list base */
#define EHCI_ASYNCLIST  0x18   /* 32-bit: async list address */
#define EHCI_CONFIGFLAG 0x40   /* 32-bit: configure flag */
#define EHCI_PORTSC     0x44   /* 32-bit: port status/control (base) */

/* USBCMD bits */
#define EHCI_CMD_RUNSTOP   (1u << 0)
#define EHCI_CMD_HCRESET   (1u << 1)
#define EHCI_CMD_FLISTSMASK (3u << 2)
#define EHCI_CMD_ASYNADV   (1u << 5)
#define EHCI_CMD_INTADV    (1u << 4)

/* USBSTS bits */
#define EHCI_STS_HCHALTED  (1u << 0)
#define EHCI_STS_RECLAM    (1u << 1)
#define EHCI_STS_ASS       (1u << 15)
#define EHCI_STS_PSS       (1u << 14)
#define EHCI_STS_ASYNADV   (1u << 5)
#define EHCI_STS_INTADV    (1u << 4)

/* PORTSC bits */
#define EHCI_PORT_CCS      (1u << 0)   /* current connect status */
#define EHCI_PORT_PED      (1u << 1)   /* port enabled */
#define EHCI_PORT_PR       (1u << 8)   /* port reset */
#define EHCI_PORT_PEC      (1u << 2)   /* port enable change */
#define EHCI_PORT_OCC      (1u << 3)   /* over-current change */
#define EHCI_PORT_PRSC     (1u << 20)  /* port reset change */
#define EHCI_PORT_SUSP     (1u << 7)   /* suspend */

/* ── EHCI data structures ────────────────────────────────────────────────── */

/* Queue Head — 48 bytes, 32-byte aligned */
typedef struct {
    uint32_t next;          /* 0x00: horizontal link pointer */
    uint32_t endpoint;      /* 0x04: endpoint characteristics */
    uint32_t capabilities;  /* 0x08: endpoint capabilities */
    uint32_t current_qh;    /* 0x0C: current QH pointer (hardware) */
    /* Overlay area (same layout as TD) */
    uint32_t next_td;       /* 0x10 */
    uint32_t alt_next_td;   /* 0x14 */
    uint32_t token;         /* 0x18 */
    uint32_t buffer[5];     /* 0x1C - 0x2C */
} __attribute__((aligned(32))) ehci_qh_t;

/* Transfer Descriptor — 32 bytes, 32-byte aligned */
typedef struct {
    uint32_t next;          /* 0x00: next TD pointer */
    uint32_t alt_next;      /* 0x04: alternate next TD pointer */
    uint32_t token;         /* 0x08: token (status, length, toggle) */
    uint32_t buffer[5];     /* 0x0C - 0x1C: buffer pointers */
} __attribute__((aligned(32))) ehci_td_t;

/* QH endpoint characteristics bit helpers (EHCI spec 3.6.2) */
#define QH_MAXPACKET(x) ((x) & 0x7FFu)
#define QH_DEVADDR(x)   ((x) & 0x7Fu)        /* bits [6:0]  */
#define QH_EN(x)        (((x) & 0xFu) << 7)   /* bits [10:7] */
#define QH_HEAD          (1u << 14)
#define QH_DTC           (1u << 15)
#define QH_CERR(x)       (((x) & 0x3u) << 16)
#define QH_SMASK(x)      (((x) & 0xFu) << 18)
#define QH_CMASK(x)      (((x) & 0xFu) << 22)
#define QH_HUB           (1u << 26)
#define QH_MULT(x)       (((x) & 0x3u) << 27)

/* TD token bit helpers */
#define TD_ACTIVE        (1u << 31)
#define TD_HALTED        (1u << 30)
#define TD_DATA_BUF_ERR  (1u << 29)
#define TD_BABBLE        (1u << 28)
#define TD_TX_ERR        (1u << 27)
#define TD_MISSED        (1u << 26)
#define TD_IOC           (1u << 15)
#define TD_PID_OUT       (0u << 8)
#define TD_PID_IN        (1u << 8)
#define TD_PID_SETUP     (2u << 8)
#define TD_TOGGLE(x)     (((x) & 1u) << 10)
#define TD_BYTES(x)      ((x) & 0x7FFFu)

/* ── EHCI driver state ───────────────────────────────────────────────────── */

static volatile uint8_t *g_ehci_mmio;  /* base of EHCI MMIO (identity-mapped) */
static uint32_t          g_op_off;     /* offset to operational registers     */
static uint8_t           g_nports;     /* number of root hub ports            */
static uint8_t           g_irq;        /* PIC IRQ line                        */

/* Transfer buffers — allocated from PMM, physically contiguous */
static ehci_qh_t *g_async_head;       /* async schedule head QH              */
static ehci_qh_t *g_xfer_qh;         /* QH used for control transfers       */
static ehci_td_t *g_setup_td;         /* TD for setup stage                  */
static ehci_td_t *g_data_td;          /* TD for data stage                   */
static ehci_td_t *g_status_td;        /* TD for status stage                 */
static uint8_t   *g_data_buf;         /* data buffer for control transfers   */
static uint8_t   *g_kbd_report;       /* 8-byte HID keyboard report buffer   */

/* Keyboard state */
static uint8_t    g_kbd_addr = 0;     /* USB address of the keyboard         */
static uint8_t    g_kbd_iface = 0;    /* interface number                    */
static int        g_kbd_found = 0;    /* non-zero if keyboard is ready       */
static uint8_t    g_prev_report[8];   /* previous HID report for edge detect */

/* ── Delay helper ─────────────────────────────────────────────────────────── */

static void delay_ms(int ms) {
    /* Approximate busy-wait delay.
     * ~40000 iterations per millisecond at 1.6 GHz (rough). */
    for (int i = 0; i < ms * 40000; i++) {
        __asm__ volatile("nop");
    }
}

/* ── EHCI MMIO access ────────────────────────────────────────────────────── */

static inline uint32_t ehci_r32(uint32_t off) {
    return *((volatile uint32_t *)(g_ehci_mmio + off));
}
static inline void ehci_w32(uint32_t off, uint32_t val) {
    *((volatile uint32_t *)(g_ehci_mmio + off)) = val;
}

static inline uint32_t ehci_op_r32(uint32_t off) {
    return ehci_r32(g_op_off + off);
}
static inline void ehci_op_w32(uint32_t off, uint32_t val) {
    ehci_w32(g_op_off + off, val);
}

/* ── EHCI reset ──────────────────────────────────────────────────────────── */

static int ehci_reset(void) {
    /* Initiate reset */
    ehci_op_w32(EHCI_USBCMD, EHCI_CMD_HCRESET);
    for (int i = 0; i < 1000000; i++) {
        if (!(ehci_op_r32(EHCI_USBCMD) & EHCI_CMD_HCRESET))
            return 0;
    }
    kprintf("[USB] EHCI reset timeout\n");
    return -1;
}

/* ── EHCI init ────────────────────────────────────────────────────────────── */

static int ehci_init(void) {
    /* Stop the controller first */
    uint32_t cmd = ehci_op_r32(EHCI_USBCMD);
    cmd &= ~EHCI_CMD_RUNSTOP;
    ehci_op_w32(EHCI_USBCMD, cmd);
    for (int i = 0; i < 1000000; i++) {
        if (ehci_op_r32(EHCI_USBSTS) & EHCI_STS_HCHALTED)
            break;
    }

    /* Reset */
    if (ehci_reset() < 0) return -1;

    /* Disable interrupts */
    ehci_op_w32(EHCI_USBINTR, 0);

    /* Clear status */
    ehci_op_w32(EHCI_USBSTS, 0x3F);

    /* Frame index */
    ehci_op_w32(EHCI_FRINDEX, 0);

    /* Control data segment (32-bit addressing) */
    ehci_op_w32(EHCI_CTRLDSSEG, 0);

    /* ── Allocate DMA buffers from PMM ──────────────────────────────── */
    /* One page for async head QH + transfer QH (aligned to 64 bytes) */
    void *async_head_phys = pmm_alloc_pages(1);
    g_async_head = (ehci_qh_t *)PHYS_TO_VIRT(async_head_phys);
    if (!async_head_phys) { kprintf("[USB] OOM for async head\n"); return -2; }

    g_xfer_qh   = (ehci_qh_t *)((uint8_t *)g_async_head + 64);
    g_setup_td   = (ehci_td_t *)((uint8_t *)g_async_head + 128);
    g_data_td    = (ehci_td_t *)((uint8_t *)g_async_head + 192);
    g_status_td  = (ehci_td_t *)((uint8_t *)g_async_head + 256);
    g_data_buf   = (uint8_t *)g_async_head + 320;
    g_kbd_report = (uint8_t *)g_async_head + 512;

    /* Zero everything */
    for (int i = 0; i < 4096; i++) ((uint8_t *)g_async_head)[i] = 0;

    /* ── Set up async schedule head ──────────────────────────────────── */
    /* The head QH forms a circular list pointing to itself.
     * HEAD=1 marks it as the reclamation head. */
    g_async_head->next     = (uint32_t)VIRT_TO_PHYS(g_async_head) | 2; /* horizontal, type=QH */
    g_async_head->endpoint = QH_HEAD | QH_CERR(3) | QH_MULT(1);
    g_async_head->next_td  = 1; /* terminates (Active=1, no real TD) */

    /* Point EHCI to async schedule */
    ehci_op_w32(EHCI_ASYNCLIST, (uint32_t)VIRT_TO_PHYS(g_async_head));

    /* No periodic schedule */
    ehci_op_w32(EHCI_PERLISTBASE, 0);

    /* Route all ports to EHCI */
    ehci_op_w32(EHCI_CONFIGFLAG, 1);
    delay_ms(10);

    /* Read number of ports from HCSPARAMS */
    uint32_t hcs = ehci_r32(EHCI_HCSPARAMS);
    g_nports = (uint8_t)(hcs & 0xF);
    if (g_nports == 0) g_nports = 1;
    kprintf("[USB] EHCI: %u port(s)\n", (unsigned)g_nports);

    /* Start the controller */
    cmd = ehci_op_r32(EHCI_USBCMD);
    cmd |= EHCI_CMD_RUNSTOP | EHCI_CMD_ASYNADV;
    ehci_op_w32(EHCI_USBCMD, cmd);

    for (int i = 0; i < 1000000; i++) {
        if (!(ehci_op_r32(EHCI_USBSTS) & EHCI_STS_HCHALTED))
            break;
    }
    delay_ms(50);

    return 0;
}

/* ── Wait for async schedule advance ──────────────────────────────────────── */

static int ehci_wait_async(void) {
    for (int i = 0; i < 1000000; i++) {
        uint32_t sts = ehci_op_r32(EHCI_USBSTS);
        if (sts & EHCI_STS_ASYNADV) {
            ehci_op_w32(EHCI_USBSTS, EHCI_STS_ASYNADV);
            return 0;
        }
    }
    return -1;
}

/* ── USB control transfer ────────────────────────────────────────────────── */

/* Execute a control transfer on endpoint 0 of the device at g_kbd_addr.
 *  setup[8]  = setup packet
 *  data      = data buffer (or NULL for no-data)
 *  data_len  = bytes to transfer in data stage
 *  dir_in    = 1 = device-to-host, 0 = host-to-device
 * Returns 0 on success, negative on error. */
static int usb_control_xfer(uint8_t *setup, uint8_t *data,
                            uint16_t data_len, int dir_in) {
    uint32_t qh_addr = (uint32_t)VIRT_TO_PHYS(g_xfer_qh);
    uint32_t setup_td_addr = (uint32_t)VIRT_TO_PHYS(g_setup_td);
    uint32_t data_td_addr = (uint32_t)VIRT_TO_PHYS(g_data_td);
    uint32_t status_td_addr = (uint32_t)VIRT_TO_PHYS(g_status_td);
    uint32_t data_buf_addr = (uint32_t)VIRT_TO_PHYS(data);

    /* Link the transfer QH into the async schedule (after the head) */
    g_xfer_qh->next = g_async_head->next;
    g_async_head->next = qh_addr | 2; /* type=QH */

    /* Wait for async advance */
    ehci_wait_async();
    delay_ms(1);

    /* ── Setup TD ───────────────────────────────────────────────────── */
    for (int i = 0; i < 48; i++) ((uint8_t *)g_setup_td)[i] = 0;
    g_setup_td->next     = data_len ? data_td_addr : status_td_addr;
    g_setup_td->alt_next = 1; /* on error, halt */
    g_setup_td->token    = TD_ACTIVE | TD_PID_SETUP | TD_TOGGLE(0) | TD_BYTES(8);
    for (int i = 0; i < 8; i++) g_setup_td->buffer[i / 4] = 0;
    g_setup_td->buffer[0] = (uint32_t)VIRT_TO_PHYS(g_data_buf);

    /* Copy setup packet into the data buffer (DMA source) */
    for (int i = 0; i < 8; i++) g_data_buf[i] = setup[i];

    /* ── Data TD (if any) ───────────────────────────────────────────── */
    if (data_len && data) {
        for (int i = 0; i < 48; i++) ((uint8_t *)g_data_td)[i] = 0;
        g_data_td->next     = status_td_addr;
        g_data_td->alt_next = 1;
        g_data_td->token    = TD_ACTIVE | TD_TOGGLE(1) | TD_BYTES(data_len)
                            | (dir_in ? TD_PID_IN : TD_PID_OUT);
        g_data_td->buffer[0] = data_buf_addr;
    }

    /* ── Status TD ──────────────────────────────────────────────────── */
    /* Status stage is opposite direction of data stage */
    for (int i = 0; i < 48; i++) ((uint8_t *)g_status_td)[i] = 0;
    g_status_td->next     = 1; /* terminator (halt) */
    g_status_td->alt_next = 1;
    g_status_td->token    = TD_ACTIVE | TD_TOGGLE(1)
                          | (dir_in ? TD_PID_OUT : TD_PID_IN)
                          | TD_BYTES(0);

    /* ── Set up QH overlay ──────────────────────────────────────────── */
    /* Configure endpoint 0: control, max packet 64, device address */
    g_xfer_qh->next     = 1; /* terminates */
    g_xfer_qh->endpoint = QH_MAXPACKET(64) | QH_DEVADDR(g_kbd_addr)
                        | QH_EN(0) | QH_CERR(3) | QH_DTC | QH_MULT(1);
    g_xfer_qh->capabilities = 0;
    g_xfer_qh->next_td  = setup_td_addr;

    /* The horizontal link for the overlay area */
    /* (We set next_td in the overlay to start the transfer) */

    /* ── Wait for transfer completion ────────────────────────────────── */
    ehci_td_t *tds[3] = { g_setup_td, data_len ? g_data_td : NULL, g_status_td };
    for (int t = 0; t < 3; t++) {
        if (!tds[t]) continue;
        for (int i = 0; i < 5000000; i++) {
            uint32_t tok = tds[t]->token;
            if (!(tok & TD_ACTIVE)) {
                if (tok & TD_HALTED) goto fail;
                break;
            }
        }
        if (tds[t]->token & TD_HALTED) goto fail;
    }

    /* Data is already in the caller's buffer (DMA writes directly there).
     * No copy needed — g_data_buf was only used for the setup stage. */

    /* ── Unlink QH from async schedule ──────────────────────────────── */
    g_async_head->next = g_xfer_qh->next;
    ehci_wait_async();
    return 0;

fail:
    g_async_head->next = g_xfer_qh->next;
    ehci_wait_async();
    return -1;
}

/* ── USB standard request helpers ────────────────────────────────────────── */

static int usb_get_descriptor(uint8_t addr, uint8_t desc_type,
                              uint8_t desc_idx, uint8_t *buf, uint16_t len) {
    uint8_t setup[8];
    setup[0] = 0x80;   /* bmRequestType: device-to-host, standard, device */
    setup[1] = 0x06;   /* bRequest: GET_DESCRIPTOR */
    setup[2] = desc_idx;
    setup[3] = desc_type;
    setup[4] = len & 0xFF;
    setup[5] = (len >> 8) & 0xFF;
    setup[6] = 0;
    setup[7] = 0;
    return usb_control_xfer(setup, buf, len, 1);
}

static int usb_set_address(uint8_t addr) {
    uint8_t setup[8];
    setup[0] = 0x00;   /* host-to-device, standard, device */
    setup[1] = 0x05;   /* SET_ADDRESS */
    setup[2] = addr;
    setup[3] = 0;
    setup[4] = 0;
    setup[5] = 0;
    setup[6] = 0;
    setup[7] = 0;
    return usb_control_xfer(setup, NULL, 0, 0);
}

static int usb_set_configuration(uint8_t addr, uint8_t cfg) {
    uint8_t setup[8];
    setup[0] = 0x00;
    setup[1] = 0x09;   /* SET_CONFIGURATION */
    setup[2] = cfg;
    setup[3] = 0;
    setup[4] = 0;
    setup[5] = 0;
    setup[6] = 0;
    setup[7] = 0;
    return usb_control_xfer(setup, NULL, 0, 0);
}

/* HID class request: SET_PROTOCOL (boot protocol) */
static int usb_hid_set_protocol(uint8_t addr, uint8_t iface, uint8_t protocol) {
    uint8_t setup[8];
    setup[0] = 0x21;   /* host-to-device, class, interface */
    setup[1] = 0x0B;   /* SET_PROTOCOL */
    setup[2] = protocol; /* 0 = boot, 1 = report */
    setup[3] = 0;
    setup[4] = iface;
    setup[5] = 0;
    setup[6] = 0;
    setup[7] = 0;
    return usb_control_xfer(setup, NULL, 0, 0);
}

/* HID class request: GET_REPORT */
static int usb_hid_get_report(uint8_t addr, uint8_t iface,
                              uint8_t *buf, uint16_t len) {
    uint8_t setup[8];
    setup[0] = 0xA1;   /* device-to-host, class, interface */
    setup[1] = 0x01;   /* GET_REPORT */
    setup[2] = 0;      /* report type = input, report ID = 0 */
    setup[3] = 0;
    setup[4] = iface;
    setup[5] = 0;
    setup[6] = len & 0xFF;
    setup[7] = (len >> 8) & 0xFF;
    return usb_control_xfer(setup, buf, len, 1);
}

/* ── USB enumeration ─────────────────────────────────────────────────────── */

static int usb_enumerate(void) {
    uint8_t buf[256];
    int rc;

    /* Reset the port */
    for (uint8_t p = 0; p < g_nports; p++) {
        uint32_t portsc = ehci_op_r32(EHCI_PORTSC + p * 4);

        if (!(portsc & EHCI_PORT_CCS)) {
            /* No device connected on this port */
            continue;
        }

        kprintf("[USB] Device detected on port %u\n", (unsigned)(p + 1));

        /* Reset the port */
        ehci_op_w32(EHCI_PORTSC + p * 4, portsc | EHCI_PORT_PR);
        delay_ms(50);

        /* Clear reset */
        portsc = ehci_op_r32(EHCI_PORTSC + p * 4);
        ehci_op_w32(EHCI_PORTSC + p * 4, portsc & ~EHCI_PORT_PR);
        delay_ms(10);

        /* Check if still connected */
        portsc = ehci_op_r32(EHCI_PORTSC + p * 4);
        if (!(portsc & EHCI_PORT_CCS)) {
            kprintf("[USB] Device disconnected after reset on port %u\n",
                    (unsigned)(p + 1));
            continue;
        }

        /* Get device descriptor (first 8 bytes to learn max packet size) */
        rc = usb_get_descriptor(0, 0x01, 0, buf, 8);
        if (rc < 0) {
            kprintf("[USB] Failed to get device descriptor (port %u)\n",
                    (unsigned)(p + 1));
            continue;
        }

        uint16_t vid = buf[8] | ((uint16_t)buf[9] << 8);
        uint16_t pid = buf[10] | ((uint16_t)buf[11] << 8);
        uint8_t  mps = buf[7]; /* max packet size for EP0 */
        if (mps == 0 || mps > 64) mps = 64;
        uint8_t  num_configs = buf[17];

        kprintf("[USB] Device: VID=%04x PID=%04x  EP0 MPS=%u  Configs=%u\n",
                (unsigned)vid, (unsigned)pid, (unsigned)mps,
                (unsigned)num_configs);

        /* Set address (use address 1) */
        g_kbd_addr = 1;
        rc = usb_set_address(g_kbd_addr);
        if (rc < 0) {
            kprintf("[USB] SET_ADDRESS failed\n");
            continue;
        }
        delay_ms(10);

        /* Get full device descriptor */
        rc = usb_get_descriptor(g_kbd_addr, 0x01, 0, buf, 18);
        if (rc < 0) {
            kprintf("[USB] Full GET_DESCRIPTOR failed\n");
            continue;
        }

        /* Get configuration descriptor (full) */
        rc = usb_get_descriptor(g_kbd_addr, 0x02, 0, buf, 256);
        if (rc < 0) {
            kprintf("[USB] GET_CONFIG_DESCRIPTOR failed\n");
            continue;
        }

        uint16_t total_len = buf[2] | ((uint16_t)buf[3] << 8);
        if (total_len > 256) total_len = 256;

        kprintf("[USB] Config descriptor: %u bytes, %u interface(s)\n",
                (unsigned)total_len, (unsigned)buf[4]);

        /* Parse descriptors to find HID keyboard interface */
        uint8_t  found_iface = 0xFF;
        uint8_t  found_ep    = 0;
        uint16_t found_ep_mp = 0;
        int      in_hid_iface = 0;

        for (uint16_t off = 0; off + 1 < total_len; ) {
            uint8_t bLen = buf[off];
            uint8_t bType = buf[off + 1];
            if (bLen == 0) break;

            if (bType == 0x04 && bLen >= 9) {
                /* Interface descriptor */
                uint8_t cls  = buf[off + 5];
                uint8_t proto = buf[off + 7];
                uint8_t numep = buf[off + 4];
                uint8_t ifnum = buf[off + 2];
                in_hid_iface = (cls == 0x03 && proto == 0x01); /* HID + keyboard */
                if (in_hid_iface) {
                    found_iface = ifnum;
                    kprintf("[USB] HID keyboard interface %u found (%u endpoints)\n",
                            (unsigned)ifnum, (unsigned)numep);
                }
            }

            if (bType == 0x05 && bLen >= 7 && in_hid_iface) {
                /* Endpoint descriptor inside HID keyboard interface */
                uint8_t ep_addr = buf[off + 2];
                uint8_t ep_attr = buf[off + 3]; /* 3 = interrupt */
                uint16_t mps    = buf[off + 4] | ((uint16_t)buf[off + 5] << 8);
                if ((ep_addr & 0x80) && ep_attr == 0x03) {
                    /* Interrupt IN endpoint */
                    found_ep    = ep_addr & 0x0F;
                    found_ep_mp = mps;
                    kprintf("[USB] Interrupt IN endpoint: EP%d, max packet %u\n",
                            (unsigned)found_ep, (unsigned)found_ep_mp);
                }
            }

            off += bLen;
        }

        if (found_iface == 0xFF) {
            kprintf("[USB] No HID keyboard interface found\n");
            continue;
        }

        g_kbd_iface = found_iface;

        /* Set configuration */
        rc = usb_set_configuration(g_kbd_addr, 1);
        if (rc < 0) {
            kprintf("[USB] SET_CONFIGURATION failed\n");
            continue;
        }
        delay_ms(10);

        /* Set boot protocol */
        rc = usb_hid_set_protocol(g_kbd_addr, g_kbd_iface, 0);
        if (rc < 0) {
            kprintf("[USB] SET_PROTOCOL failed (trying anyway)\n");
        }

        kprintf("[USB] Keyboard ready at address %u, interface %u\n",
                (unsigned)g_kbd_addr, (unsigned)g_kbd_iface);
        g_kbd_found = 1;
        return 0;
    }

    kprintf("[USB] No USB keyboard found\n");
    return -1;
}

/* ── HID keyboard report → ASCII translation ─────────────────────────────── */

/* USB HID Boot Protocol keyboard report (8 bytes):
 *   [0] modifier bitmap (LCtrl LShift LAlt LWin RCtrl RShift RAlt RWin)
 *   [1] reserved
 *   [2..7] keycodes (up to 6 simultaneous keys) */

static const char hid_to_ascii[256] = {
    0, 0, 0, 0, 'a','b','c','d','e','f','g','h','i','j','k','l',
    'm','n','o','p','q','r','s','t','u','v','w','x','y','z',
    '1','2','3','4','5','6','7','8','9','0',
    '\n', 27, '\b','\t',' ','-','=','[',']','\\','#',';',
    '\'','`',',','.','/',
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
};

static const char hid_to_ascii_shift[256] = {
    0, 0, 0, 0, 'A','B','C','D','E','F','G','H','I','J','K','L',
    'M','N','O','P','Q','R','S','T','U','V','W','X','Y','Z',
    '!','@','#','$','%','^','&','*','(',')',
    '\n', 27, '\b','\t',' ','_','+','{','}','|','~',':',
    '"','~','<','>','?',
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,
};

/* HID usage codes for non-printable keys */
#define HID_KEY_ENTER    0x28
#define HID_KEY_SPACE    0x2C
#define HID_KEY_BKSP     0x2A
#define HID_KEY_TAB      0x2B
#define HID_KEY_ESC      0x29
#define HID_KEY_DEL      0x4C
#define HID_KEY_UP       0x52
#define HID_KEY_DOWN     0x51
#define HID_KEY_LEFT     0x50
#define HID_KEY_RIGHT    0x4F
#define HID_KEY_HOME     0x4A
#define HID_KEY_END      0x4D
#define HID_KEY_PGUP     0x4B
#define HID_KEY_PGDN     0x4E
#define HID_KEY_INSERT   0x49
#define HID_KEY_CAPS     0x39
#define HID_KEY_F1       0x3A
#define HID_KEY_F2       0x3B
#define HID_KEY_F3       0x3C
#define HID_KEY_F4       0x3D
#define HID_KEY_F5       0x3E
#define HID_KEY_F6       0x3F
#define HID_KEY_F7       0x40
#define HID_KEY_F8       0x41
#define HID_KEY_F9       0x42
#define HID_KEY_F10      0x43
#define HID_KEY_F11      0x44
#define HID_KEY_F12      0x45
#define HID_KEY_LCTRL    0xE0
#define HID_KEY_LSHIFT   0xE1
#define HID_KEY_LALT     0xE2
#define HID_KEY_LGUI     0xE3
#define HID_KEY_RCTRL    0xE4
#define HID_KEY_RSHIFT   0xE5
#define HID_KEY_RALT     0xE6
#define HID_KEY_RGUI     0xE7

/* Modifier bit masks */
#define MOD_LCTRL  0x01
#define MOD_LSHIFT 0x02
#define MOD_LALT   0x04
#define MOD_LGUI   0x08
#define MOD_RCTRL  0x10
#define MOD_RSHIFT 0x20
#define MOD_RALT   0x40
#define MOD_RGUI   0x80

/* Convert a HID keycode to a special code (for non-printable keys).
 * Returns 0 if it's a printable character. */
static char hid_to_special(uint8_t code) {
    switch (code) {
        case HID_KEY_ENTER:   return '\n';
        case HID_KEY_BKSP:    return '\b';
        case HID_KEY_TAB:     return '\t';
        case HID_KEY_DEL:     return '\x7F';
        case HID_KEY_UP:      return 0x01; /* KB_KEY_UP */
        case HID_KEY_DOWN:    return 0x02; /* KB_KEY_DOWN */
        case HID_KEY_LEFT:    return 0x03; /* KB_KEY_LEFT */
        case HID_KEY_RIGHT:   return 0x04; /* KB_KEY_RIGHT */
        default:              return 0;
    }
}

/* Process an 8-byte HID keyboard report.
 * Detects key press edges (new keys since last report). */
static void process_kbd_report(const uint8_t report[8]) {
    uint8_t mod = report[0];

    /* Check each of the 6 key slots */
    for (int i = 2; i < 6; i++) {
        uint8_t key = report[i];
        if (key == 0) continue;

        /* Check if this key was already pressed in the previous report */
        int was_pressed = 0;
        for (int j = 2; j < 6; j++) {
            if (g_prev_report[j] == key) { was_pressed = 1; break; }
        }
        if (was_pressed) continue; /* key held down, don't repeat */

        /* New key press — convert to character */
        int shift = (mod & MOD_LSHIFT) || (mod & MOD_RSHIFT);

        /* Check for special keys first */
        char special = hid_to_special(key);
        if (special) {
            kb_push(special);
        } else if (key < 0x80) {
            /* Printable character */
            char c = shift ? hid_to_ascii_shift[key] : hid_to_ascii[key];
            if (c) kb_push(c);
        } else if (key >= HID_KEY_F1 && key <= HID_KEY_F12) {
            /* Function keys — push ESC + digit for now */
            kb_push(27);
            kb_push('O');
            kb_push((char)('1' + (key - HID_KEY_F1)));
        }
    }

    /* Save current report for next comparison */
    for (int i = 0; i < 8; i++) g_prev_report[i] = report[i];
}

/* ── PIT hook — periodic keyboard poll ───────────────────────────────────── */

static uint8_t g_poll_ctr = 0;

static void usb_kbd_tick(void) {
    if (!g_kbd_found) return;

    /* Poll every 4 ticks (40 ms at 100 Hz) — adequate for keyboard */
    if (++g_poll_ctr < 4) return;
    g_poll_ctr = 0;

    uint8_t report[8];
    int rc = usb_hid_get_report(g_kbd_addr, g_kbd_iface, report, 8);
    if (rc < 0) {
        /* Transfer failed — device may have been removed */
        return;
    }

    /* Check if report changed from last poll */
    int changed = 0;
    for (int i = 0; i < 8; i++) {
        if (report[i] != g_prev_report[i]) { changed = 1; break; }
    }
    if (changed) {
        process_kbd_report(report);
    }
}

/* ── Driver init / remove ────────────────────────────────────────────────── */

static int usb_kbd_init(void) {
    kprintf("[USB] Scanning for EHCI controller...\n");

    /* Scan PCI bus for EHCI controller (class 0x0C / subclass 0x03 / prog-if 0x20) */
    uint8_t pci_bus = 0, pci_dev = 0;
    int found = 0;
    for (uint16_t b = 0; b < 256 && !found; b++) {
        for (uint8_t d = 0; d < 32 && !found; d++) {
            uint32_t cls = pci_r32((uint8_t)b, d, 0, PCI_REG_CLASS);
            uint8_t base_class = (uint8_t)((cls >> 24) & 0xFF);
            uint8_t sub_class  = (uint8_t)((cls >> 16) & 0xFF);
            uint8_t prog_if   = (uint8_t)((cls >>  8) & 0xFF);
            if (base_class == 0x0C && sub_class == 0x03 && prog_if == 0x20) {
                pci_bus = (uint8_t)b;
                pci_dev = d;
                found = 1;
            }
        }
    }

    if (!found) {
        /* Also try prog-if 0x10 (OHCI) — not supported but log it */
        for (uint16_t b = 0; b < 256; b++) {
            for (uint8_t d = 0; d < 32; d++) {
                uint32_t cls = pci_r32((uint8_t)b, d, 0, PCI_REG_CLASS);
                uint8_t base_class = (uint8_t)((cls >> 24) & 0xFF);
                uint8_t sub_class  = (uint8_t)((cls >> 16) & 0xFF);
                if (base_class == 0x0C && sub_class == 0x03) {
                    uint8_t prog = (uint8_t)((cls >> 8) & 0xFF);
                    kprintf("[USB] Found USB controller at %u:%u (prog-if 0x%02x, not EHCI)\n",
                            (unsigned)b, (unsigned)d, (unsigned)prog);
                }
            }
        }
        kprintf("[USB] No EHCI controller found\n");
        return -1;
    }

    kprintf("[USB] EHCI at PCI %u:%u\n", (unsigned)pci_bus, (unsigned)pci_dev);

    /* Enable bus mastering + memory space */
    uint32_t cmd32 = pci_r32(pci_bus, pci_dev, 0, PCI_REG_CMD);
    pci_w32(pci_bus, pci_dev, 0, PCI_REG_CMD,
            cmd32 | PCI_CMD_MASTER | PCI_CMD_MEM);

    /* Read BAR0 (memory-mapped) */
    uint32_t bar0 = pci_r32(pci_bus, pci_dev, 0, PCI_REG_BAR0);
    if (!(bar0 & 0x01)) {
        /* Memory-mapped I/O */
        g_ehci_mmio = (volatile uint8_t *)(uintptr_t)(bar0 & ~0x0Fu);
    } else {
        kprintf("[USB] BAR0 is I/O — EHCI requires memory-mapped\n");
        return -2;
    }

    g_irq = pci_r8(pci_bus, pci_dev, 0, PCI_REG_INTLINE);
    kprintf("[USB] MMIO base: %p  IRQ: %u\n", (void *)g_ehci_mmio, (unsigned)g_irq);

    /* Read capability length */
    g_op_off = (uint32_t)*((volatile uint8_t *)g_ehci_mmio + EHCI_CAPLENGTH);
    kprintf("[USB] CAPLENGTH: %u  operational base offset: 0x%x\n",
            (unsigned)g_op_off, (unsigned)g_op_off);

    /* Initialize EHCI */
    if (ehci_init() < 0) return -3;

    /* Enumerate USB devices */
    if (usb_enumerate() < 0) {
        kprintf("[USB] No keyboard found — driver will keep polling\n");
        /* Don't fail — hot-plug support: keep polling */
    }

    /* Register PIT hook for periodic polling */
    pit_set_hook2(usb_kbd_tick);

    return 0;
}

static void usb_kbd_remove(void) {
    g_kbd_found = 0;
    if (g_ehci_mmio) {
        /* Stop the controller */
        uint32_t cmd = ehci_op_r32(EHCI_USBCMD);
        cmd &= ~EHCI_CMD_RUNSTOP;
        ehci_op_w32(EHCI_USBCMD, cmd);
    }
    kprintf("[USB] Keyboard driver removed\n");
}

/* ── Driver registration ─────────────────────────────────────────────────── */

const driver_ops_t driver_entry = {
    .name   = "usb-keyboard",
    .desc   = "USB HID keyboard (EHCI)",
    .init   = usb_kbd_init,
    .remove = usb_kbd_remove,
};
