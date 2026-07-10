[BITS 64]

global enter_ring3

; =============================================================================
; enter_ring3(uint64_t rip, uint64_t rsp)
;   rdi = user-mode RIP (ELF entry point)
;   rsi = user-mode RSP (top of user stack)
;
; Drops to CPL=3 via IRETQ.  Never returns.
;
; GDT selectors:
;   GDT_USER_CODE = 0x18  →  ring-3 selector = 0x18 | 3 = 0x1B
;   GDT_USER_DATA = 0x20  →  ring-3 selector = 0x20 | 3 = 0x23
; =============================================================================

enter_ring3:
    ; Load user-mode data selectors into segment registers BEFORE iretq
    mov  ax, 0x23       ; user data | RPL=3
    mov  ds, ax
    mov  es, ax
    mov  fs, ax
    mov  gs, ax

    ; Build the 5-word IRETQ frame on the kernel stack (top → bottom):
    ;   [RSP+32]  SS
    ;   [RSP+24]  RSP (user)
    ;   [RSP+16]  RFLAGS
    ;   [RSP+8]   CS
    ;   [RSP+0]   RIP   ← RSP here after 5 pushes
    push 0x23           ; SS  = user data | 3
    push rsi            ; RSP = user stack top
    pushfq
    pop  rax
    or   rax, (1 << 9)  ; IF=1  (enable interrupts in user mode)
    and  rax, ~(3 << 12) ; IOPL=0
    push rax            ; RFLAGS
    push 0x1B           ; CS  = user code | 3
    push rdi            ; RIP = entry point

    iretq               ; → ring 3, never returns here
