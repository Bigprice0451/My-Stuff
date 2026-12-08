.intel_syntax noprefix
.text

// Test-owned native-like functions only. No game process is opened.
// RCX=object, RDX=AL seed, R8=fixture function, R9=two-qword result.
.globl native_taa_test_flag_call
native_taa_test_flag_call:
    push r14
    sub rsp, 32
    mov r14, rcx
    mov rax, rdx
    stc
    call r8
    mov QWORD PTR [r9], rax
    pushfq
    pop rax
    mov QWORD PTR [r9 + 8], rax
    add rsp, 32
    pop r14
    ret

// RCX=r14 seed, RDX=fixture function, R8=two-qword result.
.globl native_taa_test_jitter_call
native_taa_test_jitter_call:
    push r14
    push rbx
    sub rsp, 40
    mov r14, rcx
    mov rbx, r8
    call rdx
    mov QWORD PTR [rbx], rax
    mov QWORD PTR [rbx + 8], r14
    add rsp, 40
    pop rbx
    pop r14
    ret
