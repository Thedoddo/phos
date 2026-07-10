; switch.asm — cooperative context switch for phOS
;
; void task_switch(uint64_t *old_rsp [rdi], uint64_t new_rsp [rsi], uint64_t new_cr3 [rdx])
;
; Saves the callee-saved registers of the current task onto its stack and
; records the new stack pointer, then switches to the new task's stack,
; loads the new address space (CR3), and restores the next task's registers.
;
; CR3 is switched AFTER the stack switch so that the push/store of the
; current task's registers happens while the current task's CR3 is still
; active.  Once RSP points to the new task's kernel stack (which is always
; identity-mapped in every address space) it is safe to load the new CR3.
;
; Stack layout created for a brand-new task (see sched_spawn in sched.c):
;
;   [saved_rsp + 0]  r15
;   [saved_rsp + 8]  r14
;   [saved_rsp +16]  r13
;   [saved_rsp +24]  r12
;   [saved_rsp +32]  rbp
;   [saved_rsp +40]  rbx
;   [saved_rsp +48]  ret address  →  task_trampoline

bits 64
section .text

global task_switch
task_switch:
    ; ── save current task ────────────────────────────────────────────────────
    push    rbx
    push    rbp
    push    r12
    push    r13
    push    r14
    push    r15
    mov     [rdi], rsp      ; *old_rsp = rsp

    ; ── switch to next task's stack ──────────────────────────────────────────
    mov     rsp, rsi        ; rsp = new_rsp  (now on new task's kernel stack)

    ; ── switch address space (safe: new stack is mapped in new PML4) ─────────
    mov     cr3, rdx        ; load new CR3, flush TLB

    ; ── restore next task ────────────────────────────────────────────────────
    pop     r15
    pop     r14
    pop     r13
    pop     r12
    pop     rbp
    pop     rbx
    ret                     ; jumps to saved return address (task_trampoline
                            ; on first run, or back into sched_yield otherwise)
