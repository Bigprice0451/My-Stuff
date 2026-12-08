.intel_syntax noprefix
.bss
.p2align 3
.globl native_ledge_damp_return
native_ledge_damp_return:
    .zero 8
.globl native_ledge_damp_callback
native_ledge_damp_callback:
    .zero 8
.text
.p2align 4
.globl native_ledge_damp_call_hook
native_ledge_damp_call_hook:
    // MinHook replaces one native CALL with a JMP to this relay. Re-create
    // that CALL's return address, then tail-jump to the C++ adapter. Its x64
    // register/stack arguments, alignment and unwind return are exactly native.
    // No AVX instruction is decoded or copied by this call-site hook.
    push QWORD PTR [rip + native_ledge_damp_return]
    jmp QWORD PTR [rip + native_ledge_damp_callback]
