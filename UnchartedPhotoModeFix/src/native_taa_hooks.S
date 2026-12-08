#include "native_taa_offsets.h"

.intel_syntax noprefix

.bss
.p2align 3
.globl native_taa_hook_state
native_taa_hook_state:
    .zero NATIVE_TAA_STATE_SIZE

.text

// These are mid-function shims, entered by JMP, not callable C++ functions.
// They make no calls and leave every XMM/YMM register untouched. MinHook owns
// instruction relocation and the near relay; the game/module remain pinned.
// Preserve flags even on the bypass path: the flag-store site does not change
// them. A request is checked against the live native selections at each use.
.macro check_native_taa_gate bypass
    cmp DWORD PTR [rip + native_taa_hook_state + NATIVE_TAA_STATE_ENABLED], 1
    jne \bypass
    cmp DWORD PTR [rip + native_taa_hook_state + NATIVE_TAA_STATE_REQUESTED], 1
    jne \bypass
    mov r11, QWORD PTR [rip + native_taa_hook_state + NATIVE_TAA_STATE_GAME_BASE]
    cmp BYTE PTR [r11 + NATIVE_TAA_PHOTO_ACTIVE_RVA], 1
    jne \bypass
    cmp DWORD PTR [r11 + NATIVE_TAA_DLSS_QUALITY_RVA], 0
    jne \bypass
    cmp DWORD PTR [r11 + NATIVE_TAA_FSR2_QUALITY_RVA], 0
    jne \bypass
.endm

.p2align 4
.globl native_taa_flag_hook
native_taa_flag_hook:
    pushfq
    push rax
    push r11
    check_native_taa_gate .Lflag_original
    // Change only AL in its saved register; preserve the other 56 bits.
    mov BYTE PTR [rsp + 8], 0
    lock inc QWORD PTR [rip + native_taa_hook_state + NATIVE_TAA_STATE_FLAG_HITS]
.Lflag_original:
    pop r11
    pop rax
    popfq
    jmp QWORD PTR [rip + native_taa_hook_state + NATIVE_TAA_STATE_FLAG_TRAMPOLINE]

.p2align 4
.globl native_taa_jitter_hook
native_taa_jitter_hook:
    pushfq
    push rax
    push r11
    check_native_taa_gate .Ljitter_original
    // This point is after native mode 7's forced-jitter override. The game
    // tests r14b twice afterward; it is still a local boolean, not a pointer.
    xor r14b, r14b
    lock inc QWORD PTR [rip + native_taa_hook_state + NATIVE_TAA_STATE_JITTER_HITS]
.Ljitter_original:
    pop r11
    pop rax
    popfq
    jmp QWORD PTR [rip + native_taa_hook_state + NATIVE_TAA_STATE_JITTER_TRAMPOLINE]
