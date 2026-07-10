; setjmp.asm — x86-64 setjmp / longjmp for phOS user programs
;
; jmp_buf layout (8 × 8 = 64 bytes):
;   [0]  rbx
;   [8]  rbp
;   [16] r12
;   [24] r13
;   [32] r14
;   [40] r15
;   [48] rsp   (value at call site, i.e. points at the return address)
;   [56] ret   (return address saved from [rsp])

bits 64
section .text

global setjmp
global longjmp

; int setjmp(jmp_buf env)      env = rdi
setjmp:
    mov  [rdi +  0], rbx
    mov  [rdi +  8], rbp
    mov  [rdi + 16], r12
    mov  [rdi + 24], r13
    mov  [rdi + 32], r14
    mov  [rdi + 40], r15
    mov  [rdi + 48], rsp          ; save stack pointer at call site
    mov  rax, [rsp]               ; read return address
    mov  [rdi + 56], rax
    xor  eax, eax                 ; first-time return value = 0
    ret

; void longjmp(jmp_buf env, int val)    env = rdi,  val = esi
longjmp:
    mov  rbx, [rdi +  0]
    mov  rbp, [rdi +  8]
    mov  r12, [rdi + 16]
    mov  r13, [rdi + 24]
    mov  r14, [rdi + 32]
    mov  r15, [rdi + 40]
    mov  rsp, [rdi + 48]          ; restore caller's stack frame
    ; prepare return value: 0 → 1 (setjmp never returns 0 via longjmp)
    mov  eax, esi
    test eax, eax
    jnz  .nonzero
    mov  eax, 1
.nonzero:
    ; jump to saved return address — looks like setjmp returning a second time
    jmp  qword [rdi + 56]
