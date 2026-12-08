.intel_syntax noprefix
.text

// Test-owned native-like function only. RCX=old snapshot, RDX=upscale mode,
// R8=quality, R9=target; fifth argument=seven-qword output. No game is opened.
.globl dlaa_refresh_test_call
dlaa_refresh_test_call:
    push rbx
    push rdi
    push rsi
    push r15
    sub rsp, 40
    mov rbx, rcx
    mov rdi, QWORD PTR [rsp + 112]
    mov rsi, r9
    mov rax, rdx
    xor ecx, ecx
    mov r9d, 37
    mov r15d, 37
    mov r10d, 6
    movabs r11, 0x123456789ABCDEF0
    stc
    call rsi
    mov QWORD PTR [rdi], rcx
    mov QWORD PTR [rdi + 8], rax
    mov QWORD PTR [rdi + 16], r8
    mov QWORD PTR [rdi + 24], r10
    mov QWORD PTR [rdi + 32], r11
    mov QWORD PTR [rdi + 40], rdx
    pushfq
    pop rax
    mov QWORD PTR [rdi + 48], rax
    add rsp, 40
    pop r15
    pop rsi
    pop rdi
    pop rbx
    ret
