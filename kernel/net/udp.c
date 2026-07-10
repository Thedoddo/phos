#include <net/net.h>
#include <kernel.h>

void udp_tx(netif_t *ni, uint32_t dst_ip, uint16_t src_port, uint16_t dst_port, const uint8_t *payload, uint16_t plen) {
    uint16_t udp_len = 8 + plen;
    static uint8_t buf[1500];
    net_wr16(buf + 0, src_port);
    net_wr16(buf + 2, dst_port);
    net_wr16(buf + 4, udp_len);
    net_wr16(buf + 6, 0); /* Checksum 0 = disabled */
    for (uint16_t i = 0; i < plen; i++) buf[8 + i] = payload[i];
    
    ipv4_tx(ni, dst_ip, IP_PROTO_UDP, buf, udp_len);
}

#define SLIRP_DNS       0x0A000203UL  /* 10.0.2.3 — QEMU user-mode DNS    */
#define DNS_PORT        53
#define DNS_SRC_PORT    12345

static uint32_t s_dns_result = 0;

void dns_query(const char *hostname) {
    netif_t *ni = netif_get_default();
    if (!ni) return;
    s_dns_result = 0;
    
    uint8_t pkt[256];
    uint16_t pos = 12;
    
    net_wr16(pkt + 0, 0x1337u);
    net_wr16(pkt + 2, 0x0100u);
    net_wr16(pkt + 4, 1);
    net_wr16(pkt + 6, 0); net_wr16(pkt + 8, 0); net_wr16(pkt + 10, 0);
    
    const char *p = hostname;
    while (*p && pos < 250) {
        const char *dot = p;
        while (*dot && *dot != '.') dot++;
        uint8_t lablen = (uint8_t)(dot - p);
        pkt[pos++] = lablen;
        for (uint8_t i = 0; i < lablen && pos < 253; i++) pkt[pos++] = (uint8_t)*p++;
        if (*p == '.') p++;
    }
    pkt[pos++] = 0;
    net_wr16(pkt + pos, 0x0001u); pos += 2;
    net_wr16(pkt + pos, 0x0001u); pos += 2;
    
    kprintf("[DNS] querying '%s'...\n", hostname);
    udp_tx(ni, SLIRP_DNS, DNS_SRC_PORT, DNS_PORT, pkt, pos);
}

uint32_t dns_get_result(void) {
    return s_dns_result;
}

static void handle_dns_response(const uint8_t *d, uint16_t len) {
    if (len < 12) return;
    if (net_rd16(d + 0) != 0x1337u) return;
    if (!(net_rd16(d + 2) & 0x8000u)) return;
    if (net_rd16(d + 2) & 0x000Fu) {
        kprintf("[DNS] error rcode\n");
        return;
    }
    uint16_t qdcount = net_rd16(d + 4);
    uint16_t ancount = net_rd16(d + 6);
    if (ancount == 0) return;
    uint16_t pos = 12;
    for (uint16_t q = 0; q < qdcount && pos < len; q++) {
        while (pos < len) {
            uint8_t l = d[pos++];
            if (l == 0) break;
            if ((l & 0xC0) == 0xC0) { pos++; break; }
            pos += l;
        }
        pos += 4;
    }
    for (uint16_t a = 0; a < ancount && pos + 10 <= len; a++) {
        if ((d[pos] & 0xC0) == 0xC0) pos += 2;
        else { while (pos < len) { uint8_t l=d[pos++]; if(!l) break; pos+=l; } }
        if (pos + 10 > len) break;
        uint16_t rtype = net_rd16(d + pos); pos += 2;
        pos += 2; pos += 4;
        uint16_t rdlen = net_rd16(d + pos); pos += 2;
        if (rtype == 1 && rdlen == 4 && pos + 4 <= len) {
            s_dns_result = net_rd32(d + pos);
            kprintf("[DNS] -> %u.%u.%u.%u\n", d[pos], d[pos+1], d[pos+2], d[pos+3]);
            break;
        }
        pos += rdlen;
    }
}

void udp_rx(netif_t *ni, uint32_t src_ip, const uint8_t *packet, uint16_t len) {
    (void)ni; (void)src_ip;
    if (len < 8) return;
    uint16_t src_port = net_rd16(packet + 0);
    uint16_t udp_len = net_rd16(packet + 4);
    if (udp_len < 8 || udp_len > len) return;
    
    if (src_port == DNS_PORT) {
        handle_dns_response(packet + 8, udp_len - 8);
    }
}
