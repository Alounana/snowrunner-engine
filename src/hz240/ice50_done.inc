/* D279B0. All branches, including failed maps, return the slot here.
 * The native frame still has its aligned shadow space. RDI, R14 and R12
 * are dead and restored immediately by the original epilogue. */
CAVE_BEGIN CAVE_ICE50_DONE
    mov rdi, rax
    mov r14d, [rbx+8]
    mov r12, [rbx+16]
    mov ecx, r14d
    mov rdx, r12
    xor r8d, r8d
    xor r9d, r9d
    REL_ABS64_RAX CT_ICE50_DONE
    call rax
    mov byte ptr [rsi+0x10], 1
    mov ecx, r14d
    mov rdx, r12
    mov r8d, eax
    mov r9d, 1
    REL_ABS64_RAX CT_ICE50_DONE
    call rax
    mov rax, rdi
    lea r11, [rsp+0x50]
    REL_JMP32 CT_T0
CAVE_END
