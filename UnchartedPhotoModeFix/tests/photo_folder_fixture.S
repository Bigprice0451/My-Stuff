.intel_syntax noprefix
.text
.globl photo_folder_fixture_begin
.globl photo_folder_fixture_signature
.globl photo_folder_fixture_end
photo_folder_fixture_begin:
    sub rsp, 0x68
    mov QWORD PTR [rsp + 0x40], rcx
photo_folder_fixture_signature:
    mov rcx, QWORD PTR [rsp + 0x40]
    .byte 0x33, 0xD2 // Native game's equivalent XOR encoding.
    mov rax, QWORD PTR [rcx]
    call QWORD PTR [rax + 0x18]
    test eax, eax
    add rsp, 0x68
    ret
photo_folder_fixture_end:
