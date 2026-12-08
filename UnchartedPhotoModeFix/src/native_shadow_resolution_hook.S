.intel_syntax noprefix
.bss
.p2align 3
.globl native_shadow_resolution_enabled
native_shadow_resolution_enabled:
    .zero 4
.globl native_character_shadows_enabled
native_character_shadows_enabled:
    .zero 4
.p2align 3
.globl native_character_shadow_originals
native_character_shadow_originals:
    .zero 24
.p2align 3
.globl native_shadow_resolution_original
native_shadow_resolution_original:
    .zero 8
.globl native_shadow_culling_originals
native_shadow_culling_originals:
    .zero 24
.globl native_shadow_culling_continuations
native_shadow_culling_continuations:
    .zero 24
.text
.p2align 4
.globl native_shadow_resolution_hook
native_shadow_resolution_hook:
    // The native allocator has already validated/clamped the scene's request.
    // RAX contains that request; XMM3 contains the engine's base-size ceiling.
    // Substitute only the converted result. Subsequent preset scaling, the
    // 4096 cap, resource budget and native reallocation still run unchanged.
    pushfq
    cmp DWORD PTR [rip + native_shadow_resolution_enabled], 1
    jne .Lnative_size
    vcvttss2si rax, xmm3
.Lnative_size:
    popfq
    jmp QWORD PTR [rip + native_shadow_resolution_original]

// Three native sunlight caster paths consult enable-cast-distance-culling.
// Simulate its disabled comparison only. Existing shadow-frustum checks,
// mesh flags, LOD selection and the later draw submission remain native.
.macro caster_hook name,index
.p2align 4
.globl \name
\name:
    pushfq
    cmp DWORD PTR [rip + native_shadow_resolution_enabled], 1
    jne .Lcaster_native\@
    popfq
    cmp eax, eax
    jmp QWORD PTR [rip + native_shadow_culling_continuations + 8*\index]
.Lcaster_native\@:
    popfq
    jmp QWORD PTR [rip + native_shadow_culling_originals + 8*\index]
.endm
caster_hook native_shadow_culling_hook_0,0
caster_hook native_shadow_culling_hook_1,1
caster_hook native_shadow_culling_hook_2,2

// These sites do not change shared scene properties or bypass allocation
// fallback. The size site belongs only to the native Ultra preset branch.
.p2align 4
.globl native_character_shadow_size_hook
native_character_shadow_size_hook:
    pushfq
    cmp DWORD PTR [rip + native_character_shadows_enabled], 1
    jne .Lcharacter_size_native
    mov ecx, 4096
.Lcharacter_size_native:
    popfq
    jmp QWORD PTR [rip + native_character_shadow_originals]

.p2align 4
.globl native_uncharted4_shadow_size_hook
native_uncharted4_shadow_size_hook:
    // U4's extended close cascades need the 4096 Ultra tier to retain detail.
    // Either shadow option can request it; lower presets remain native.
    pushfq
    cmp DWORD PTR [rip + native_shadow_resolution_enabled], 1
    je .Lu4_shadow_size
    cmp DWORD PTR [rip + native_character_shadows_enabled], 1
    jne .Lu4_shadow_size_native
.Lu4_shadow_size:
    mov ecx, 4096
.Lu4_shadow_size_native:
    popfq
    jmp QWORD PTR [rip + native_character_shadow_originals]

.p2align 4
.globl native_character_shadow_budget_hook
native_character_shadow_budget_hook:
    pushfq
    cmp DWORD PTR [rip + native_character_shadows_enabled], 1
    jne .Lcharacter_budget_native
    // Only the native Ultra 320 MiB tier gets an additional 192 MiB. Retain
    // the smaller tier, finite ceiling and iterative downsize loop.
    cmp rcx, 0x14000000
    jne .Lcharacter_budget_native
    mov ecx, 0x20000000
.Lcharacter_budget_native:
    popfq
    jmp QWORD PTR [rip + native_character_shadow_originals + 8]

.p2align 4
.globl native_uncharted4_shadow_budget_hook
native_uncharted4_shadow_budget_hook:
    pushfq
    // Only known native tiers are eligible. Do not touch an inactive or
    // unexpected allocator state, including its spill slot.
    cmp rcx, 0x0A000000
    je .Lu4_shadow_known_tier
    cmp rcx, 0x14000000
    jne .Lu4_shadow_budget_native
.Lu4_shadow_known_tier:
    cmp DWORD PTR [rip + native_character_shadows_enabled], 1
    jne .Lu4_shadow_environment
    cmp rcx, 0x14000000
    jne .Lu4_shadow_pool
    mov ecx, 0x20000000
    jmp .Lu4_shadow_pool
.Lu4_shadow_environment:
    cmp DWORD PTR [rip + native_shadow_resolution_enabled], 1
    jne .Lu4_shadow_budget_native
    cmp rcx, 0x14000000
    jne .Lu4_shadow_pool
    mov ecx, 0x20000000
.Lu4_shadow_pool:
    // R8D is the previous frame-pool chunk, not the available VRAM budget.
    // A small chunk otherwise shrinks the request before the native builder
    // can grow it. Align this local limit with the finite tier budget; the
    // engine still calculates resource sizes and owns allocation/fallback.
    cmp r8d, 0x01800000
    jb .Lu4_shadow_budget_native
    cmp r8d, ecx
    jae .Lu4_shadow_budget_native
    mov r8d, ecx
    mov DWORD PTR [rbp - 0x58], r8d
.Lu4_shadow_budget_native:
    popfq
    jmp QWORD PTR [rip + native_character_shadow_originals + 8]

.p2align 4
.globl native_character_shadow_ambient_hook
native_character_shadow_ambient_hook:
    pushfq
    cmp DWORD PTR [rip + native_character_shadows_enabled], 1
    jne .Lcharacter_ambient_native
    // Mode 0 is the engine's full-resolution ambient path. Publish once in
    // the frame setup, before allocation, draw and upscale consumers run.
    mov eax, 0
.Lcharacter_ambient_native:
    popfq
    jmp QWORD PTR [rip + native_character_shadow_originals + 16]
