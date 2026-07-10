#include <net/net.h>
#include <kernel.h>
#include <net/socket.h>

#define TCP_CLOSED      0
#define TCP_SYN_SENT    1
#define TCP_ESTABLISHED 2
#define TCP_FIN_WAIT    3

#define TCP_FLAG_FIN 0x01
#define TCP_FLAG_SYN 0x02
#define TCP_FLAG_RST 0x04
#define TCP_FLAG_PSH 0x08
#define TCP_FLAG_ACK 0x10

typedef struct {
    int state;
    uint32_t loc_ip;
    uint32_t rem_ip;
    uint16_t loc_port;
    uint16_t rem_port;
    uint32_t seq;
    uint32_t ack;
    int timeout;
    
    /* Simple RX buffer per socket */
    uint8_t rx_buf[65536];
    int rx_head;
    int rx_tail;
} tcp_sock_t;

#define MAX_SOCKS 8
static tcp_sock_t s_socks[MAX_SOCKS];
static uint16_t s_next_port = 49152;

static uint16_t tcp_cksum(uint32_t src_ip, uint32_t dst_ip, const uint8_t *seg, uint16_t seg_len) {
    uint8_t ph[12];
    net_wr32(ph + 0, src_ip); net_wr32(ph + 4, dst_ip);
    ph[8] = 0; ph[9] = IP_PROTO_TCP;
    net_wr16(ph + 10, seg_len);
    uint32_t sum = 0;
    for (int i = 0; i < 12; i += 2) sum += (uint32_t)((uint16_t)ph[i] << 8 | ph[i + 1]);
    for (uint16_t i = 0; i + 1 < seg_len; i += 2) sum += (uint32_t)((uint16_t)seg[i] << 8 | seg[i + 1]);
    if (seg_len & 1) sum += (uint32_t)seg[seg_len - 1] << 8;
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)~sum;
}

static void tcp_tx(netif_t *ni, tcp_sock_t *sk, uint8_t flags, const uint8_t *payload, uint16_t plen) {
    uint16_t tcp_len = 20 + plen;
    static uint8_t buf[1500];
    net_wr16(buf + 0, sk->loc_port);
    net_wr16(buf + 2, sk->rem_port);
    net_wr32(buf + 4, sk->seq);
    net_wr32(buf + 8, sk->ack);
    buf[12] = 0x50; /* 20 bytes doff */
    buf[13] = flags;
    net_wr16(buf + 14, 8192); /* rx win */
    buf[16] = 0; buf[17] = 0;
    net_wr16(buf + 18, 0);
    for (uint16_t i = 0; i < plen; i++) buf[20 + i] = payload[i];
    net_wr16(buf + 16, tcp_cksum(sk->loc_ip, sk->rem_ip, buf, tcp_len));
    
    ipv4_tx(ni, sk->rem_ip, IP_PROTO_TCP, buf, tcp_len);
}

void tcp_rx(netif_t *ni, uint32_t src_ip, const uint8_t *packet, uint16_t len) {
    if (len < 20) return;
    uint16_t src_port = net_rd16(packet + 0);
    uint16_t dst_port = net_rd16(packet + 2);
    uint32_t seq = net_rd32(packet + 4);
    uint8_t doff = (packet[12] >> 4) << 2;
    uint8_t flags = packet[13];
    if (doff < 20 || doff > len) return;
    
    tcp_sock_t *sk = 0;
    for (int i = 0; i < MAX_SOCKS; i++) {
        if (s_socks[i].state != TCP_CLOSED && s_socks[i].loc_port == dst_port && s_socks[i].rem_port == src_port && s_socks[i].rem_ip == src_ip) {
            sk = &s_socks[i]; break;
        }
    }
    if (!sk) return;
    
    if (flags & TCP_FLAG_RST) {
        sk->state = TCP_CLOSED; return;
    }
    
    uint16_t plen = len - doff;
    const uint8_t *data = packet + doff;
    
    if (sk->state == TCP_SYN_SENT) {
        if ((flags & (TCP_FLAG_SYN | TCP_FLAG_ACK)) != (TCP_FLAG_SYN | TCP_FLAG_ACK)) return;
        sk->ack = seq + 1;
        sk->state = TCP_ESTABLISHED;
        tcp_tx(ni, sk, TCP_FLAG_ACK, 0, 0);
    } else if (sk->state == TCP_ESTABLISHED) {
        if (plen > 0) {
            sk->ack = seq + plen;
            tcp_tx(ni, sk, TCP_FLAG_ACK, 0, 0);
            for (uint16_t i = 0; i < plen; i++) {
                int next = (sk->rx_head + 1) % 65536;
                if (next != sk->rx_tail) {
                    sk->rx_buf[sk->rx_head] = data[i];
                    sk->rx_head = next;
                }
            }
        }
        if (flags & TCP_FLAG_FIN) {
            sk->ack = seq + plen + 1;
            sk->state = TCP_FIN_WAIT;
            tcp_tx(ni, sk, TCP_FLAG_FIN | TCP_FLAG_ACK, 0, 0);
            sk->seq++;
        }
    } else if (sk->state == TCP_FIN_WAIT) {
        /* wait for close */
    }
}

void tcp_tick(void) {
    for (int i = 0; i < MAX_SOCKS; i++) {
        if (s_socks[i].state == TCP_SYN_SENT || s_socks[i].state == TCP_ESTABLISHED) {
            s_socks[i].timeout++;
            if (s_socks[i].timeout >= 1000) {
                s_socks[i].state = TCP_CLOSED;
            }
        }
    }
}

/* Sockets API Layer */
int sys_socket(int domain, int type, int protocol) {
    (void)domain; (void)protocol;
    if (type != SOCK_STREAM) return -1;
    for (int i = 0; i < MAX_SOCKS; i++) {
        if (s_socks[i].state == TCP_CLOSED) {
            s_socks[i].state = TCP_CLOSED; /* reserved */
            s_socks[i].rx_head = 0;
            s_socks[i].rx_tail = 0;
            return i + 100; /* fd offset */
        }
    }
    return -1;
}

int sys_connect(int sockfd, const sockaddr_in_t *addr, int addrlen) {
    (void)addrlen;
    int idx = sockfd - 100;
    if (idx < 0 || idx >= MAX_SOCKS) return -1;
    tcp_sock_t *sk = &s_socks[idx];
    netif_t *ni = netif_get_default();
    if (!ni) return -1;
    
    sk->loc_ip = ni->ip_addr;
    sk->rem_ip = addr->sin_addr;
    sk->loc_port = s_next_port++;
    sk->rem_port = addr->sin_port;
    sk->seq = 0xDEAD0001;
    sk->ack = 0;
    sk->state = TCP_SYN_SENT;
    sk->timeout = 0;
    sk->rx_head = 0;
    sk->rx_tail = 0;
    
    tcp_tx(ni, sk, TCP_FLAG_SYN, 0, 0);
    sk->seq++;
    
    /* block until connected or closed */
    while (sk->state == TCP_SYN_SENT) {
        asm volatile("hlt"); /* Yield/Wait for interrupt */
    }
    if (sk->state != TCP_ESTABLISHED) return -1;
    return 0;
}

int sys_send(int sockfd, const void *buf, int len, int flags) {
    (void)flags;
    int idx = sockfd - 100;
    if (idx < 0 || idx >= MAX_SOCKS) return -1;
    tcp_sock_t *sk = &s_socks[idx];
    if (sk->state != TCP_ESTABLISHED) return -1;
    
    netif_t *ni = netif_get_default();
    if (!ni) return -1;
    
    tcp_tx(ni, sk, TCP_FLAG_PSH | TCP_FLAG_ACK, (const uint8_t *)buf, len);
    sk->seq += len;
    return len;
}

int sys_recv(int sockfd, void *buf, int len, int flags) {
    (void)flags;
    int idx = sockfd - 100;
    if (idx < 0 || idx >= MAX_SOCKS) return -1;
    tcp_sock_t *sk = &s_socks[idx];
    
    uint8_t *dst = (uint8_t *)buf;
    int read = 0;
    
    while (read == 0) {
        while (sk->rx_tail != sk->rx_head && read < len) {
            dst[read++] = sk->rx_buf[sk->rx_tail];
            sk->rx_tail = (sk->rx_tail + 1) % 65536;
        }
        if (read > 0 || sk->state == TCP_CLOSED || sk->state == TCP_FIN_WAIT) {
            break;
        }
        asm volatile("hlt"); /* wait for data */
    }
    return read;
}

void sock_init(void) {
    for (int i = 0; i < MAX_SOCKS; i++) {
        s_socks[i].state = TCP_CLOSED;
    }
}
