#include <drivers/vga.h>
#include <kernel.h>

#define VGA_WIDTH   80
#define VGA_HEIGHT  25
#define VGA_BUFFER  ((uint16_t *)PHYS_TO_VIRT(0xB8000))

static uint16_t *buf;
static int       col, row;
static uint8_t   attr;

static uint8_t make_attr(vga_color_t fg, vga_color_t bg) {
    return (uint8_t)((bg << 4) | (fg & 0x0F));
}

static void write_cell(int c, int r, char ch) {
    buf[r * VGA_WIDTH + c] = (uint16_t)((attr << 8) | (uint8_t)ch);
}

static void scroll(void) {
    for (int r = 1; r < VGA_HEIGHT; r++)
        for (int c = 0; c < VGA_WIDTH; c++)
            buf[(r-1)*VGA_WIDTH + c] = buf[r*VGA_WIDTH + c];
    for (int c = 0; c < VGA_WIDTH; c++)
        buf[(VGA_HEIGHT-1)*VGA_WIDTH + c] = (uint16_t)(attr << 8 | ' ');
    row = VGA_HEIGHT - 1;
}

/* Update hardware cursor position */
static void update_cursor(void) {
    uint16_t pos = (uint16_t)(row * VGA_WIDTH + col);
    /* VGA CRTC index/data registers */
    __asm__ volatile("outb %0, %1" : : "a"((uint8_t)0x0F), "Nd"((uint16_t)0x3D4));
    __asm__ volatile("outb %0, %1" : : "a"((uint8_t)(pos & 0xFF)), "Nd"((uint16_t)0x3D5));
    __asm__ volatile("outb %0, %1" : : "a"((uint8_t)0x0E), "Nd"((uint16_t)0x3D4));
    __asm__ volatile("outb %0, %1" : : "a"((uint8_t)(pos >> 8)), "Nd"((uint16_t)0x3D5));
}

void vga_init(void) {
    buf  = VGA_BUFFER;
    attr = make_attr(VGA_LIGHT_GREY, VGA_BLACK);
    col  = 0;
    row  = 0;
    vga_clear();
}

void vga_set_color(vga_color_t fg, vga_color_t bg) {
    attr = make_attr(fg, bg);
}

void vga_clear(void) {
    for (int r = 0; r < VGA_HEIGHT; r++)
        for (int c = 0; c < VGA_WIDTH; c++)
            buf[r * VGA_WIDTH + c] = (uint16_t)(attr << 8 | ' ');
    col = 0;
    row = 0;
    update_cursor();
}

void vga_putchar(char c) {
    if (c == '\n') {
        col = 0;
        if (++row >= VGA_HEIGHT) scroll();
    } else if (c == '\r') {
        col = 0;
    } else if (c == '\t') {
        col = (col + 8) & ~7;
        if (col >= VGA_WIDTH) {
            col = 0;
            if (++row >= VGA_HEIGHT) scroll();
        }
    } else if (c == '\b') {
        if (col > 0) {
            col--;
            write_cell(col, row, ' ');
        }
    } else {
        write_cell(col, row, c);
        if (++col >= VGA_WIDTH) {
            col = 0;
            if (++row >= VGA_HEIGHT) scroll();
        }
    }
    update_cursor();
}

void vga_puts(const char *s) {
    while (*s) vga_putchar(*s++);
}
