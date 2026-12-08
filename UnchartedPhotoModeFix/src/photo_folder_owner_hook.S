.intel_syntax noprefix
.bss
.p2align 3
.globl photo_folder_hook_state
photo_folder_hook_state:
    .zero 24
.text
.p2align 4
.globl photo_folder_owner_hook
photo_folder_owner_hook:
    // Enter immediately before MOV RAX,[RCX]; CALL [RAX+18h]. The native
    // XOR EDX,EDX has already executed. No calls, allocation, locks or engine
    // work here; the original COM Show and its HRESULT remain unchanged.
    // RAX is immediately overwritten by the relocated native MOV.
    pushfq
    mov rax, QWORD PTR [rip + photo_folder_hook_state + 8]
    test rax, rax
    cmovnz rdx, rax
    lock inc QWORD PTR [rip + photo_folder_hook_state + 16]
    popfq
    jmp QWORD PTR [rip + photo_folder_hook_state]
