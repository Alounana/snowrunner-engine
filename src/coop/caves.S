/*
 * caves.S — Shared x86-64 code cave templates for SR_Coop
 * Zero COFF relocations: raw templates emitted into .rdata$coopblob / .rdata$coopdesc / .rdata$cooprel.
 * Note: local labels NEVER use 88: or 99: (reserved by sr_cave_macros.inc).
 */
#define SR_CAVE_BLOB_SEC .rdata$coopblob
#define SR_CAVE_DESC_SEC .rdata$coopdesc
#define SR_CAVE_REL_SEC  .rdata$cooprel
#define SR_CAVE_BLOB_SYM g_coop_cave_blob_begin

#include "cave_ids.h"

.intel_syntax noprefix
#include "sr_cave_macros.inc"

SR_CAVE_SECTION_BEGIN g_coop_cave

/* 1. COOPCAVE_TS_SLEW (t0 = S_COOP_TS_SLEW + 0x34) */
CAVE_BEGIN COOPCAVE_TS_SLEW
    push    r8
    push    r9
    push    r10
    push    r11
    sub     rsp, 0x20
    mov     rcx, rdx
    mov     edx, r10d
    REL_ABS64_RAX COOPCT_FN_TS_SLEW
    call    rax
    add     rsp, 0x20
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    REL_JMP32 COOPCT_T0
CAVE_END

/* 2. COOPCAVE_CARGO_TP (t0 = S_COOP_CARGO_TELEPORT + 7) */
CAVE_BEGIN COOPCAVE_CARGO_TP
    movzx   edx, byte ptr [rbp + 0x9B8]
    test    r12b, r12b
    jz      1f
    xor     edx, edx
    mov     byte ptr [rbp + 0x9B8], 0
1:
    REL_JMP32 COOPCT_T0
CAVE_END

/* 3. COOPCAVE_REMOTE_DRIVE */
CAVE_BEGIN COOPCAVE_REMOTE_DRIVE
    test    rcx, rcx
    jz      1f
    cmp     byte ptr [rcx + 0x74A], 0
    jne     1f
    REL_JMP32 COOPCT_GAME_GEAR_CNT
1:
    REL_ABS64_RAX COOPCT_PTR_SKIPS
    lock inc dword ptr [rax]
    xor     eax, eax
    ret
CAVE_END

/* 4. COOPCAVE_ADDON_INTERP */
CAVE_BEGIN COOPCAVE_ADDON_INTERP
    sub     rsp, 0x48
    mov     qword ptr [rsp + 0x28], rcx
    mov     qword ptr [rsp + 0x30], rdx
    mov     qword ptr [rsp + 0x38], r8
    mov     rcx, rdi
    mov     rdx, rsi
    mov     r8,  r14
    movaps  xmm3, xmm6
    movss   dword ptr [rsp + 0x20], xmm7
    REL_ABS64_RAX COOPCT_FN_INTERP
    call    rax
    mov     rcx, qword ptr [rsp + 0x28]
    mov     rdx, qword ptr [rsp + 0x30]
    mov     r8,  qword ptr [rsp + 0x38]
    add     rsp, 0x48
    REL_JMP32 COOPCT_GAME_COPY_STATE
CAVE_END

/* 5. COOPCAVE_REMOTE_BRAKE (t0 = site + 6, t1 = site + 0x2EA) */
CAVE_BEGIN COOPCAVE_REMOTE_BRAKE
    test    rax, rax
    jz      1f
    cmp     byte ptr [rax + 0x74A], 0
    jne     2f
1:
    mov     edx, dword ptr [rax + 0x768]
    REL_JMP32 COOPCT_T0
2:
    sub     rsp, 0x20
    mov     rcx, rax
    REL_ABS64_RAX COOPCT_FN_BRAKE_UNLOCK
    call    rax
    add     rsp, 0x20
    REL_JMP32 COOPCT_T1
CAVE_END

/* 6. COOPCAVE_JMP_ABS64 (t0 = C wrapper function pointer) */
CAVE_BEGIN COOPCAVE_JMP_ABS64
    REL_ABS64_RAX COOPCT_T0
    jmp     rax
CAVE_END

/* 7. COOPCAVE_MESH_CASE5_CALL (records ebx=senderPeer before sub_140E9F8B0, t0 = orig fn) */
CAVE_BEGIN COOPCAVE_MESH_CASE5_CALL
    REL_ABS64_RAX COOPCT_PTR_CASE5_PEER
    mov     dword ptr [rax], ebx
    REL_ABS64_RAX COOPCT_T0
    jmp     rax
CAVE_END

/* 8. COOPCAVE_SESS_DISCONN (t0 = site + 5 after mov [rsp+8], rcx) */
CAVE_BEGIN COOPCAVE_SESS_DISCONN
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    sub     rsp, 0x28
    REL_ABS64_RAX COOPCT_FN_SESS_DISCONN
    call    rax
    add     rsp, 0x28
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    mov     qword ptr [rsp + 8], rcx
    REL_JMP32 COOPCT_T0
CAVE_END

/* 9. COOPCAVE_OWN_ACK (t0 = site + 5 after mov [rsp+0x20], r9; r8 = eid) */
CAVE_BEGIN COOPCAVE_OWN_ACK
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    sub     rsp, 0x28
    REL_ABS64_RAX COOPCT_FN_OWN_ACK
    call    rax
    add     rsp, 0x28
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    mov     qword ptr [rsp + 0x20], r9
    REL_JMP32 COOPCT_T0
CAVE_END

/* 10. COOPCAVE_RS_UDROP_GUARD (#1B: keep unreliable queue when rate timer was not due; t0 = site+7, t1 = site+0x20) */
CAVE_BEGIN COOPCAVE_RS_UDROP_GUARD
    mov     eax, dword ptr [r14 + 0x101408]
    test    eax, eax
    jz      1f
    cmp     dword ptr [r14 + 0x68], 4
    jl      2f
    cmp     byte ptr [rbp + 0x1C0], 0
    jne     2f
    cmp     eax, 32
    ja      2f
    cmp     dword ptr [r14 + 0x101418], 16384
    ja      2f
1:
    REL_JMP32 COOPCT_T1
2:
    REL_JMP32 COOPCT_T0
CAVE_END

/* 11. COOPCAVE_REMOTE_WHEEL_SLEEP (#4B: skip hkpEntity::activate + setAngularVelocity when wheel & body are idle; t0 = site+8, t1 = site+0x1C) */
CAVE_BEGIN COOPCAVE_REMOTE_WHEEL_SLEEP
    movss   xmm0, dword ptr [rbp - 0x80]
    mulss   xmm0, xmm0
    movss   xmm1, dword ptr [rbp - 0x7C]
    mulss   xmm1, xmm1
    addss   xmm0, xmm1
    movss   xmm1, dword ptr [rbp - 0x78]
    mulss   xmm1, xmm1
    addss   xmm0, xmm1

    movss   xmm1, dword ptr [rbx + 0x240]
    mulss   xmm1, xmm1
    addss   xmm0, xmm1
    movss   xmm1, dword ptr [rbx + 0x244]
    mulss   xmm1, xmm1
    addss   xmm0, xmm1
    movss   xmm1, dword ptr [rbx + 0x248]
    mulss   xmm1, xmm1
    addss   xmm0, xmm1

    movss   xmm1, dword ptr [rbx + 0x230]
    mulss   xmm1, xmm1
    addss   xmm0, xmm1
    movss   xmm1, dword ptr [rbx + 0x234]
    mulss   xmm1, xmm1
    addss   xmm0, xmm1
    movss   xmm1, dword ptr [rbx + 0x238]
    mulss   xmm1, xmm1
    addss   xmm0, xmm1

    mov     eax, 0x399D4952
    movd    xmm1, eax
    ucomiss xmm0, xmm1
    jp      2f
    jae     2f

    REL_ABS64_RAX COOPCT_PTR_WHEEL_SKIPS
    lock inc dword ptr [rax]
    REL_JMP32 COOPCT_T1
2:
    mov     rcx, rbx
    REL_ABS64_RAX COOPCT_GAME_ENTITY_ACTIVATE
    call    rax
    REL_JMP32 COOPCT_T0
CAVE_END

/* 12. COOPCAVE_NULL_SLOT_5B_GUARD (#5B: check bounds & non-zero slot nonce before 0x8A64D9 deref; t0 = site+7, t1 = site+0x2A2) */
CAVE_BEGIN COOPCAVE_NULL_SLOT_5B_GUARD
    imul    rcx, rax, 0xD4
    mov     r10, qword ptr [r15 + 0x80]
    test    r10, r10
    jz      1f
    mov     r11, qword ptr [r15 + 0x88]
    sub     r11, r10
    jbe     1f
    lea     r10, [rcx + 0xD4]
    cmp     r11, r10
    jb      1f
    mov     r10, qword ptr [r15 + 0x80]
    cmp     dword ptr [r10 + rcx], 0
    je      1f
    REL_JMP32 COOPCT_T0
1:
    REL_ABS64_RAX COOPCT_PTR_5B_SAVED
    lock inc dword ptr [rax]
    REL_JMP32 COOPCT_T1
CAVE_END

/* 13. COOPCAVE_REPL_CLIENT_CONN (t0 = site + 6 after push rbp; push rsi; push rdi; push r12) */
CAVE_BEGIN COOPCAVE_REPL_CLIENT_CONN
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    sub     rsp, 0x28
    REL_ABS64_RAX COOPCT_FN_REPL_CLIENT_CONN
    call    rax
    add     rsp, 0x28
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    push    rbp
    push    rsi
    push    rdi
    push    r12
    REL_JMP32 COOPCT_T0
CAVE_END

/* 14. COOPCAVE_MESH_CONN_FAIL (t0 = site + 5 after mov qword ptr [rsp + 0x10], rbx) */
CAVE_BEGIN COOPCAVE_MESH_CONN_FAIL
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    sub     rsp, 0x28
    REL_ABS64_RAX COOPCT_FN_MESH_CONN_FAIL
    call    rax
    add     rsp, 0x28
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    mov     qword ptr [rsp + 0x10], rbx
    REL_JMP32 COOPCT_T0
CAVE_END

/* 15. COOPCAVE_RS_ALERT_HUB (post-guard @ 0x00F1C382; rsp%16==0; t0 = site + 8) */
CAVE_BEGIN COOPCAVE_RS_ALERT_HUB
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    sub     rsp, 0x20
    mov     rcx, rsi
    mov     edx, dword ptr [rbp + 0x78]
    mov     r8d, r15d
    mov     r9d, r14d
    REL_ABS64_RAX COOPCT_FN_RS_ALERT_HUB
    call    rax
    add     rsp, 0x20
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    mov     qword ptr [r11 - 0x28], rbx
    mov     qword ptr [r11 - 0x30], rdi
    REL_JMP32 COOPCT_T0
CAVE_END

/* 16. COOPCAVE_OWN_DEADLOCK (#2A: track TRANSFER_IN_FLIGHT start_ms; t0 = site+5) */
CAVE_BEGIN COOPCAVE_OWN_DEADLOCK
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    sub     rsp, 0x28
    REL_ABS64_RAX COOPCT_FN_OWN_DEADLOCK
    call    rax
    add     rsp, 0x28
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    mov     qword ptr [rsp + 0x18], r8
    REL_JMP32 COOPCT_T0
CAVE_END

/* 17. COOPCAVE_OWN_ACQUIRE (#2B: track local ownership acquisition timestamp; t0 = site+5) */
CAVE_BEGIN COOPCAVE_OWN_ACQUIRE
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    sub     rsp, 0x28
    REL_ABS64_RAX COOPCT_FN_OWN_ACQUIRE
    call    rax
    add     rsp, 0x28
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    push    rbp
    push    rbx
    push    rsi
    push    rdi
    REL_JMP32 COOPCT_T0
CAVE_END

/* 18. COOPCAVE_OWN_HOLD (#2B: debounce shared auto-yield inside hold window; t0 = site+8, t1 = site+0x4C5) */
CAVE_BEGIN COOPCAVE_OWN_HOLD
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    sub     rsp, 0x20
    mov     rcx, rbx
    REL_ABS64_RAX COOPCT_FN_OWN_HOLD
    call    rax
    add     rsp, 0x20
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    test    eax, eax
    jnz     1f
    mov     ecx, dword ptr [rdx + 8]
    mov     eax, ecx
    and     eax, 0x1F
    REL_JMP32 COOPCT_T0
1:
    REL_JMP32 COOPCT_T1
CAVE_END

/* 19. COOPCAVE_REPL_FAIR_Q (#3A: allow >1 deferred entity per priority up to cap 256; t0 = site+14, t1 = site+0x420) */
CAVE_BEGIN COOPCAVE_REPL_FAIR_Q
    cmp     dword ptr [r8 + 8], 256
    jge     1f
    REL_JMP32 COOPCT_T0
1:
    REL_JMP32 COOPCT_T1
CAVE_END

/* 20. COOPCAVE_REPL_DEDUP (#3B: skip Pass 2 re-send/re-defer for Pass 1 EIDs; t0 = site+9, t1 = site+0x4E4) */
CAVE_BEGIN COOPCAVE_REPL_DEDUP
    test    r9, r9
    jz      2f
    cmp     byte ptr [rsp + 0x38], 0
    jz      1f
    REL_ABS64_RAX COOPCT_PTR_REPL_P1_CNT
    cmp     dword ptr [rax], 0
    jz      1f
    mov     rax, qword ptr [rsp + 0x28]
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    sub     rsp, 0x28
    mov     r8, rax
    REL_ABS64_RAX COOPCT_FN_REPL_DEDUP
    call    rax
    add     rsp, 0x28
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    test    eax, eax
    jnz     2f
1:
    REL_JMP32 COOPCT_T0
2:
    REL_JMP32 COOPCT_T1
CAVE_END

/* 21. COOPCAVE_TRAILER_STIFF (#4A: speed-adaptive TruckOnTrailer stiffness; t0 = site+11) */
CAVE_BEGIN COOPCAVE_TRAILER_STIFF
    test    r12b, r12b
    jnz     1f
    movss   xmm6, dword ptr [rax]
    REL_JMP32 COOPCT_T0
1:
    push    rax
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    sub     rsp, 0x88
    movups  xmmword ptr [rsp + 0x20], xmm0
    movups  xmmword ptr [rsp + 0x30], xmm1
    movups  xmmword ptr [rsp + 0x40], xmm2
    movups  xmmword ptr [rsp + 0x50], xmm3
    movups  xmmword ptr [rsp + 0x60], xmm4
    movups  xmmword ptr [rsp + 0x70], xmm5
    movss   xmm2, dword ptr [rcx]
    mov     rcx, qword ptr [rbp + 0x9A0]
    mov     rdx, qword ptr [rbp - 8]
    REL_ABS64_RAX COOPCT_FN_TRAILER_STIFF
    call    rax
    movaps  xmm6, xmm0
    movups  xmm0, xmmword ptr [rsp + 0x20]
    movups  xmm1, xmmword ptr [rsp + 0x30]
    movups  xmm2, xmmword ptr [rsp + 0x40]
    movups  xmm3, xmmword ptr [rsp + 0x50]
    movups  xmm4, xmmword ptr [rsp + 0x60]
    movups  xmm5, xmmword ptr [rsp + 0x70]
    add     rsp, 0x88
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    pop     rax
    REL_JMP32 COOPCT_T0
CAVE_END

/* 22. COOPCAVE_RS_MQ_FLAG_RDI (#1D-b: ignore out-of-order ACKed flags=0x03 in MQ1/MQ2 scan) */
CAVE_BEGIN COOPCAVE_RS_MQ_FLAG_RDI
    mov     al, byte ptr [rdi + 4]
    and     al, 0x64
    cmp     al, 0x04
    je      1f
    REL_JMP32 COOPCT_T1
1:
    REL_JMP32 COOPCT_T0
CAVE_END

/* 23. COOPCAVE_RS_MQ_FLAG_RBX (#1D-b: ignore out-of-order ACKed flags=0x03 in MQ::HasUnsentData) */
CAVE_BEGIN COOPCAVE_RS_MQ_FLAG_RBX
    mov     al, byte ptr [rbx + 4]
    and     al, 0x64
    cmp     al, 0x04
    je      1f
    REL_JMP32 COOPCT_T1
1:
    REL_JMP32 COOPCT_T0
CAVE_END

/* 24. COOPCAVE_RS_MQ1_GATE (#1D-a: rate gate + zero-progress breaker before MQ1 32-pkt loop; t0=site+0x67, t1=site+7) */
CAVE_BEGIN COOPCAVE_RS_MQ1_GATE
    push    rax
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    push    rbx
    mov     rbx, rsp
    and     rsp, -16
    sub     rsp, 0x20
    mov     rcx, r14
    mov     edx, dword ptr [rbp + 0x1C8]
    REL_ABS64_RAX COOPCT_FN_RS_MQ1_GATE
    call    rax
    test    eax, eax
    mov     rsp, rbx
    pop     rbx
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    pop     rax
    jz      1f
    lea     rcx, [r14 + 0x12B8]
    REL_JMP32 COOPCT_T1
1:
    REL_JMP32 COOPCT_T0
CAVE_END

/* 25. COOPCAVE_MM_JOIN_WARN (t0 = site + 5 after mov dword ptr [rsp + 0x10], edx; push rbx) */
CAVE_BEGIN COOPCAVE_MM_JOIN_WARN
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    sub     rsp, 0x28
    REL_ABS64_RAX COOPCT_FN_MM_JOIN_WARN
    call    rax
    add     rsp, 0x28
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    mov     dword ptr [rsp + 0x10], edx
    push    rbx
    REL_JMP32 COOPCT_T0
CAVE_END

/* 26. COOPCAVE_PARTY_MM_STATE (t0 = site + 8 after push rbx; push rbp; push rsi; sub rsp, 0x70) */
CAVE_BEGIN COOPCAVE_PARTY_MM_STATE
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    sub     rsp, 0x28
    REL_ABS64_RAX COOPCT_FN_PARTY_MM_STATE
    call    rax
    add     rsp, 0x28
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    push    rbx
    push    rbp
    push    rsi
    sub     rsp, 0x70
    REL_JMP32 COOPCT_T0
CAVE_END

/* 27. COOPCAVE_DELAY_UP (live/adaptive upstream playback delay; t0 = site + 7; rax dead at 0x008A69EE) */
CAVE_BEGIN COOPCAVE_DELAY_UP
    mov     r14d, ebp
    add     r14d, eax
    REL_ABS64_RAX COOPCT_PTR_UPSTREAM_DELAY
    sub     r14d, dword ptr [rax]
    REL_JMP32 COOPCT_T0
CAVE_END

/* 0x8ABCF8: AL = destination overlap. t0 = allow, t1 = deny.
 * Original RSP is unchanged. RAX is overwritten before its next use.
 * Count only decisions changed from the previous +0x58 exemption. */
CAVE_BEGIN COOPCAVE_STRICT_TP
    test    al, al
    jnz     1f
    REL_JMP32 COOPCT_T0
1:
    mov     rax, qword ptr [rsp+0x58]
    cmp     dword ptr [rax+0x58], 0
    je      2f
    REL_ABS64_RAX COOPCT_PTR_TP_BLOCK
    lock inc dword ptr [rax]
2:
    REL_JMP32 COOPCT_T1
CAVE_END

SR_CAVE_SECTION_END g_coop_cave
