#include "native_camera_recenter_offsets.h"
.intel_syntax noprefix
.bss
.p2align 3
.globl native_camera_recenter_state
native_camera_recenter_state:
    .zero RECENTER_STATE_SIZE
.text
.p2align 4
.globl native_camera_recenter_hook
native_camera_recenter_hook:
    // Native Strafe::Prepare automatic-return gate. The current controller is
    // R15; manual input has already run. This is not the activation path.
    // No calls or vector-register changes: retain flags and both scratch GPRs.
    pushfq
    push rax
    push r11
    cmp DWORD PTR [rip + native_camera_recenter_state + RECENTER_ENABLED], 1
    jne .Loriginal
    cmp DWORD PTR [rip + native_camera_recenter_state + RECENTER_REQUESTED], 1
    jne .Loriginal
    cmp DWORD PTR [r15 + 0x128], 0
    jne .Loriginal
    mov rax, QWORD PTR [r15]
    cmp rax, QWORD PTR [rip + native_camera_recenter_state + RECENTER_EDGE_TYPE]
    je .Leligible
    cmp rax, QWORD PTR [rip + native_camera_recenter_state + RECENTER_STRAFE_TYPE]
    jne .Loriginal
    mov r11d, DWORD PTR [r15 + 0x11C]
    cmp r11d, DWORD PTR [rip + native_camera_recenter_state + RECENTER_LOCKPICK_ID]
    je .Leligible
    cmp r11d, DWORD PTR [rip + native_camera_recenter_state + RECENTER_SRI_ID]
    je .Leligible
    cmp r11d, DWORD PTR [rip + native_camera_recenter_state + RECENTER_HANG_ID]
    jne .Loriginal

.Leligible:
    cmp DWORD PTR [rip + native_camera_recenter_state + RECENTER_ORIGINAL_OTHER_OUTFITS], 1
    jne .Lskip
    // Controller ownership may not be published at camera entry. Use the same
    // generation-checked current-player handle as the camera callbacks.
    mov rax, QWORD PTR [rip + native_camera_recenter_state + RECENTER_GLOBAL_PLAYER]
    mov r11d, DWORD PTR [rax + 8]
    test r11d, r11d
    je .Loriginal
    mov rax, QWORD PTR [rax]
    test rax, rax
    je .Loriginal
    mov rax, QWORD PTR [rax + 8]
    test rax, rax
    je .Loriginal
    cmp DWORD PTR [rax + 0xBC], r11d
    jne .Loriginal
    mov r11, QWORD PTR [rax]
    cmp r11, QWORD PTR [rip + native_camera_recenter_state + RECENTER_PLAYER_VTABLE]
    jne .Loriginal
    mov r11d, DWORD PTR [rax + 0x170]
    test r11d, r11d
    je .Loriginal
    cmp r11d, DWORD PTR [rip + native_camera_recenter_state + RECENTER_SARI_TYPE]
    je .Loriginal
.Lskip:
    lock inc QWORD PTR [rip + native_camera_recenter_state + RECENTER_HITS]
    pop r11
    pop rax
    popfq
    // Same native cleanup used when automatic alignment is disabled. Native
    // smoothing, orbit evaluation, collision and final publication still run.
    jmp QWORD PTR [rip + native_camera_recenter_state + RECENTER_SKIP]
.Loriginal:
    pop r11
    pop rax
    popfq
    jmp QWORD PTR [rip + native_camera_recenter_state + RECENTER_TRAMPOLINE]
