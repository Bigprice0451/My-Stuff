.intel_syntax noprefix
.section .rdata,"dr"
.p2align 4
.Lsentinel:
    .quad 0x0123456789abcdef,0xfedcba9876543210
.text
.globl shadow_resolution_fixture
shadow_resolution_fixture:
    push r12
    push r13
    push r14
    mov r13, rcx
    mov r14, rdx
    mov r12, r8
    movdqu xmm0, XMMWORD PTR [rip + .Lsentinel]
    movdqu xmm1, xmm0
    movdqu xmm2, xmm0
    movdqu xmm3, xmm0
    movdqu xmm4, xmm0
    movdqu xmm5, xmm0
    movss xmm2, DWORD PTR [r14]
    movss xmm3, DWORD PTR [r14 + 4]
    mov rcx, 101
    mov rdx, 102
    mov r8, 108
    mov r9, 109
    mov r10, 110
    mov r11, 111
    vcvttss2si rax, xmm2
    stc
    call r13
.Lcapture_report:
    mov QWORD PTR [r12], rax
    pushfq
    pop QWORD PTR [r12 + 8]
    mov QWORD PTR [r12 + 16], rcx
    mov QWORD PTR [r12 + 24], rdx
    mov QWORD PTR [r12 + 32], r8
    mov QWORD PTR [r12 + 40], r9
    mov QWORD PTR [r12 + 48], r10
    mov QWORD PTR [r12 + 56], r11
    movdqu XMMWORD PTR [r12 + 64], xmm0
    movdqu XMMWORD PTR [r12 + 80], xmm1
    movdqu XMMWORD PTR [r12 + 96], xmm2
    movdqu XMMWORD PTR [r12 + 112], xmm3
    movdqu XMMWORD PTR [r12 + 128], xmm4
    movdqu XMMWORD PTR [r12 + 144], xmm5
    pop r14
    pop r13
    pop r12
    ret

.globl shadow_culling_fixture
shadow_culling_fixture:
    push r12
    push r13
    push r14
    mov r13, rcx
    mov r14, rdx
    mov r12, r8
    movdqu xmm0, XMMWORD PTR [rip + .Lsentinel]
    movdqu xmm1, xmm0
    movdqu xmm2, xmm0
    movdqu xmm3, xmm0
    movdqu xmm4, xmm0
    movdqu xmm5, xmm0
    mov rax, r14
    mov rcx, r14
    mov rdx, 102
    mov r8, 108
    mov r9, 109
    mov r10, 110
    mov r11, 111
    stc
    call r13
    jmp .Lcapture_report

.globl shadow_character_fixture
shadow_character_fixture:
    // Fifth argument supplies the incoming pool chunk for U4 allocator cases.
    mov r11, QWORD PTR [rsp + 40]
    push rbx
    sub rsp, 8
    mov ebx, 106
    push rbp
    push r12
    push r13
    push r14
    push r15
    mov r13, rcx
    mov rax, rdx
    mov rcx, rdx
    mov r15, r8
    mov r14, r9
    lea rbp, [r9 + 0x70]
    mov r12, 107
    movdqu xmm0, XMMWORD PTR [rip + .Lsentinel]
    movdqu xmm1, xmm0
    movdqu xmm2, xmm0
    movdqu xmm3, xmm0
    movdqu xmm4, xmm0
    movdqu xmm5, xmm0
    mov rdx, 102
    mov r8, r11
    mov r9, 109
    mov r10, 110
    mov r11, 111
    stc
    call r13
    mov QWORD PTR [r15], rax
    pushfq
    pop QWORD PTR [r15 + 8]
    mov QWORD PTR [r15 + 16], rcx
    mov QWORD PTR [r15 + 24], rdx
    mov QWORD PTR [r15 + 32], r8
    mov QWORD PTR [r15 + 40], r9
    mov QWORD PTR [r15 + 48], r10
    mov QWORD PTR [r15 + 56], r11
    movdqu XMMWORD PTR [r15 + 64], xmm0
    movdqu XMMWORD PTR [r15 + 80], xmm1
    movdqu XMMWORD PTR [r15 + 96], xmm2
    movdqu XMMWORD PTR [r15 + 112], xmm3
    movdqu XMMWORD PTR [r15 + 128], xmm4
    movdqu XMMWORD PTR [r15 + 144], xmm5
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    add rsp, 8
    pop rbx
    ret
