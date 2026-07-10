/* rtl8139_drv.c — Realtek RTL8139 10/100 NIC loadable driver for phOS
 * Refactored to use kernel/net/ subsystem.
 */

#include <drivers/driver.h>
#include <arch/idt.h>
#include <kernel.h>
#include <net/net.h>

extern int   kprintf(const char *fmt, ...);
extern void *pmm_alloc_pages(int n);
extern void  pmm_free_pages(void *ptr, int n);
extern void  idt_set_handler(uint8_t num, isr_handler_t h);
extern void  pic_eoi(uint8_t irq);
extern void  pic_unmask(uint8_t irq);
extern void  pic_mask(uint8_t irq);
extern void  pit_set_hook2(void (*fn)(void));

#define PCI_ADDR        0xCF8
#define PCI_DATA        0xCFC
#define PCI_REG_VID     0x00
#define PCI_REG_CMD     0x04
#define PCI_REG_BAR0    0x10
#define PCI_REG_INTLINE 0x3C
#define PCI_CMD_IO      0x0001
#define PCI_CMD_MASTER  0x0004

static uint32_t pci_r32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) {
    outl(PCI_ADDR, (1u << 31) | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) | ((uint32_t)fn << 8) | (off & 0xFC));
    return inl(PCI_DATA);
}
static uint16_t pci_r16(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) { return (uint16_t)(pci_r32(bus, dev, fn, off & ~3u) >> ((off & 2u) * 8u)); }
static uint8_t pci_r8(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) { return (uint8_t)(pci_r32(bus, dev, fn, off & ~3u) >> ((off & 3u) * 8u)); }
static void pci_w32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint32_t v) {
    outl(PCI_ADDR, (1u << 31) | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) | ((uint32_t)fn << 8) | (off & 0xFC));
    outl(PCI_DATA, v);
}

#define R_IDR0      0x00
#define R_MAR0      0x08
#define R_TSD0      0x10
#define R_TSAD0     0x20
#define R_RBSTART   0x30
#define R_CR        0x37
#define R_CAPR      0x38
#define R_IMR       0x3C
#define R_ISR       0x3E
#define R_TCR       0x40
#define R_RCR       0x44
#define R_9346CR    0x50
#define R_CONFIG1   0x52

#define CR_RST      0x10
#define CR_RE       0x08
#define CR_TE       0x04
#define CR_BUFE     0x01

#define INT_ROK     0x0001
#define INT_RER     0x0002
#define INT_TOK     0x0004
#define INT_TER     0x0008
#define INT_RXOVW   0x0010
#define INT_ALL     (INT_ROK | INT_RER | INT_TOK | INT_TER | INT_RXOVW)

#define TSD_OWN     (1u << 13)
#define RCR_VAL     (0x0Fu | (1u << 7) | (6u << 8))
#define TCR_VAL     ((6u << 8) | (3u << 24))

#define RX_PAGES    3
#define RX_SIZE     (RX_PAGES * 4096)
#define TX_PAGES    1
#define TX_DESCS    4
#define ETH_MINLEN  60

static uint16_t  g_iobase;
static uint8_t   g_irq;
static uint8_t  *g_rx_buf;
static uint8_t  *g_tx_buf[TX_DESCS];
static int       g_tx_idx;

static netif_t g_ni;

int rtl8139_send(const uint8_t *data, uint16_t len) {
    if (!g_iobase || len > 1514u) return -1;
    int idx = g_tx_idx;
    g_tx_idx = (g_tx_idx + 1) & 3;

    int spin = 200000;
    while (!(inl(g_iobase + R_TSD0 + (uint16_t)(idx * 4)) & TSD_OWN)) {
        if (--spin == 0) return -2;
    }

    uint8_t *buf = g_tx_buf[idx];
    for (uint16_t i = 0; i < len; i++) buf[i] = data[i];
    if (len < ETH_MINLEN) {
        for (uint16_t i = len; i < ETH_MINLEN; i++) buf[i] = 0;
        len = ETH_MINLEN;
    }

    outl(g_iobase + R_TSAD0 + (uint16_t)(idx * 4), (uint32_t)VIRT_TO_PHYS(buf));
    outl(g_iobase + R_TSD0  + (uint16_t)(idx * 4), (uint32_t)len & 0x1FFFu);
    
    int check_spin = 0;
    while (!(inl(g_iobase + R_TSD0 + (uint16_t)(idx * 4)) & TSD_OWN) && check_spin < 100000) {
        check_spin++;
    }
    kprintf("[RTL] send: len=%d idx=%d spin=%d TSD=0x%08x ISR=0x%04x IRQ=%d\n", 
            len, idx, check_spin, 
            inl(g_iobase + R_TSD0 + (uint16_t)(idx * 4)), 
            inw(g_iobase + R_ISR), g_irq);
            
    return 0;
}

static void rx_drain(void) {
    while (!(inb(g_iobase + R_CR) & CR_BUFE)) {
        uint16_t capr = (uint16_t)(inw(g_iobase + R_CAPR) + 16u);
        uint32_t off  = (uint32_t)capr % (uint32_t)RX_SIZE;

        uint16_t pkt_status = *(const uint16_t *)(g_rx_buf + off);
        uint16_t pkt_len    = *(const uint16_t *)(g_rx_buf + off + 2);
        
        kprintf("[RTL] RX pkts: status=0x%04x len=%u off=%u\n", pkt_status, pkt_len, off);

        if (!(pkt_status & 0x0001)) break;

        uint16_t data_len = pkt_len - 4u;
        const uint8_t *p  = g_rx_buf + off + 4;
        
        net_rx(&g_ni, p, data_len);

        uint16_t next = (uint16_t)(((capr + 4u + pkt_len + 3u) & ~3u) - 16u);
        outw(g_iobase + R_CAPR, next);
    }
}

static void rtl8139_isr(interrupt_frame_t *frame) {
    (void)frame;
    uint16_t isr = inw(g_iobase + R_ISR);
    outw(g_iobase + R_ISR, isr);
    kprintf("[RTL] ISR fired: 0x%04x\n", isr);
    if (isr & (INT_ROK | INT_RXOVW)) rx_drain();
    pic_eoi(g_irq);
}

static void net_timer_tick(void) {
    tcp_tick();
}

static int rtl8139_init(void) {
    uint8_t pci_bus = 0, pci_dev = 0;
    int found = 0;
    for (uint16_t b = 0; b < 256 && !found; b++) {
        for (uint8_t d = 0; d < 32 && !found; d++) {
            uint32_t id = pci_r32((uint8_t)b, d, 0, PCI_REG_VID);
            if ((id & 0xFFFFu) == 0x10ECu && ((id >> 16) & 0xFFFFu) == 0x8139u) {
                pci_bus = (uint8_t)b; pci_dev = d; found = 1;
            }
        }
    }
    if (!found) return -1;

    uint32_t cmd32 = pci_r32(pci_bus, pci_dev, 0, PCI_REG_CMD);
    /* Enable IO/Master, clear Interrupt Disable (bit 10) */
    pci_w32(pci_bus, pci_dev, 0, PCI_REG_CMD, (cmd32 & 0xFFFF0000u) | ((cmd32 & 0xFFFFu) & ~(1u << 10) | PCI_CMD_IO | PCI_CMD_MASTER));

    g_iobase = (uint16_t)(pci_r32(pci_bus, pci_dev, 0, PCI_REG_BAR0) & 0xFFFCu);
    g_irq    = pci_r8 (pci_bus, pci_dev, 0, PCI_REG_INTLINE);

    outb(g_iobase + R_CR, CR_RST);
    int spin = 0;
    while ((inb(g_iobase + R_CR) & CR_RST) && spin < 1000000) spin++;
    if (spin == 1000000) return -2;

    for (int i = 0; i < 6; i++) g_ni.mac[i] = inb(g_iobase + R_IDR0 + (uint16_t)i);
    
    g_ni.ip_addr = GUEST_IP;
    g_ni.gateway_ip = 0x0A000202UL;
    g_ni.gateway_mac_valid = 0;
    g_ni.tx_func = rtl8139_send;
    netif_register(&g_ni);

    void *rx_phys = pmm_alloc_pages(RX_PAGES);
    g_rx_buf = (uint8_t *)PHYS_TO_VIRT(rx_phys);
    if (!rx_phys) return -3;
    for (int i = 0; i < RX_PAGES * 4096; i++) g_rx_buf[i] = 0;

    for (int t = 0; t < TX_DESCS; t++) {
        void *tx_phys = pmm_alloc_pages(TX_PAGES);
        g_tx_buf[t] = (uint8_t *)PHYS_TO_VIRT(tx_phys);
    }

    outb(g_iobase + R_9346CR, 0xC0);
    outb(g_iobase + R_CONFIG1, 0x00);
    outl(g_iobase + R_MAR0,     0xFFFFFFFFu);
    outl(g_iobase + R_MAR0 + 4, 0xFFFFFFFFu);
    outl(g_iobase + R_RBSTART, (uint32_t)VIRT_TO_PHYS(g_rx_buf));
    outb(g_iobase + R_CR, CR_TE | CR_RE);
    outl(g_iobase + R_RCR, RCR_VAL);
    outl(g_iobase + R_TCR, TCR_VAL);
    outw(g_iobase + R_CAPR, 0xFFF0u);
    outb(g_iobase + R_9346CR, 0x00);

    outw(g_iobase + R_IMR, INT_ALL);
    idt_set_handler((uint8_t)(0x20u + g_irq), rtl8139_isr);
    pic_unmask(g_irq);

    pit_set_hook2(net_timer_tick);
    sock_init();
    
    /* Probe gateway */
    arp_request(&g_ni, g_ni.gateway_ip);

    return 0;
}

static void rtl8139_remove(void) {
    if (!g_iobase) return;
    pic_mask(g_irq);
    outw(g_iobase + R_IMR, 0);
    outb(g_iobase + R_CR, CR_RST);
}

const driver_ops_t driver_entry = {
    .name   = "rtl8139",
    .desc   = "Realtek RTL8139 10/100 NIC (modular)",
    .init   = rtl8139_init,
    .remove = rtl8139_remove,
};
