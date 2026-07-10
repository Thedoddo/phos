[BITS 64]

global gdt_flush
global tss_flush

; =============================================================================
; gdt_flush(uint64_t gdtr_addr)   [rdi = &gdtr]
;   Load the new GDT and reload all segment registers.
; =============================================================================
gdt_flush:
    lgdt [rdi]

    ; Reload CS via a far return (can't use far-jmp directly in 64-bit mode)
    push 0x08               ; kernel code selector
    lea  rax, [rel .reload]
    push rax
    retfq                   ; pops RIP then CS

.reload:
    mov  ax, 0x10           ; kernel data selector
    mov  ds, ax
    mov  es, ax
    mov  fs, ax
    mov  gs, ax
    mov  ss, ax
    ret

; =============================================================================
; tss_flush()
;   Load the TSS descriptor into the task register.
;   TSS selector is 0x28 (index 5 in GDT, RPL=0).
; =============================================================================
tss_flush:
    mov  ax, 0x28
    ltr  ax
    ret
