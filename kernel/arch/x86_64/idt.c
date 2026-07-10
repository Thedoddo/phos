#include <kernel.h>
#include <arch/gdt.h>
#include <arch/idt.h>
#include <sched/sched.h>

/* ── IDT entry (64-bit gate descriptor, 16 bytes) ────────────────────────── */
typedef struct {
    uint16_t offset_lo;
    uint16_t selector;
    uint8_t  ist;
    uint8_t  type_attr;
    uint16_t offset_mid;
    uint32_t offset_hi;
    uint32_t reserved;
} __attribute__((packed)) idt_entry_t;

typedef struct {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed)) idtr_t;

/* ── Interrupt stub prototypes (generated in idt.asm) ───────────────────── */
#define DECLARE_STUB(n) extern void isr_stub_##n(void);
DECLARE_STUB(0)  DECLARE_STUB(1)  DECLARE_STUB(2)  DECLARE_STUB(3)
DECLARE_STUB(4)  DECLARE_STUB(5)  DECLARE_STUB(6)  DECLARE_STUB(7)
DECLARE_STUB(8)  DECLARE_STUB(9)  DECLARE_STUB(10) DECLARE_STUB(11)
DECLARE_STUB(12) DECLARE_STUB(13) DECLARE_STUB(14) DECLARE_STUB(15)
DECLARE_STUB(16) DECLARE_STUB(17) DECLARE_STUB(18) DECLARE_STUB(19)
DECLARE_STUB(20) DECLARE_STUB(21) DECLARE_STUB(22) DECLARE_STUB(23)
DECLARE_STUB(24) DECLARE_STUB(25) DECLARE_STUB(26) DECLARE_STUB(27)
DECLARE_STUB(28) DECLARE_STUB(29) DECLARE_STUB(30) DECLARE_STUB(31)
DECLARE_STUB(32) DECLARE_STUB(33) DECLARE_STUB(34) DECLARE_STUB(35)
DECLARE_STUB(36) DECLARE_STUB(37) DECLARE_STUB(38) DECLARE_STUB(39)
DECLARE_STUB(40) DECLARE_STUB(41) DECLARE_STUB(42) DECLARE_STUB(43)
DECLARE_STUB(44) DECLARE_STUB(45) DECLARE_STUB(46) DECLARE_STUB(47)

static void (*stub_table[48])(void) = {
    isr_stub_0,  isr_stub_1,  isr_stub_2,  isr_stub_3,
    isr_stub_4,  isr_stub_5,  isr_stub_6,  isr_stub_7,
    isr_stub_8,  isr_stub_9,  isr_stub_10, isr_stub_11,
    isr_stub_12, isr_stub_13, isr_stub_14, isr_stub_15,
    isr_stub_16, isr_stub_17, isr_stub_18, isr_stub_19,
    isr_stub_20, isr_stub_21, isr_stub_22, isr_stub_23,
    isr_stub_24, isr_stub_25, isr_stub_26, isr_stub_27,
    isr_stub_28, isr_stub_29, isr_stub_30, isr_stub_31,
    isr_stub_32, isr_stub_33, isr_stub_34, isr_stub_35,
    isr_stub_36, isr_stub_37, isr_stub_38, isr_stub_39,
    isr_stub_40, isr_stub_41, isr_stub_42, isr_stub_43,
    isr_stub_44, isr_stub_45, isr_stub_46, isr_stub_47,
};

/* ── Storage ─────────────────────────────────────────────────────────────── */
static idt_entry_t  idt[256];
static idtr_t       idtr;
static isr_handler_t handlers[256];

extern void idt_load(uint64_t idtr_addr);

/* ── Helpers ─────────────────────────────────────────────────────────────── */

static void idt_set_gate(uint8_t num, void (*handler)(void),
                         uint8_t type_attr, uint8_t ist) {
    uint64_t addr = (uint64_t)handler;
    idt[num].offset_lo  = (uint16_t)(addr & 0xFFFF);
    idt[num].selector   = GDT_KERNEL_CODE;
    idt[num].ist        = ist;
    idt[num].type_attr  = type_attr;
    idt[num].offset_mid = (uint16_t)((addr >> 16) & 0xFFFF);
    idt[num].offset_hi  = (uint32_t)(addr >> 32);
    idt[num].reserved   = 0;
}

/* ── PIC (8259A) remap ──────────────────────────────────────────────────── */

static void pic_remap(void) {
    /* Save masks */
    uint8_t m1 = inb(0x21);
    uint8_t m2 = inb(0xA1);

    /* ICW1: start init, expect ICW4 */
    outb(0x20, 0x11);  io_wait();
    outb(0xA0, 0x11);  io_wait();

    /* ICW2: new base vectors */
    outb(0x21, IRQ_BASE);       io_wait();  /* master IRQ0 → INT 32 */
    outb(0xA1, IRQ_BASE + 8);   io_wait();  /* slave  IRQ8 → INT 40 */

    /* ICW3: cascade */
    outb(0x21, 0x04);  io_wait();   /* master: slave on IRQ2 */
    outb(0xA1, 0x02);  io_wait();   /* slave: cascade identity */

    /* ICW4: 8086 mode */
    outb(0x21, 0x01);  io_wait();
    outb(0xA1, 0x01);  io_wait();

    /* Restore masks (all IRQs masked initially) */
    outb(0x21, m1);
    outb(0xA1, m2);
}

/* ── Public API ──────────────────────────────────────────────────────────── */

/* ── User-fault handler (#GP=13, #PF=14) ─────────────────────────────────── */
/* If the fault came from ring-3, kill the faulting task gracefully.
 * If from ring-0, kernel_panic (nothing safe to do). */
static void isr_user_fault(interrupt_frame_t *frame) {
    if ((frame->cs & 3) == 3) {
        /* Ring-3 fault: log and kill the process */
        uint64_t cr2 = 0;
        if (frame->isr_num == 14)
            __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
        kprintf("[FAULT] #%s in '%s' (tid %u)  rip=0x%llx  err=0x%llx  cr2=0x%llx\n",
                frame->isr_num == 14 ? "PF" : "GP",
                sched_current()->name,
                (unsigned)sched_current()->tid,
                (unsigned long long)frame->rip,
                (unsigned long long)frame->error_code,
                (unsigned long long)cr2);
        sched_exit(); /* noreturn: kills task, switches to next */
    }
    /* Ring-0 fault: hard panic */
    uint64_t cr2 = 0;
    if (frame->isr_num == 14)
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    kernel_panic_ext(frame, "CPU exception #%llu (%s) err=0x%llx rip=0x%llx cr2=0x%llx",
                 (unsigned long long)frame->isr_num,
                 frame->isr_num == 14 ? "Page Fault" : "General Protection",
                 (unsigned long long)frame->error_code,
                 (unsigned long long)frame->rip,
                 (unsigned long long)cr2);
}

void idt_init(void) {
    pic_remap();

    /* Set interrupt gates for first 48 vectors */
    for (int i = 0; i < 48; i++)
        idt_set_gate((uint8_t)i, stub_table[i], 0x8E, 0);

    /* Remaining vectors: use stub_47 as a safe default no-op target */
    for (int i = 48; i < 256; i++)
        idt_set_gate((uint8_t)i, isr_stub_47, 0x8E, 0);

    /* Register user-fault handlers — graceful kill instead of panic */
    idt_set_handler(13, isr_user_fault); /* #GP general protection */
    idt_set_handler(14, isr_user_fault); /* #PF page fault         */

    idtr.limit = (uint16_t)(sizeof(idt) - 1);
    idtr.base  = (uint64_t)&idt;
    idt_load((uint64_t)&idtr);
    
    /* Explicitly unmask cascade IRQ so slave PIC can deliver interrupts */
    pic_unmask(2);
}

void idt_set_handler(uint8_t num, isr_handler_t h) {
    handlers[num] = h;
}

void idt_set_gate_dpl3(uint8_t num, void (*stub)(void)) {
    /* 0xEE = 1110_1110: Present=1, DPL=3, Type=0xE (64-bit interrupt gate) */
    idt_set_gate(num, stub, 0xEE, 0);
}

/* Called from idt.asm */
void isr_dispatch(interrupt_frame_t *frame) {
    uint64_t num = frame->isr_num;

    if (handlers[num]) {
        handlers[num](frame);
        return;
    }

    if (num < 32) {
        /* Unhandled CPU exception — panic */
        static const char *names[] = {
            "Divide Error",        "Debug",             "NMI",
            "Breakpoint",          "Overflow",          "Bound Range",
            "Invalid Opcode",      "Device Not Avail",  "Double Fault",
            "Coprocessor Overrun", "Invalid TSS",       "Segment Not Present",
            "Stack Fault",         "General Protection","Page Fault",
            "Reserved",            "x87 FP Error",      "Alignment Check",
            "Machine Check",       "SIMD Exception",    "Virt Exception",
            "Control Protection",
        };
        const char *name = (num < 22) ? names[num] : "Reserved";
        uint64_t cr2 = 0;
        if (num == 14) __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
        kernel_panic_ext(frame, "CPU exception #%llu (%s)  err=0x%llx  rip=0x%llx  cr2=0x%llx",
                     num, name, frame->error_code, frame->rip, cr2);
    }

    /* Spurious IRQs — just acknowledge */
    if (num >= IRQ_BASE && num < IRQ_BASE + 16)
        pic_eoi((uint8_t)(num - IRQ_BASE));
}

void pic_eoi(uint8_t irq) {
    if (irq >= 8) outb(0xA0, 0x20);
    outb(0x20, 0x20);
}

void pic_unmask(uint8_t irq) {
    uint16_t port = (irq < 8) ? 0x21 : 0xA1;
    uint8_t  bit  = irq % 8;
    outb(port, inb(port) & (uint8_t)~(1u << bit));
}

void pic_mask(uint8_t irq) {
    uint16_t port = (irq < 8) ? 0x21 : 0xA1;
    uint8_t  bit  = irq % 8;
    outb(port, inb(port) | (uint8_t)(1u << bit));
}
