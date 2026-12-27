/* All sites have a native outgoing call area. LIST preserves the return
 * value separately. BOX reads the unexpanded XZ bounds before filtering. */
CAVE_BEGIN CAVE_ICE50_LIST
    sub rsp,0x30
    mov rdx,rax
    mov r8,r13
    mov [rsp+0x20],rax
    mov ecx,0
    REL_ABS64_RAX CT_ICE50_SCENE
    call rax
    mov rax,[rsp+0x20]
    add rsp,0x30
    mov r8,[rax+8]
    sub r8,[rax]
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_ICE50_TICK
    mov rdx,rdi
    mov ecx,2
    REL_ABS64_RAX CT_ICE50_SCENE
    call rax
    mov rcx,[rsp+0x60]
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_ICE50_RAW
    mov rdx,r14
    mov r8,rbx
    mov ecx,3
    REL_ABS64_RAX CT_ICE50_SCENE
    call rax
    mov rdx,[rbp+0x30]
    mov rcx,r14
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_ICE50_PARSE
    mov rdx,rbx
    mov r8,rsi
    mov ecx,4
    REL_ABS64_RAX CT_ICE50_SCENE
    call rax
    mov r8,rbp
    mov rdx,rsi
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_ICE50_LOAD
    mov rdx,r13
    mov r8,r14
    mov ecx,5
    REL_ABS64_RAX CT_ICE50_SCENE
    call rax
    lea r8,[rbp+8]
    mov rdx,r14
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_ICE50_OPEN
    mov esi,r8d
    mov r14d,edx
    mov r15,rcx
    mov rdx,rcx
    mov r8d,r14d
    mov r9d,esi
    mov ecx,6
    REL_ABS64_RAX CT_ICE50_SCENE
    call rax
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_ICE50_CLOSE
    mov rdx,rbx
    mov ecx,7
    REL_ABS64_RAX CT_ICE50_SCENE
    call rax
    mov rbx,[rdi]
    mov rcx,[rbx]
    REL_JMP32 CT_T0
CAVE_END

/* Low bits count nested save/load scopes. Bit 31 covers only publication
 * of prepared pointers and 2401 bytes, with no native allocation or calls. */
.macro ICE50_IO_ENTER
    REL_ABS64_RAX CT_ICE50_IO
    lock inc dword ptr [rax]
    jns 2f
1:
    pause
    cmp dword ptr [rax], 0
    js 1b
2:
.endm
.macro ICE50_IO_LEAVE
    mov r11, rax
    REL_ABS64_RAX CT_ICE50_IO
    lock dec dword ptr [rax]
    mov rax, r11
.endm

CAVE_BEGIN CAVE_ICE50_SAVE_IN
    ICE50_IO_ENTER
    mov rax, rsp
    mov [rax+0x18], r8
    REL_JMP32 CT_T0
CAVE_END
CAVE_BEGIN CAVE_ICE50_READ_IN
    ICE50_IO_ENTER
    lock inc dword ptr [rax+4]
    mov [rsp+0x20], r9d
    REL_JMP32 CT_T0
CAVE_END
CAVE_BEGIN CAVE_ICE50_SAVE_OUT
    ICE50_IO_LEAVE
    movaps xmm6, [rsp+0x1d0]
    REL_JMP32 CT_T0
CAVE_END
CAVE_BEGIN CAVE_ICE50_READ_OUT
    ICE50_IO_LEAVE
    mov rbx, [rsp+0x14b0]
    REL_JMP32 CT_T0
CAVE_END

/* BF0FD1: the object list is complete. Keep +80 handling and the
 * original epilogue on both paths. Only the two mud inputs differ. */
CAVE_BEGIN CAVE_ICE50_REPLAY
    mov rcx, r14
    mov rdx, rsi
    mov r8, [rsp+0xa8]
    REL_ABS64_RAX CT_ICE50_REPLAY
    call rax
    test eax, eax
    jnz 1f
    mov rdx, [r14+0x38]
    mov rcx, [rsi+0x118]
    REL_JMP32 CT_T0
1:
    REL_JMP32 CT_T1
CAVE_END

/* C3B740: both unchanged and rebuilt pool tables converge here.
 * Reissue the native C304C0 call before returning to C3B748. */
CAVE_BEGIN CAVE_ICE50_REFRESH
    mov rdx, rsi
    mov ecx, 8
    xor r8d, r8d
    xor r9d, r9d
    REL_ABS64_RAX CT_ICE50_SCENE
    call rax
    mov rcx, rsi
    REL_CALL32 CT_T1
    REL_JMP32 CT_T0
CAVE_END

/* C13364: observe only the branch which bypasses C133B9. Both native
 * destinations overwrite flags and volatile arguments before use. */
CAVE_BEGIN CAVE_ICE50_SKIPPED
    test al, al
    jz 1f
    REL_JMP32 CT_T0
1:
    mov rdx, rsi
    xor r8d, r8d
    mov r9, rdi
    mov ecx, 9
    REL_ABS64_RAX CT_ICE50_SCENE
    call rax
    REL_JMP32 CT_T1
CAVE_END
