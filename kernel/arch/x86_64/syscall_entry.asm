; syscall_entry.asm — SYSCALL instruction entry point for Linux-ABI programs
;
; The x86-64 SYSCALL instruction:
;   - Saves RIP → RCX, RFLAGS → R11, then clears RFLAGS & SFMASK
;   - Sets CS/SS from STAR MSR, jumps to LSTAR MSR (this stub)
;   - Does NOT switch stack, does NOT switch CR3
;
; Register convention on entry:
;   RAX = syscall number
;   RDI = arg0,  RSI = arg1,  RDX = arg2,  R10 = arg3,  R8 = arg4,  R9 = arg5
;   RCX = user RIP (saved by SYSCALL),  R11 = user RFLAGS (saved by SYSCALL)
;   RSP = user RSP (unchanged)
;   Interrupts are OFF (SFMASK cleared IF)
;
; We build a synthetic interrupt_frame_t on the kernel stack and call
; linux_syscall_dispatch(frame*).  On return we IRETQ back to user.
; This avoids SYSRET entirely, sidestepping the GDT layout constraint.
;
; interrupt_frame_t layout (low → high addresses, matching idt.h):
;   r15 r14 r13 r12 r11 r10 r9 r8   (offset 0..56)
;   rbp rdi rsi rdx rcx rbx rax      (offset 64..112)
;   isr_num  error_code               (offset 120..128)
;   rip cs rflags rsp ss              (offset 136..168)

[BITS 64]

global  syscall_entry

extern  linux_syscall_dispatch
extern  g_kernel_cr3
extern  g_syscall_kernel_rsp        ; defined in gdt.c, updated each task switch

section .bss
align 8
_sc_user_rsp:          resq 1       ; saved user RSP
_sc_user_cr3:          resq 1       ; saved user CR3
_sc_save_rax:          resq 1       ; temporary RAX save (syscall nr)

section .text
syscall_entry:
    ; ── Step 1: save user CR3, switch to kernel CR3 ──────────────────────
    ; We clobber RAX/RDX here but will restore from saves.
    mov  [rel _sc_save_rax], rax    ; save syscall number before clobbering rax

    mov  rax, cr3
    mov  [rel _sc_user_cr3], rax
    mov  rax, [rel g_kernel_cr3]
    test rax, rax
    jz   .no_cr3_in
    mov  cr3, rax
.no_cr3_in:

    ; ── Step 2: switch to kernel stack ───────────────────────────────────
    mov  [rel _sc_user_rsp], rsp
    mov  rsp, [rel g_syscall_kernel_rsp]

    ; ── Step 3: restore syscall number ───────────────────────────────────
    mov  rax, [rel _sc_save_rax]

    ; ── Step 4: build IRETQ frame on kernel stack ────────────────────────
    ; Push in the order the CPU expects for IRETQ (SS first = highest addr):
    push 0x23                           ; SS  = GDT_USER_DATA | 3
    push qword [rel _sc_user_rsp]       ; user RSP
    push r11                            ; user RFLAGS (saved by SYSCALL)
    push 0x1B                           ; CS  = GDT_USER_CODE | 3
    push rcx                            ; user RIP (saved by SYSCALL)
    ; Fake isr_num / error_code so the layout matches interrupt_frame_t
    push 128                            ; isr_num = INT 0x80 vector
    push 0                              ; error_code = 0

    ; ── Step 5: push GPRs in isr_common order (rax first, r15 last) ──────
    ; After all pushes RSP points at r15 → that is our frame pointer.
    push rax    ; syscall number (frame->rax)
    push rbx
    push rcx    ; user RIP copy  (frame->rcx)
    push rdx    ; arg2           (frame->rdx)
    push rsi    ; arg1           (frame->rsi)
    push rdi    ; arg0           (frame->rdi)
    push rbp
    push r8     ; arg4           (frame->r8)
    push r9     ; arg5           (frame->r9)
    push r10    ; arg3           (frame->r10)
    push r11    ; user RFLAGS copy (frame->r11)
    push r12
    push r13
    push r14
    push r15

    ; ── Step 6: call C dispatcher ─────────────────────────────────────────
    ; SysV ABI: first arg in RDI = frame pointer (= current RSP = &r15 save)
    ; After 22 pushes (5 iretq + 2 fake + 15 gpr = 22 × 8 = 176 bytes):
    ;   if kernel stack was 16-byte aligned, RSP is still 16-byte aligned → call OK.
    mov  rdi, rsp                   ; frame* = &r15 on stack
    call linux_syscall_dispatch     ; may modify frame->rax (return value)

    ; ── Step 7: pop GPRs ─────────────────────────────────────────────────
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
    pop  rax        ; return value (frame->rax written by dispatcher)

    ; Discard isr_num and error_code
    add  rsp, 16

    ; ── Step 8: restore user CR3 before returning ────────────────────────
    ; We must not clobber RAX (return value).  R11 is safe: it will be
    ; overwritten by IRETQ from the RFLAGS slot on the stack.
    mov  r11, rax                   ; stash return value
    mov  rax, [rel _sc_user_cr3]
    test rax, rax
    jz   .no_cr3_out
    mov  cr3, rax
.no_cr3_out:
    mov  rax, r11                   ; restore return value

    ; ── Step 9: return to user via IRETQ ─────────────────────────────────
    ; Stack now holds: [RIP | CS | RFLAGS | user_RSP | SS]
    iretq
