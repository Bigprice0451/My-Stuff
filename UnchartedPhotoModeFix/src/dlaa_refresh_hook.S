#include "dlaa_refresh_offsets.h"
.intel_syntax noprefix

.bss
.p2align 3
.globl dlaa_refresh_hook_state
dlaa_refresh_hook_state:
    .zero DLAA_REFRESH_STATE_SIZE

.text
.p2align 4
.globl dlaa_refresh_hook
dlaa_refresh_hook:
    // Native midpoint: new frame AA type is 7, EAX is its upscale mode,
    // R8D is its quality, R10D is 6, ECX contains native rebuild flags 0 or 6.
    // Make no calls. Preserve flags, all vectors, and all registers except the
    // intentional ECX |= 6. The original CMP/CMOVNE remain in control afterward.
    pushfq
    push rax
    push r11
    cmp DWORD PTR [rip + dlaa_refresh_hook_state + DLAA_REFRESH_STATE_ENABLED], 1
    jne .Loriginal
    cmp eax, 1
    jne .Loriginal
    cmp r10d, 6
    jne .Loriginal
    cmp r8d, 1
    jb .Loriginal
    cmp r8d, 4
    ja .Loriginal
    mov r11, QWORD PTR [rip + dlaa_refresh_hook_state + DLAA_REFRESH_STATE_REQUESTED]
    test r11, r11
    jle .Loriginal
    mov rax, QWORD PTR [rip + dlaa_refresh_hook_state + DLAA_REFRESH_STATE_DISPATCHED]
    cmp r11, rax
    jbe .Loriginal
    // Only one native renderer invocation claims a ticket. A competing claim
    // wins safely; a newer UI request remains for the next renderer invocation.
    lock cmpxchg QWORD PTR [rip + dlaa_refresh_hook_state + DLAA_REFRESH_STATE_DISPATCHED], r11
    jne .Loriginal
    or ecx, 6
    lock inc QWORD PTR [rip + dlaa_refresh_hook_state + DLAA_REFRESH_STATE_HITS]
.Loriginal:
    pop r11
    pop rax
    popfq
    jmp QWORD PTR [rip + dlaa_refresh_hook_state + DLAA_REFRESH_STATE_TRAMPOLINE]
