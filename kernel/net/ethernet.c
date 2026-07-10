#include <net/net.h>
#include <kernel.h>

#define ARP_REQUEST 1
#define ARP_REPLY   2

void ethernet_tx(netif_t *ni, const uint8_t *dst_mac, uint16_t ethertype, const uint8_t *payload, uint16_t plen) {
    if (!ni || !ni->tx_func) return;
    uint16_t frame_len = 14 + plen;
    if (frame_len > 1514) return;
    
    static uint8_t buf[1520]; /* Warning: static buffers are not thread-safe. Single-threaded kernel for now */
    for (int i = 0; i < 6; i++) buf[i] = dst_mac[i];
    for (int i = 0; i < 6; i++) buf[6 + i] = ni->mac[i];
    net_wr16(buf + 12, ethertype);
    for (uint16_t i = 0; i < plen; i++) buf[14 + i] = payload[i];
    
    kprintf("[NET] TX: len=%u etype=0x%04x\n", frame_len, ethertype);
    ni->tx_func(buf, frame_len);
}

void ethernet_rx(netif_t *ni, const uint8_t *frame, uint16_t len) {
    if (len < 14) return;
    uint16_t etype = net_rd16(frame + 12);
    if (etype == ETHERTYPE_ARP) {
        arp_rx(ni, frame, len);
    } else if (etype == ETHERTYPE_IP) {
        ipv4_rx(ni, frame, len);
    }
}

void arp_request(netif_t *ni, uint32_t target_ip) {
    uint8_t req[28];
    net_wr16(req + 0, 1);    /* HTYPE = Ethernet */
    net_wr16(req + 2, 0x0800); /* PTYPE = IPv4 */
    req[4] = 6; req[5] = 4;  /* HLEN, PLEN */
    net_wr16(req + 6, ARP_REQUEST);
    for (int i = 0; i < 6; i++) req[8 + i] = ni->mac[i]; /* SHA */
    net_wr32(req + 14, ni->ip_addr);                     /* SPA */
    for (int i = 0; i < 6; i++) req[18 + i] = 0;         /* THA */
    net_wr32(req + 24, target_ip);                       /* TPA */
    
    uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    ethernet_tx(ni, bcast, ETHERTYPE_ARP, req, 28);
}

void arp_rx(netif_t *ni, const uint8_t *frame, uint16_t len) {
    if (len < 42) return;
    const uint8_t *arp = frame + 14;
    if (net_rd16(arp + 0) != 1 || net_rd16(arp + 2) != 0x0800) return;
    
    uint16_t oper = net_rd16(arp + 6);
    if (oper == ARP_REQUEST && net_rd32(arp + 24) == ni->ip_addr) {
        /* Reply to whoever asked */
        uint8_t reply[28];
        net_wr16(reply + 0, 1);
        net_wr16(reply + 2, 0x0800);
        reply[4] = 6; reply[5] = 4;
        net_wr16(reply + 6, ARP_REPLY);
        for (int i = 0; i < 6; i++) reply[8 + i] = ni->mac[i];
        net_wr32(reply + 14, ni->ip_addr);
        for (int i = 0; i < 6; i++) reply[18 + i] = frame[6 + i];
        net_wr32(reply + 24, net_rd32(arp + 14));
        
        ethernet_tx(ni, frame + 6, ETHERTYPE_ARP, reply, 28);
    } else if (oper == ARP_REPLY) {
        /* Learn MAC */
        uint32_t spa = net_rd32(arp + 14);
        if (spa == ni->gateway_ip && !ni->gateway_mac_valid) {
            for (int i = 0; i < 6; i++) ni->gateway_mac[i] = arp[8 + i];
            ni->gateway_mac_valid = 1;
            kprintf("[ARP] Gateway %u.%u.%u.%u is at %02x:%02x:%02x:%02x:%02x:%02x\n",
                (unsigned)(spa>>24)&0xFF, (unsigned)(spa>>16)&0xFF,
                (unsigned)(spa>>8)&0xFF,  (unsigned)(spa)&0xFF,
                arp[8], arp[9], arp[10], arp[11], arp[12], arp[13]);
        }
    }
}
