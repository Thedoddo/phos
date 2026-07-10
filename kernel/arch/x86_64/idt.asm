[BITS 64]

extern isr_dispatch          ; C handler in idt.c
extern g_kernel_cr3          ; boot/kernel CR3, defined in sched.c

global idt_load

; =============================================================================
; Macro helpers
; =============================================================================

; Exception WITHOUT hardware error code — push dummy 0 to normalise frame
%macro ISR_NOERRCODE 1
global isr_stub_%1
isr_stub_%1:
    push 0
    push %1
    jmp  isr_common
%endmacro

; Exception WITH hardware error code — CPU already pushed it
%macro ISR_ERRCODE 1
global isr_stub_%1
isr_stub_%1:
    push %1
    jmp  isr_common
%endmacro

; =============================================================================
; CPU exception stubs (vectors 0–31)
; =============================================================================
ISR_NOERRCODE  0    ; #DE divide error
ISR_NOERRCODE  1    ; #DB debug
ISR_NOERRCODE  2    ; NMI
ISR_NOERRCODE  3    ; #BP breakpoint
ISR_NOERRCODE  4    ; #OF overflow
ISR_NOERRCODE  5    ; #BR bound range
ISR_NOERRCODE  6    ; #UD invalid opcode
ISR_NOERRCODE  7    ; #NM device not available
ISR_ERRCODE    8    ; #DF double fault
ISR_NOERRCODE  9    ; coprocessor segment overrun (legacy)
ISR_ERRCODE   10    ; #TS invalid TSS
ISR_ERRCODE   11    ; #NP segment not present
ISR_ERRCODE   12    ; #SS stack fault
ISR_ERRCODE   13    ; #GP general protection
ISR_ERRCODE   14    ; #PF page fault
ISR_NOERRCODE 15    ; reserved
ISR_NOERRCODE 16    ; #MF x87 FPU error
ISR_ERRCODE   17    ; #AC alignment check
ISR_NOERRCODE 18    ; #MC machine check
ISR_NOERRCODE 19    ; #XF SIMD exception
ISR_NOERRCODE 20
ISR_ERRCODE   21    ; #CP control protection
ISR_NOERRCODE 22
ISR_NOERRCODE 23
ISR_NOERRCODE 24
ISR_NOERRCODE 25
ISR_NOERRCODE 26
ISR_NOERRCODE 27
ISR_NOERRCODE 28
ISR_NOERRCODE 29
ISR_ERRCODE   30    ; #SX security exception
ISR_NOERRCODE 31

; =============================================================================
; IRQ stubs (vectors 32–47, after PIC remap)
; =============================================================================
%assign i 32
%rep 16
ISR_NOERRCODE i
%assign i i+1
%endrep

; =============================================================================
; Software interrupt stubs (vectors 48–255)
; =============================================================================
%assign i 48
%rep 208
ISR_NOERRCODE i
%assign i i+1
%endrep

; =============================================================================
; isr_common — shared handler body
;
; On entry (stack, low → high):
;   [RSP+0]   isr_num
;   [RSP+8]   error_code  (real or dummy 0)
;   [RSP+16]  RIP         ← pushed by hardware
;   [RSP+24]  CS
;   [RSP+32]  RFLAGS
;   [RSP+40]  RSP (old)
;   [RSP+48]  SS
; =============================================================================
isr_common:
    ; Save all general-purpose registers
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15

    ; Save the active CR3 (may be a user PML4) then switch to the kernel page
    ; tables so C handlers can access any kernel heap / WM data.
    ; g_kernel_cr3 lives in kernel BSS (0x100000 range), which every PML4 maps
    ; via the ring-0-only 0-2 MB huge page, so this load is always safe.
    mov  rax, cr3
    push rax                        ; [rsp] = saved CR3
    mov  rax, [rel g_kernel_cr3]    ; 0 until sched_init; skip switch if so
    test rax, rax
    jz   .no_cr3_switch
    mov  cr3, rax
.no_cr3_switch:

    ; rbp = pointer to r15 save (start of interrupt_frame_t), above saved CR3
    lea  rbp, [rsp + 8]
    and  rsp, ~0xF                  ; align to 16 bytes (SysV ABI)

    ; Pass pointer to saved register frame as first argument
    mov  rdi, rbp
    call isr_dispatch

    ; Restore stack to the saved CR3 slot
    lea  rsp, [rbp - 8]

    ; Restore the original CR3 (user PML4 or kernel CR3, same either way)
    pop  rax
    test rax, rax
    jz   .no_cr3_restore
    mov  cr3, rax
.no_cr3_restore:

    pop  r15
    pop  r14
    pop  r13
    pop  r12
    pop  r11
    pop  r10
    pop  r9
    pop  r8
    pop  rbp
    pop  rdi
    pop  rsi
    pop  rdx
    pop  rcx
    pop  rbx
    pop  rax

    ; Discard isr_num and error_code
    add  rsp, 16

    iretq

; =============================================================================
; idt_load(uint64_t idtr_addr)   [rdi = &idtr]
; =============================================================================
idt_load:
    lidt [rdi]
    ret
