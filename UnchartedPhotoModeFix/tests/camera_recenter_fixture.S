.intel_syntax noprefix
.section .rdata,"dr"
.p2align 4
.Lvector:
    .quad 0x0123456789abcdef,0xfedcba9876543210
.text
.globl camera_recenter_fixture
camera_recenter_fixture:
    push r12
    push r14
    push r15
    mov r15, rcx
    mov r12, r8
    xor r14d, r14d
    movdqu xmm0, XMMWORD PTR [rip + .Lvector]
    movdqu xmm1, xmm0
    movdqu xmm2, xmm0
    movdqu xmm3, xmm0
    movdqu xmm4, xmm0
    movdqu xmm5, xmm0
    movabs rax, 0x1234567890abcdef
    movabs r11, 0xfedcba0987654321
    stc
    call rdx
    mov QWORD PTR [r12 + 8], rax
    mov QWORD PTR [r12 + 16], r11
    pushfq
    pop QWORD PTR [r12 + 24]
    movdqu XMMWORD PTR [r12 + 32], xmm0
    movdqu XMMWORD PTR [r12 + 48], xmm1
    movdqu XMMWORD PTR [r12 + 64], xmm2
    movdqu XMMWORD PTR [r12 + 80], xmm3
    movdqu XMMWORD PTR [r12 + 96], xmm4
    movdqu XMMWORD PTR [r12 + 112], xmm5
    pop r15
    pop r14
    pop r12
    ret
