#include <net/net.h>
#include <kernel.h>

static volatile int s_ping_reply = 0;

void icmp_ping(uint32_t target_ip) {
    netif_t *ni = netif_get_default();
    if (!ni) return;
    s_ping_reply = 0;
    
    static uint8_t req[64];
    req[0] = 8; /* ECHO_REQ */
    req[1] = 0; /* Code */
    req[2] = 0; req[3] = 0; /* Checksum */
    req[4] = 0; req[5] = 1; /* Identifier */
    req[6] = 0; req[7] = 1; /* Sequence */
    
    for (int i = 8; i < 64; i++) req[i] = (uint8_t)i;
    
    net_wr16(req + 2, net_cksum(req, 64));
    
    ipv4_tx(ni, target_ip, IP_PROTO_ICMP, req, 64);
}

int icmp_get_reply(void) {
    return s_ping_reply;
}

void ipv4_tx(netif_t *ni, uint32_t dst_ip, uint8_t proto, const uint8_t *payload, uint16_t plen) {
    if (!ni) return;
    if (!ni->gateway_mac_valid) {
        arp_request(ni, ni->gateway_ip);
        return; /* Drop this packet, but at least we asked for the MAC! */
    }
    uint16_t ip_total = 20 + plen;
    
    static uint8_t buf[1500];
    buf[0] = 0x45; buf[1] = 0;
    net_wr16(buf + 2, ip_total);
    net_wr16(buf + 4, 0x1337); /* id */
    net_wr16(buf + 6, 0x4000); /* flags: DF */
    buf[8] = 64; /* TTL */
    buf[9] = proto;
    net_wr16(buf + 10, 0);
    net_wr32(buf + 12, ni->ip_addr);
    net_wr32(buf + 16, dst_ip);
    net_wr16(buf + 10, net_cksum(buf, 20));
    
    for (uint16_t i = 0; i < plen; i++) buf[20 + i] = payload[i];
    
    uint8_t dst_mac[6];
    for (int i = 0; i < 6; i++) dst_mac[i] = ni->gateway_mac[i];
    
    /* Hack for QEMU SLIRP: 10.0.2.x has MAC 52:55:0a:00:02:0x */
    if ((dst_ip & 0x00FFFFFFu) == 0x0002000A) { /* 10.0.2.x */
        dst_mac[5] = (uint8_t)(dst_ip >> 24);
    }
    
    ethernet_tx(ni, dst_mac, ETHERTYPE_IP, buf, ip_total);
}

void ipv4_rx(netif_t *ni, const uint8_t *frame, uint16_t len) {
    const uint8_t *ip = frame + 14;
    uint8_t ihl = (ip[0] & 0x0F) << 2;
    if (ihl < 20 || 14 + ihl > len) return;
    
    uint16_t ip_total = net_rd16(ip + 2);
    if (14 + ip_total > len) return;
    
    uint8_t proto = ip[9];
    uint32_t src_ip = net_rd32(ip + 12);
    uint32_t dst_ip = net_rd32(ip + 16);
    
    const uint8_t *payload = ip + ihl;
    uint16_t plen = ip_total - ihl;
    
    if (proto == IP_PROTO_UDP) {
        udp_rx(ni, src_ip, payload, plen);
    } else if (proto == IP_PROTO_TCP) {
        tcp_rx(ni, src_ip, payload, plen);
    } else if (proto == IP_PROTO_ICMP && dst_ip == ni->ip_addr) {
        /* ICMP Echo Request -> Reply */
        if (plen >= 8 && payload[0] == 8 /* ECHO_REQ */ && payload[1] == 0) {
            static uint8_t reply[1500];
            for (uint16_t i = 0; i < plen; i++) reply[i] = payload[i];
            reply[0] = 0; /* ECHO_REPLY */
            reply[2] = 0; reply[3] = 0; /* cksum */
            net_wr16(reply + 2, net_cksum(reply, plen));
            ipv4_tx(ni, src_ip, IP_PROTO_ICMP, reply, plen);
        } else if (plen >= 8 && payload[0] == 0 /* ECHO_REPLY */) {
            kprintf("  Reply from %u.%u.%u.%u: bytes=%u\n",
                    (src_ip >> 24) & 0xFF, (src_ip >> 16) & 0xFF,
                    (src_ip >> 8) & 0xFF, src_ip & 0xFF, plen);
            s_ping_reply = 1;
        }
    }
}
