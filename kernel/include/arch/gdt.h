#pragma once
#include <stdint.h>

/* GDT selector indices (byte offsets into GDT) */
#define GDT_KERNEL_CODE  0x08
#define GDT_KERNEL_DATA  0x10
#define GDT_USER_CODE    0x18   /* ring-3 code  (use 0x1B = 0x18|3 for iretq) */
#define GDT_USER_DATA    0x20   /* ring-3 data  (use 0x23 = 0x20|3 for iretq) */
#define GDT_TSS          0x28   /* occupies two 8-byte slots */

void gdt_init(void);

/* Enable the SYSCALL instruction (EFER.SCE) and configure LSTAR/STAR/SFMASK.
 * Must be called after gdt_init(). */
void gdt_syscall_init(void);

/* Update TSS.RSP0 — called on every task switch so ring-3 interrupts land
 * on the correct kernel stack. */
void gdt_set_kernel_stack(uint64_t rsp);
