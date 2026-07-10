#pragma once
#include <stdint.h>

/* Saved register state pushed by our interrupt stubs */
typedef struct {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t isr_num, error_code;
    /* pushed by hardware */
    uint64_t rip, cs, rflags, rsp, ss;
} __attribute__((packed)) interrupt_frame_t;

/* IRQ base after PIC remap */
#define IRQ_BASE  32

void idt_init(void);

/* Register a handler for interrupt vector num */
typedef void (*isr_handler_t)(interrupt_frame_t *frame);
void idt_set_handler(uint8_t num, isr_handler_t handler);

/* Re-register a vector with DPL=3 (user-callable interrupt gate).
 * Use this for the syscall gate so ring-3 code can invoke it with int. */
void idt_set_gate_dpl3(uint8_t num, void (*stub)(void));

/* PIC helpers */
void pic_eoi(uint8_t irq);
void pic_unmask(uint8_t irq);
void pic_mask(uint8_t irq);
