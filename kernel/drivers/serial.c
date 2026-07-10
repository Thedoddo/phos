#include <kernel.h>
#include <drivers/serial.h>

#define COM1_PORT  0x3F8

/* COM1 register offsets */
#define SERIAL_DATA     0
#define SERIAL_INT_EN   1
#define SERIAL_BAUD_LO  0   /* when DLAB=1 */
#define SERIAL_BAUD_HI  1   /* when DLAB=1 */
#define SERIAL_FIFO     2
#define SERIAL_LINE_CTL 3
#define SERIAL_MODEM    4
#define SERIAL_LINE_STS 5

void serial_init(void) {
    outb(COM1_PORT + SERIAL_INT_EN,   0x00);  /* disable interrupts        */
    outb(COM1_PORT + SERIAL_LINE_CTL, 0x80);  /* enable DLAB               */
    outb(COM1_PORT + SERIAL_BAUD_LO,  0x01);  /* divisor low  = 1 → 115200 */
    outb(COM1_PORT + SERIAL_BAUD_HI,  0x00);  /* divisor high = 0          */
    outb(COM1_PORT + SERIAL_LINE_CTL, 0x03);  /* 8 bits, no parity, 1 stop */
    outb(COM1_PORT + SERIAL_FIFO,     0xC7);  /* FIFO on, clear, 14-byte   */
    outb(COM1_PORT + SERIAL_MODEM,    0x0B);  /* RTS+DTR, IRQ enabled      */
}

static int tx_empty(void) {
    return inb(COM1_PORT + SERIAL_LINE_STS) & 0x20;
}

void serial_putchar(char c) {
    while (!tx_empty())
        ;
    outb(COM1_PORT + SERIAL_DATA, (uint8_t)c);
}

void serial_puts(const char *s) {
    while (*s) serial_putchar(*s++);
}

int serial_received(void) {
    return inb(COM1_PORT + SERIAL_LINE_STS) & 0x01;
}

char serial_getchar(void) {
    while (!serial_received())
        ;
    return (char)inb(COM1_PORT + SERIAL_DATA);
}
