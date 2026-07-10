#pragma once
#include <net/netif.h>

#define ETHERTYPE_ARP 0x0806
#define ETHERTYPE_IP  0x0800

/* QEMU user-mode guest IP: 10.0.2.15 */
#define GUEST_IP 0x0A00020FUL

/* Ethernet Layer */
void ethernet_rx(netif_t *ni, const uint8_t *frame, uint16_t len);
void ethernet_tx(netif_t *ni, const uint8_t *dst_mac, uint16_t ethertype, const uint8_t *payload, uint16_t plen);

/* IPv4 Layer */
#define IP_PROTO_ICMP 0x01
#define IP_PROTO_TCP  0x06
#define IP_PROTO_UDP  0x11

void ipv4_rx(netif_t *ni, const uint8_t *packet, uint16_t len);
void ipv4_tx(netif_t *ni, uint32_t dst_ip, uint8_t proto, const uint8_t *payload, uint16_t plen);

/* ARP */
void arp_rx(netif_t *ni, const uint8_t *packet, uint16_t len);
void arp_request(netif_t *ni, uint32_t target_ip);

/* UDP Layer */
void udp_rx(netif_t *ni, uint32_t src_ip, const uint8_t *packet, uint16_t len);
void udp_tx(netif_t *ni, uint32_t dst_ip, uint16_t src_port, uint16_t dst_port, const uint8_t *payload, uint16_t plen);

/* TCP Layer */
void tcp_rx(netif_t *ni, uint32_t src_ip, const uint8_t *packet, uint16_t len);
void tcp_tick(void); /* Called from timer to handle timeouts */

/* ICMP Ping */
void icmp_ping(uint32_t target_ip);
int icmp_get_reply(void);

/* DNS */
void dns_query(const char *hostname);
uint32_t dns_get_result(void);

/* Sockets */
void sock_init(void);
