#pragma once
#include <stdint.h>

#define AF_INET     2
#define SOCK_STREAM 1
#define SOCK_DGRAM  2

typedef struct {
    uint16_t sin_family;
    uint16_t sin_port;
    uint32_t sin_addr;
} sockaddr_in_t;

/* Syscall numbers for sockets */
#define SYS_SOCKET  35
#define SYS_CONNECT 36
#define SYS_SEND    37
#define SYS_RECV    38
#define SYS_GETHOSTBYNAME 39
