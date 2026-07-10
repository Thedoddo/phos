#pragma once
#include <stdint.h>

#define ETH_ALEN 6

typedef struct netif {
    uint8_t mac[ETH_ALEN];
    uint32_t ip_addr;     /* Our IPv4 address (e.g. 10.0.2.15) */
    uint32_t gateway_ip;  /* Gateway IPv4 address */
    uint8_t  gateway_mac[ETH_ALEN];
    int      gateway_mac_valid;

    /* Driver transmits a raw ethernet frame */
    int (*tx_func)(const uint8_t *data, uint16_t len);
} netif_t;

/* Register a network interface with the kernel */
void netif_register(netif_t *ni);

/* Return the default network interface */
netif_t *netif_get_default(void);

/* Driver calls this when an Ethernet frame is received */
void net_rx(netif_t *ni, const uint8_t *frame, uint16_t len);

/* Common big-endian helpers */
static inline uint16_t net_rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}
static inline uint32_t net_rd32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
         | ((uint32_t)p[2] <<  8) |  (uint32_t)p[3];
}
static inline void net_wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static inline void net_wr32(uint8_t *p, uint32_t v) {
    p[0]=(uint8_t)(v>>24); p[1]=(uint8_t)(v>>16);
    p[2]=(uint8_t)(v>>8);  p[3]=(uint8_t)v;
}

uint16_t net_cksum(const uint8_t *data, uint16_t len);
