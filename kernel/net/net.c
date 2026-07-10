#include <net/net.h>
#include <kernel.h>

static netif_t *s_default_ni = 0;

void netif_register(netif_t *ni) {
    if (!s_default_ni) {
        s_default_ni = ni;
        kprintf("[NET] Registered default interface %02x:%02x:%02x:%02x:%02x:%02x\n",
                ni->mac[0], ni->mac[1], ni->mac[2],
                ni->mac[3], ni->mac[4], ni->mac[5]);
    }
}

netif_t *netif_get_default(void) {
    return s_default_ni;
}

/* RFC 1071 ones-complement checksum */
uint16_t net_cksum(const uint8_t *data, uint16_t len) {
    uint32_t sum = 0;
    for (uint16_t i = 0; i + 1 < len; i += 2)
        sum += (uint32_t)((uint16_t)data[i] << 8 | data[i + 1]);
    if (len & 1) sum += (uint32_t)data[len - 1] << 8;
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)~sum;
}

void net_rx(netif_t *ni, const uint8_t *packet, uint16_t len) {
    if (len < 14) return;
    uint16_t etype = net_rd16(packet + 12);
    kprintf("[NET] RX: len=%u etype=0x%04x\n", len, etype);
    ethernet_rx(ni, packet, len);
}
