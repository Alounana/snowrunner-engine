/* Both entries use integer arguments only. Keep their original home space
 * untouched until replaying the five displaced bytes. */
.macro ICE50_OBSERVE pre
    sub rsp, 0x38
    mov [rsp+0x20], rcx
    mov [rsp+0x28], rdx
    mov [rsp+0x30], r8
.if \pre
    mov r8d, 2
.else
    movzx r8d, r8b
.endif
    REL_ABS64_RAX CT_ICE50_PHYS
    call rax
    mov r8, [rsp+0x30]
    mov rdx, [rsp+0x28]
    mov rcx, [rsp+0x20]
    add rsp, 0x38
.endm

CAVE_BEGIN CAVE_ICE50_PHYS
    ICE50_OBSERVE 0
    mov [rsp+8], rbx
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_ICE50_PRE
    ICE50_OBSERVE 1
    mov rax, rsp
    push r14
    REL_JMP32 CT_T0
CAVE_END
