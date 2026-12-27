/*
 * caves.S — Shared x86-64 code cave templates for SR_Tweaks
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Licensed under the GNU General Public License v3.0 (see LICENSE).
 * Attribution & Modification Notice (GPL-3.0 §5(a)):
 *   - High-speed chassis "phantom thrust" mitigation (TWCAVE_PUSH_SHARE / PushShare)
 *     draws inspiration and design reference from Next Gen Gameplay by andizla
 *     (https://github.com/andizla/snowrunner-dashboard, GPL-3.0-only).
 *   - Modified and re-implemented for SR_Engine as relocatable x86-64 code caves
 *     with continuous PushShare blending, multiplayer remote-vehicle guard, and
 *     multi-Hz ice-drive integration.
 *
 * Zero COFF relocations: raw templates emitted into .rdata$twkblob / .rdata$twkdesc / .rdata$twkrel.
 * Note: local labels NEVER use 88: or 99: (reserved by sr_cave_macros.inc).
 */
#define SR_CAVE_BLOB_SEC .rdata$twkblob
#define SR_CAVE_DESC_SEC .rdata$twkdesc
#define SR_CAVE_REL_SEC  .rdata$twkrel
#define SR_CAVE_BLOB_SYM g_twk_cave_blob_begin

#include "cave_ids.h"

.intel_syntax noprefix
#include "sr_cave_macros.inc"

SR_CAVE_SECTION_BEGIN g_twk_cave

/* 1. TWCAVE_DMG (t0 = S_DMG + 18) */
CAVE_BEGIN TWCAVE_DMG
    mov     r10, rsp
    and     rsp, -16
    sub     rsp, 0x40
    mov     qword ptr [rsp + 0x28], r10
    mov     rcx, rbx
    mov     rdx, qword ptr [r10 + 0x30]
    mov     r8,  qword ptr [r10 + 0x38]
    lea     r9,  [rsp + 0x20]
    REL_ABS64_RAX TWCT_FN_DMG_REBUILD
    call    rax
    mov     r15, rax
    mov     rax, qword ptr [rsp + 0x20]
    mov     rsp, qword ptr [rsp + 0x28]
    mov     qword ptr [rbp - 0x69], r15
    mov     qword ptr [rbp - 0x59], rax
    REL_JMP32 TWCT_T0
CAVE_END

/* 2. TWCAVE_DMG_COUPLED (t0 = S_DMG_COUPLED + 12) */
CAVE_BEGIN TWCAVE_DMG_COUPLED
    REL_ABS64_RAX TWCT_PTR_HGEAR_SYNC
    mov     eax, dword ptr [rax]
    test    eax, eax
    jnz     1f
    REL_ABS64_RAX TWCT_PTR_AWD_SYNC
    mov     eax, dword ptr [rax]
    test    eax, eax
    jnz     1f
    REL_ABS64_RAX TWCT_PTR_DIST_DESC
    mov     rax, qword ptr [rax]
    test    rax, rax
    jz      1f
    cmp     rbp, rax
    je      1f
    cmp     rax, 1
    je      2f
    /* Also observe sibling methods on TruckDamageHandler. */
    REL_ABS64_RAX TWCT_PTR_DAMAGE_CLASS
    mov     rax, [rax]
    test    rax, rax
    jz      2f
    cmp     [rbp+0x48], rax
    jne     2f
1:
    push    rcx
    push    rdx
    push    r8
    push    r9
    sub     rsp, 0x20
    mov     rcx, rsi
    mov     rdx, rbp
    REL_ABS64_RAX TWCT_FN_DMG_COUPLED
    call    rax
    add     rsp, 0x20
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
2:
    mov     rdx, rsi
    mov     rcx, qword ptr [rsi + 0x10]
    REL_ABS64_RAX TWCT_GAME_SSL_VM_EXEC
    call    rax
    REL_JMP32 TWCT_T0
CAVE_END

/* 3. TWCAVE_RECOVER */
CAVE_BEGIN TWCAVE_RECOVER
    push    rcx
    sub     rsp, 0x20
    mov     rdx, rsi
    REL_ABS64_RAX TWCT_FN_RECOVER_CARGO
    call    rax
    add     rsp, 0x20
    pop     rcx
    test    eax, eax
    jnz     1f
    ret
1:
    REL_JMP32 TWCT_GAME_RECOVER_THUNK
CAVE_END

/* 4. TWCAVE_RECOVER_LOOSE (t0 = S_RECOVER_UNPACKED + 6) */
CAVE_BEGIN TWCAVE_RECOVER_LOOSE
    push    rcx
    push    rdx
    push    r8
    push    r9
    sub     rsp, 0x28
    REL_ABS64_RAX TWCT_FN_RECOVER_UNPACKED
    call    rax
    add     rsp, 0x28
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    test    al, al
    jz      1f
    xor     eax, eax
    ret
1:
    .byte   0x40, 0x53                  /* REX push rbx */
    sub     rsp, 0x30
    REL_JMP32 TWCT_T0
CAVE_END

/* 5. TWCAVE_AUTO_STEP_UP (t0 = S_AUTO_STEP_UP + 10) */
CAVE_BEGIN TWCAVE_AUTO_STEP_UP
    cmp     byte ptr [rdi + 0x74A], 0
    jne     1f
    mov     rax, qword ptr [rdi + 0x68]
    test    rax, rax
    jz      1f
    cmp     byte ptr [rax + 0x3C], 0
    jz      1f
    mov     ecx, dword ptr [rax + 0x74]
    cmp     ecx, 1
    jl      1f
    inc     ecx
    cmp     ebx, ecx
    cmovg   ebx, ecx
1:
    mov     edx, ebx
    mov     rcx, rdi
    REL_CALL32 TWCT_GAME_SET_GEAR
    REL_JMP32 TWCT_T0
CAVE_END

/* 6. TWCAVE_WATER_PADDLE (t0 = S_WATER_PADDLE + 17) */
CAVE_BEGIN TWCAVE_WATER_PADDLE
    cmp     dword ptr [rsi + 0x3C], 0x69
    jne     1f
    REL_RIP32 TWCT_CST_WPAD_DEEP,   0, maxss xmm1, dword ptr [rip + 0]
    REL_RIP32 TWCT_CST_WPAD_THRUST, 0, mulss xmm1, dword ptr [rip + 0]
1:
    mulss   xmm1, xmm0
    mulss   xmm1, dword ptr [rdi + 0xA0]
    mulss   xmm1, dword ptr [rsi + 0x28]
    REL_JMP32 TWCT_T0
CAVE_END

/* 7. TWCAVE_QUICK_WINCH (t0 = S_QUICK_WINCH + 14) */
CAVE_BEGIN TWCAVE_QUICK_WINCH
    addss   xmm4, xmm0
    mov     r10, rsp
    and     rsp, -16
    sub     rsp, 0x30
    mov     qword ptr [rsp + 0x20], r10
    mov     rcx, qword ptr [rbp - 0x60]
    mov     edx, r14d
    movaps  xmm2, xmm4
    REL_ABS64_RAX TWCT_FN_QUICK_WINCH
    call    rax
    movaps  xmm4, xmm0
    mov     rsp, qword ptr [rsp + 0x20]
    movabs  rsi, 0x6666666666666667
    REL_JMP32 TWCT_T0
CAVE_END

/* 8. TWCAVE_DIFFLOCK_STEP */
CAVE_BEGIN TWCAVE_DIFFLOCK_STEP
    sub     rsp, 0x38
    mov     qword ptr [rsp + 0x20], rcx
    movss   dword ptr [rsp + 0x28], xmm1
    movss   dword ptr [rsp + 0x2C], xmm2
    mov     eax, dword ptr [rsp + 0x190]
    mov     dword ptr [rsp + 0x30], eax
    REL_ABS64_RAX TWCT_GAME_ORIG_BRAKE
    call    rax
    mov     rcx, qword ptr [rsp + 0x20]
    movss   xmm1, dword ptr [rsp + 0x30]
    movss   xmm2, dword ptr [rsp + 0x28]
    movss   xmm3, dword ptr [rsp + 0x2C]
    REL_ABS64_RAX TWCT_FN_DIFFLOCK_STEP
    call    rax
    add     rsp, 0x38
    ret
CAVE_END

/* 9. TWCAVE_AWD_FUEL (t0 = S_AWD_FUEL + 10) */
CAVE_BEGIN TWCAVE_AWD_FUEL
    jz      1f
    movss   xmm0, dword ptr [rbx + 0xE40]
    subss   xmm0, xmm8
    movss   xmm1, dword ptr [r8 + 0xB4]
    maxss   xmm1, xmm7
    minss   xmm1, xmm8
    REL_RIP32 TWCT_CST_AWD_SPAN,  0, mulss xmm1, dword ptr [rip + 0]
    REL_RIP32 TWCT_CST_AWD_FLOOR, 0, addss xmm1, dword ptr [rip + 0]
    mulss   xmm0, xmm1
    addss   xmm0, xmm8
    mulss   xmm6, xmm0
1:
    REL_JMP32 TWCT_T0
CAVE_END

/* 10. TWCAVE_CAM_SPRING_ARM (t0 = S_CAM_SPRING_ARM + 0x285) */
CAVE_BEGIN TWCAVE_CAM_SPRING_ARM
    mov     rcx, rbx
    movss   xmm1, dword ptr [rsp + 0x44]
    sub     rsp, 0x20
    REL_ABS64_RAX TWCT_FN_CAM_ARM
    call    rax
    add     rsp, 0x20
    REL_JMP32 TWCT_T0
CAVE_END

/* 11. TWCAVE_SMART_SHIFT (t0 = S_SMART_SHIFT + 0x47) */
CAVE_BEGIN TWCAVE_SMART_SHIFT
    test    r15b, r15b
    jnz     1f
    mov     rcx, rdi
    mov     edx, ebp
    mov     r8d, esi
    movaps  xmm3, xmm9
    /* Same-step throttle and brake, retained from the shift function's arguments. */
    sub     rsp, 0x30
    movss   dword ptr [rsp + 0x20], xmm11
    movss   dword ptr [rsp + 0x28], xmm13
    REL_ABS64_RAX TWCT_FN_SMART_SHIFT
    call    rax
    add     rsp, 0x30
    REL_JMP32 TWCT_T0
1:
    mov     eax, dword ptr [rdi + 0xE0]
    REL_JMP32 TWCT_T0
CAVE_END

/* 12. TWCAVE_TOW_STUCK (t0 = S_TOW_STUCK + 14; strictly preserves EFLAGS!) */
CAVE_BEGIN TWCAVE_TOW_STUCK
    movss   xmm0, dword ptr [rbp + 0x90]
    movaps  xmm1, xmm0
    mulss   xmm0, dword ptr [r13]
    REL_RIP32 TWCT_CST_TOW_ASSIST, 0, mulss xmm1, dword ptr [rip + 0]
    maxss   xmm0, xmm1
    REL_JMP32 TWCT_T0
CAVE_END

/* 13. TWCAVE_DEBRIS_IMP (t0 = S_DEBRIS_IMP + 11) */
CAVE_BEGIN TWCAVE_DEBRIS_IMP
    mov     r10, rsp
    and     rsp, -16
    sub     rsp, 0x30
    mov     qword ptr [rsp + 0x20], r10
    mov     rcx, rbx
    REL_ABS64_RAX TWCT_FN_DEBRIS_IMP
    call    rax
    mov     rsp, qword ptr [rsp + 0x20]
    mov     rax, rbx
    lea     r11, [rsp + 0x80]
    REL_JMP32 TWCT_T0
CAVE_END

/* 14. TWCAVE_WHEEL_SOFT_BOTH (t0 = S_WHEEL_SOFT + 10, t1 = S_WHEEL_SOFT + 0x97) */
CAVE_BEGIN TWCAVE_WHEEL_SOFT_BOTH
    comiss  xmm6, xmm10
    jb      2f
    cmp     r14d, 1
    je      1f
    movss   xmm0, dword ptr [rbx + 0x22C]
    comiss  xmm0, xmm8
    jbe     3f
    REL_RIP32 TWCT_CST_INV_DEBRIS, 0, comiss xmm0, dword ptr [rip + 0]
    jbe     4f
    movaps  xmm6, xmm10
    jmp     2f
3:
    REL_RIP32 TWCT_CST_STAT_IMP_CAP, 0, minss xmm6, dword ptr [rip + 0]
    jmp     2f
1:
    REL_RIP32 TWCT_CST_TERR_CAP, 0, minss xmm6, dword ptr [rip + 0]
2:
    REL_JMP32 TWCT_T0
4:
    REL_JMP32 TWCT_T1
CAVE_END

/* 15. TWCAVE_WHEEL_SOFT_CLAMP (WheelSoftClamp=1, ImpactReshape=0) */
CAVE_BEGIN TWCAVE_WHEEL_SOFT_CLAMP
    comiss  xmm6, xmm10
    jb      2f
    cmp     r14d, 1
    je      4f
    movss   xmm0, dword ptr [rbx + 0x22C]
    comiss  xmm0, xmm8
    jbe     3f
    REL_RIP32 TWCT_CST_INV_DEBRIS, 0, comiss xmm0, dword ptr [rip + 0]
    jbe     4f
    movaps  xmm6, xmm10
    jmp     2f
3:
    REL_RIP32 TWCT_CST_STAT_IMP_CAP, 0, minss xmm6, dword ptr [rip + 0]
2:
    REL_JMP32 TWCT_T0
4:
    REL_JMP32 TWCT_T1
CAVE_END

/* 16. TWCAVE_WHEEL_SOFT_RESHAPE (WheelSoftClamp=0, ImpactReshape=1) */
CAVE_BEGIN TWCAVE_WHEEL_SOFT_RESHAPE
    comiss  xmm6, xmm10
    jb      2f
    cmp     r14d, 1
    jne     4f
    REL_RIP32 TWCT_CST_TERR_CAP, 0, minss xmm6, dword ptr [rip + 0]
2:
    REL_JMP32 TWCT_T0
4:
    REL_JMP32 TWCT_T1
CAVE_END

/* 17. TWCAVE_TOW_SNAP_GRACE */
CAVE_BEGIN TWCAVE_TOW_SNAP_GRACE
    mov     r10, rsp
    and     rsp, -16
    sub     rsp, 0x30
    mov     qword ptr [rsp + 0x20], r10
    mov     rcx, rsi
    movaps  xmm1, xmm10
    movaps  xmm2, xmm8
    movaps  xmm3, xmm6
    REL_ABS64_RAX TWCT_FN_TOW_SNAP_GRACE
    call    rax
    mov     rsp, qword ptr [rsp + 0x20]
    movaps  xmm6,  xmmword ptr [rsp + 0x150]
    movaps  xmm10, xmmword ptr [rsp + 0x110]
    movaps  xmm8,  xmmword ptr [rsp + 0x130]
    add     rsp, 0x160
    pop     rsi
    ret
CAVE_END

/* 18. TWCAVE_TOW_STEER_TRAIL (t0 = S_TOW_STEER_TRAIL + 16) */
CAVE_BEGIN TWCAVE_TOW_STEER_TRAIL
    mov     r10, rsp
    and     rsp, -16
    sub     rsp, 0x30
    mov     qword ptr [rsp + 0x28], r10
    lea     rax, [rbp + 0x90]
    mov     qword ptr [rsp + 0x20], rax
    mov     rcx, qword ptr [rdi + 8]
    mov     rdx, rbx
    lea     r8,  [rbp - 0x80]
    lea     r9,  [r10 + 0x40]
    REL_ABS64_RAX TWCT_FN_TOW_STEER_TRAIL
    call    rax
    mov     rsp, qword ptr [rsp + 0x28]
    lea     rdx, [rbp + 0x90]
    lea     rcx, [rbp + 0xA8]
    REL_JMP32 TWCT_T0
CAVE_END

/* 19. TWCAVE_HGEAR_STALL (t0 = S_HGEAR_STALL + 13, t1 = S_HGEAR_STALL + 0x23A) */
CAVE_BEGIN TWCAVE_HGEAR_STALL
    mov     r10, rsp
    and     rsp, -16
    sub     rsp, 0x30
    mov     qword ptr [rsp + 0x20], r10
    mov     rcx, qword ptr [rsi + 0x20]
    REL_ABS64_RAX TWCT_FN_HGEAR_STALL
    call    rax
    mov     rsp, qword ptr [rsp + 0x20]
    xorps   xmm1, xmm1
    comiss  xmm0, xmm1
    jb      1f
    movaps  xmm1, xmm0
    movss   dword ptr [r12 + 0x11C], xmm1
    REL_JMP32 TWCT_T1
1:
    movss   xmm1, dword ptr [r12 + 0x11C]
    REL_JMP32 TWCT_T0
CAVE_END

/*
 * 20. TWCAVE_PUSH_SHARE (t0 = S_PUSH_SHARE + 0x32)
 * High-speed chassis "phantom thrust" mitigation (PushShare):
 *   Inspired by & adapted from Next Gen Gameplay by andizla
 *   (https://github.com/andizla/snowrunner-dashboard, GPL-3.0-only).
 *   Modified in SR_Engine to scale the native chassis-vs-wheel impulse split
 *   continuously via PushShare while skipping remote co-op vehicles.
 */
CAVE_BEGIN TWCAVE_PUSH_SHARE
    /* C42AFB, ordinary split only. Validate the C41CB0 caller before
     * reading its current throttle/brake. T0=C42B2D, return=C41CB5.
     * Drive frame is 7 pushes + 210h. Caller's RSP is entry + 250h. */
    cmp     byte ptr [rdi + 0x1A4], 0
    jne     8f
    push    rax
    REL_RIP32 TWCT_T0, 0, lea rax, [rip + 0]
    sub     rax, 0xE78
    cmp     qword ptr [rsp + 0x250], rax
    pop     rax
    jne     8f
    sub     rsp, 0xC0
    mov     qword ptr [rsp + 0x20], rax
    mov     qword ptr [rsp + 0x28], rcx
    mov     qword ptr [rsp + 0x30], rdx
    mov     qword ptr [rsp + 0x38], r8
    mov     qword ptr [rsp + 0x40], r9
    mov     qword ptr [rsp + 0x48], r10
    mov     qword ptr [rsp + 0x50], r11
    movaps  xmmword ptr [rsp + 0x60], xmm1
    movaps  xmmword ptr [rsp + 0x70], xmm2
    movaps  xmmword ptr [rsp + 0x80], xmm3
    movaps  xmmword ptr [rsp + 0x90], xmm4
    movaps  xmmword ptr [rsp + 0xA0], xmm5
    movss   dword ptr [rsp + 0xB0], xmm10
    movss   dword ptr [rsp + 0xB4], xmm6
    mov     eax, dword ptr [rsp + 0x460]
    mov     dword ptr [rsp + 0xB8], eax
    mov     eax, dword ptr [rsp + 0x470]
    mov     dword ptr [rsp + 0xBC], eax
    mov     rcx, rsi
    mov     rdx, rdi
    lea     r8, [rsp + 0xA0]
    REL_ABS64_RAX TWCT_FN_ICE_DRIVE
    call    rax
    movaps  xmm1, xmmword ptr [rsp + 0x60]
    movaps  xmm2, xmmword ptr [rsp + 0x70]
    movaps  xmm3, xmmword ptr [rsp + 0x80]
    movaps  xmm4, xmmword ptr [rsp + 0x90]
    movaps  xmm5, xmmword ptr [rsp + 0xA0]
    mov     rax, qword ptr [rsp + 0x20]
    mov     rcx, qword ptr [rsp + 0x28]
    mov     rdx, qword ptr [rsp + 0x30]
    mov     r8,  qword ptr [rsp + 0x38]
    mov     r9,  qword ptr [rsp + 0x40]
    mov     r10, qword ptr [rsp + 0x48]
    mov     r11, qword ptr [rsp + 0x50]
    add     rsp, 0xC0
8:
    movaps  xmm0, xmm6
    push    rax
    mov     rax, qword ptr [rsi + 0x30]
    test    rax, rax
    jz      1f
    cmp     byte ptr [rax + 0x74A], 0
    jne     2f
1:
    REL_RIP32 TWCT_CST_PUSH_SHARE, 0, mulss xmm0, dword ptr [rip + 0]
2:
    pop     rax
    movaps  xmm1, xmm12
    subss   xmm1, xmm0
    shufps  xmm0, xmm0, 0
    mulps   xmm5, xmm0
    movaps  xmmword ptr [rbp - 0x10], xmm5
    shufps  xmm1, xmm1, 0
    mulps   xmm4, xmm1
    movaps  xmmword ptr [rbp - 0x70], xmm4
    REL_JMP32 TWCT_T0
CAVE_END

/* 21. TWCAVE_WHEEL_DIG_FPS (t0 = S_WHEEL_DIG_FPS + 12) */
CAVE_BEGIN TWCAVE_WHEEL_DIG_FPS
    mov     r10, rsp
    and     rsp, -16
    sub     rsp, 0x30
    mov     qword ptr [rsp + 0x20], r10
    mov     rcx, rax
    movaps  xmm1, xmm8
    REL_ABS64_RAX TWCT_FN_WHEEL_DIG
    call    rax
    mov     rsp, qword ptr [rsp + 0x20]
    REL_JMP32 TWCT_T0
CAVE_END

/* 22. TWCAVE_SHIFT_TIRE_SCALE (t0 = S_SHIFT_TIRE_SCALE + 9) */
CAVE_BEGIN TWCAVE_SHIFT_TIRE_SCALE
    push    r9
    push    r11
    sub     rsp, 0x20
    mov     rcx, rdi
    REL_ABS64_RAX TWCT_FN_SHIFT_TIRE
    call    rax
    movaps  xmm8, xmm0
    add     rsp, 0x20
    pop     r11
    pop     r9
    REL_JMP32 TWCT_T0
CAVE_END

/* 23. TWCAVE_COCKPIT_VEL */
CAVE_BEGIN TWCAVE_COCKPIT_VEL
    mov     rcx, rbx
    mov     rdx, rdi
    lea     r8,  [rsp + 0xA8]
    REL_ABS64_RAX TWCT_FN_COCKPIT_VEL
    jmp     rax
CAVE_END

/* 26. TWCAVE_HIGHWAY_FRIC (t0 = S_HIGHWAY_FRIC + 0x20) */
CAVE_BEGIN TWCAVE_HIGHWAY_FRIC
    mov     r10, rsp
    and     rsp, -16
    sub     rsp, 0x30
    mov     qword ptr [rsp + 0x20], r10
    mov     rcx, rdi
    movaps  xmm1, xmm6
    REL_ABS64_RAX TWCT_FN_HIGHWAY_FRIC
    call    rax
    mov     rsp, qword ptr [rsp + 0x20]
    movaps  xmm1, xmm0
    REL_JMP32 TWCT_T0
CAVE_END

/* 27. TWCAVE_STEER (t0 = S_STEER + 12) */
CAVE_BEGIN TWCAVE_STEER
    mov     rcx, rdi
    movaps  xmm1, xmm6
    mov     r8, rbx
    sub     rsp, 0x20
    REL_ABS64_RAX TWCT_FN_STEER_LIMIT
    call    rax
    add     rsp, 0x20
    movaps  xmm6, xmm0
    movaps  xmm1, xmm0
    mov     rcx, qword ptr [rdi + 0x28]
    sub     rsp, 0x20
    REL_ABS64_RAX TWCT_GAME_STEER_SET
    call    rax
    add     rsp, 0x20
    REL_JMP32 TWCT_T0
CAVE_END

/* 28. TWCAVE_TIRE_FRIC (t0 = S_TIRE_FRIC + 9) */
CAVE_BEGIN TWCAVE_TIRE_FRIC
    mov     rcx, rdi
    mov     rdx, rsi
    movaps  xmm2, xmm1
    sub     rsp, 0x20
    REL_ABS64_RAX TWCT_FN_TIRE_FRIC
    call    rax
    add     rsp, 0x20
    movaps  xmm1, xmm0
    mov     rcx, qword ptr [rdi + 0x18]
    sub     rsp, 0x20
    REL_ABS64_RAX TWCT_GAME_SET_FRIC
    call    rax
    add     rsp, 0x20
    REL_JMP32 TWCT_T0
CAVE_END

/* 29. TWCAVE_ARTIC_STEER (t0 = S_ARTIC_STEER + 7) */
CAVE_BEGIN TWCAVE_ARTIC_STEER
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    sub     rsp, 0x20
    mov     rcx, rdi
    mov     rdx, r14
    movss   xmm2, dword ptr [r12 + 0x40]
    movss   xmm3, dword ptr [rbp + 0x268]
    REL_ABS64_RAX TWCT_FN_ARTIC_STEER
    call    rax
    add     rsp, 0x20
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    REL_JMP32 TWCT_T0
CAVE_END

/* 33. TWCAVE_SCOUT_SNORKEL (t0 = S_SCOUT_SNORKEL + 9) */
CAVE_BEGIN TWCAVE_SCOUT_SNORKEL
    push    rax
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    mov     r10, rsp
    and     rsp, -16
    sub     rsp, 0x40
    mov     qword ptr [rsp + 0x30], r10
    movaps  xmmword ptr [rsp + 0x20], xmm3
    mov     rcx, rsi
    movaps  xmm1, xmm6
    movaps  xmm2, xmm7
    mov     r9d, r15d
    REL_ABS64_RAX TWCT_FN_SCOUT_SNORKEL
    call    rax
    movaps  xmm3, xmmword ptr [rsp + 0x20]
    mov     rsp, qword ptr [rsp + 0x30]
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    pop     rax
    addss   xmm6, xmm3
    movss   dword ptr [rbp + 0x10], xmm6
    REL_JMP32 TWCT_T0
CAVE_END

/* 34. TWCAVE_WATER_BODY_RAMP (t0 = S_WATER_BODY_RAMP + 16) */
CAVE_BEGIN TWCAVE_WATER_BODY_RAMP
    movss   xmm0, dword ptr [rbp - 0x80]
    cmp     dword ptr [r14 + 0x3C], 0x69
    jne     1f
    movaps  xmm1, xmm6
    REL_RIP32 TWCT_CST_INV_WDEPTH, 0, mulss xmm1, dword ptr [rip + 0]
    maxss   xmm1, xmm9
    minss   xmm1, xmm10
    movaps  xmm2, xmm1
    REL_RIP32 TWCT_CST_TWO,   0, mulss xmm2, dword ptr [rip + 0]
    REL_RIP32 TWCT_CST_THREE, 0, movss xmm3, dword ptr [rip + 0]
    subss   xmm3, xmm2
    mulss   xmm1, xmm1
    mulss   xmm1, xmm3
    REL_RIP32 TWCT_CST_WRAMP_SPAN,  0, mulss xmm1, dword ptr [rip + 0]
    REL_RIP32 TWCT_CST_WRAMP_FLOOR, 0, addss xmm1, dword ptr [rip + 0]
    mulss   xmm0, xmm1
1:
    shufps  xmm0, xmm0, 0
    mulps   xmm4, xmm0
    movaps  xmmword ptr [rbp + 0x40], xmm4
    REL_JMP32 TWCT_T0
CAVE_END

/* 35. TWCAVE_CONTACT_HARD_CAP (t0 = S_CONTACT_HARD_CAP + 13) */
CAVE_BEGIN TWCAVE_CONTACT_HARD_CAP
    REL_RIP32 TWCT_CST_HARD_CAP, 0, movss xmm0, dword ptr [rip + 0]
    minss   xmm0, xmm1
    comiss  xmm5, xmm0
    jbe     5f
    push    rax
    push    rcx
    push    rdx
    mov     rax, qword ptr [r14 + 0x30]
    mov     rcx, qword ptr [r14 + 0x38]
    test    rax, rax
    jz      3f
    test    rcx, rcx
    jz      3f
    test    dword ptr [rcx + 0x3C], 0x7FFFFFFF
    jnz     1f
    test    dword ptr [rax + 0x3C], 0x7FFFFFFF
    jz      3f
    mov     rdx, qword ptr [r14 + 0x40]
    jmp     2f
1:
    test    dword ptr [rax + 0x3C], 0x7FFFFFFF
    jnz     3f
    mov     rdx, qword ptr [r14 + 0x48]
2:
    test    rdx, rdx
    jz      3f
    REL_ABS64_RAX TWCT_PTR_CHASSIS_XFORMS
    mov     ecx, 32
6:
    cmp     qword ptr [rax + rcx*8 - 8], rdx
    je      4f
    dec     ecx
    jnz     6b
    /* Wheels: apply hard cap ONLY when contact is stiff hard contact (tau >= 0.999f, finite). */
    cmp     dword ptr [r14 + 0x24], 0x3F7FBE77
    jb      3f
    cmp     dword ptr [r14 + 0x24], 0x7F800000
    jae     3f
    REL_ABS64_RAX TWCT_PTR_WHEEL_XFORMS
    mov     ecx, 64
7:
    cmp     qword ptr [rax + rcx*8 - 8], rdx
    je      4f
    dec     ecx
    jnz     7b
3:
    pop     rdx
    pop     rcx
    pop     rax
    comiss  xmm5, xmm1
    jbe     5f
    subss   xmm4, xmm5
    addss   xmm3, xmm5
    jmp     5f
4:
    pop     rdx
    pop     rcx
    pop     rax
    subss   xmm0, xmm5
    addss   xmm4, xmm0
    subss   xmm3, xmm0
5:
    REL_JMP32 TWCT_T0
CAVE_END

/* 36. TWCAVE_MUD_THRUST_GATE (t0 = S_MUD_THRUST_GATE + 13, t1 = g_mud_thrust_skip_target) */
CAVE_BEGIN TWCAVE_MUD_THRUST_GATE
    comiss  xmm0, dword ptr [rdi + 0x110]
    jae     2f
    cmp     dword ptr [rsi + 0x3C], 0x68
    jne     1f
    push    rbp
    mov     rbp, rsp
    and     rsp, -16
    sub     rsp, 0xC0
    mov     qword ptr [rsp + 0x20], rax
    mov     qword ptr [rsp + 0x28], rcx
    mov     qword ptr [rsp + 0x30], rdx
    mov     qword ptr [rsp + 0x38], r8
    mov     qword ptr [rsp + 0x40], r9
    mov     qword ptr [rsp + 0x48], r10
    mov     qword ptr [rsp + 0x50], r11
    movaps  xmmword ptr [rsp + 0x60], xmm0
    movaps  xmmword ptr [rsp + 0x70], xmm1
    movaps  xmmword ptr [rsp + 0x80], xmm2
    movaps  xmmword ptr [rsp + 0x90], xmm3
    movaps  xmmword ptr [rsp + 0xA0], xmm4
    movaps  xmmword ptr [rsp + 0xB0], xmm5
    mov     rcx, rdi
    REL_ABS64_RAX TWCT_FN_MUD_THRUST_ALLOW
    call    rax
    movaps  xmm0, xmmword ptr [rsp + 0x60]
    movaps  xmm1, xmmword ptr [rsp + 0x70]
    movaps  xmm2, xmmword ptr [rsp + 0x80]
    movaps  xmm3, xmmword ptr [rsp + 0x90]
    movaps  xmm4, xmmword ptr [rsp + 0xA0]
    movaps  xmm5, xmmword ptr [rsp + 0xB0]
    mov     rcx, qword ptr [rsp + 0x28]
    mov     rdx, qword ptr [rsp + 0x30]
    mov     r8,  qword ptr [rsp + 0x38]
    mov     r9,  qword ptr [rsp + 0x40]
    mov     r10, qword ptr [rsp + 0x48]
    mov     r11, qword ptr [rsp + 0x50]
    test    eax, eax
    mov     rax, qword ptr [rsp + 0x20]
    mov     rsp, rbp
    pop     rbp
    jz      2f
1:
    REL_JMP32 TWCT_T0
2:
    REL_JMP32 TWCT_T1
CAVE_END

/* Final signed wheel command before abs/epsilon test and impulse conversion.
 * RSI = action, XMM10 = scalar. The following comiss replaces all flags. */
CAVE_BEGIN TWCAVE_SHIFT_TORQUE
    sub     rsp, 0xB0
    mov     qword ptr [rsp + 0x20], rax
    mov     qword ptr [rsp + 0x28], rcx
    mov     qword ptr [rsp + 0x30], rdx
    mov     qword ptr [rsp + 0x38], r8
    mov     qword ptr [rsp + 0x40], r9
    mov     qword ptr [rsp + 0x48], r10
    mov     qword ptr [rsp + 0x50], r11
    movaps  xmmword ptr [rsp + 0x60], xmm1
    movaps  xmmword ptr [rsp + 0x70], xmm2
    movaps  xmmword ptr [rsp + 0x80], xmm3
    movaps  xmmword ptr [rsp + 0x90], xmm4
    movaps  xmmword ptr [rsp + 0xA0], xmm5
    mov     rcx, rsi
    movaps  xmm1, xmm10
    REL_ABS64_RAX TWCT_FN_SHIFT_TORQUE
    call    rax
    movaps  xmm1, xmmword ptr [rsp + 0x60]
    movaps  xmm2, xmmword ptr [rsp + 0x70]
    movaps  xmm3, xmmword ptr [rsp + 0x80]
    movaps  xmm4, xmmword ptr [rsp + 0x90]
    movaps  xmm5, xmmword ptr [rsp + 0xA0]
    mov     rax, qword ptr [rsp + 0x20]
    mov     rcx, qword ptr [rsp + 0x28]
    mov     rdx, qword ptr [rsp + 0x30]
    mov     r8,  qword ptr [rsp + 0x38]
    mov     r9,  qword ptr [rsp + 0x40]
    mov     r10, qword ptr [rsp + 0x48]
    mov     r11, qword ptr [rsp + 0x50]
    add     rsp, 0xB0
    movaps  xmm0, xmm10
    andps   xmm0, xmm8
    REL_JMP32 TWCT_T0
CAVE_END

/* 38. Only reached on the load-clear path. The two exits resume at the
 * stock jump or normal load smoothing. +D8 itself remains untouched. */
CAVE_BEGIN TWCAVE_SHIFT_HANDOVER
    pushfq
    sub     rsp, 0xC8
    mov     qword ptr [rsp + 0x20], rax
    mov     qword ptr [rsp + 0x28], rcx
    mov     qword ptr [rsp + 0x30], rdx
    mov     qword ptr [rsp + 0x38], r8
    mov     qword ptr [rsp + 0x40], r9
    mov     qword ptr [rsp + 0x48], r10
    mov     qword ptr [rsp + 0x50], r11
    movaps  xmmword ptr [rsp + 0x60], xmm0
    movaps  xmmword ptr [rsp + 0x70], xmm1
    movaps  xmmword ptr [rsp + 0x80], xmm2
    movaps  xmmword ptr [rsp + 0x90], xmm3
    movaps  xmmword ptr [rsp + 0xA0], xmm4
    movaps  xmmword ptr [rsp + 0xB0], xmm5
    mov     rcx, rsi
    movss   xmm1, dword ptr [rsp + 0x14C]
    REL_ABS64_RAX TWCT_FN_SHIFT_HANDOVER
    call    rax
    movaps  xmm0, xmmword ptr [rsp + 0x60]
    movaps  xmm1, xmmword ptr [rsp + 0x70]
    movaps  xmm2, xmmword ptr [rsp + 0x80]
    movaps  xmm3, xmmword ptr [rsp + 0x90]
    movaps  xmm4, xmmword ptr [rsp + 0xA0]
    movaps  xmm5, xmmword ptr [rsp + 0xB0]
    mov     rcx, qword ptr [rsp + 0x28]
    mov     rdx, qword ptr [rsp + 0x30]
    mov     r8,  qword ptr [rsp + 0x38]
    mov     r9,  qword ptr [rsp + 0x40]
    mov     r10, qword ptr [rsp + 0x48]
    mov     r11, qword ptr [rsp + 0x50]
    test    eax, eax
    mov     rax, qword ptr [rsp + 0x20]
    lea     rsp, [rsp + 0xC8]
    jnz     1f
    popfq
    mov     dword ptr [rsi + 0xB4], r13d
    REL_JMP32 TWCT_T0
1:
    popfq
    REL_JMP32 TWCT_T1
CAVE_END

/* Wheel branch only. Preserve the stock contact address before reserving
 * shadow space. The C wrapper forwards the native call exactly once. */
CAVE_BEGIN TWCAVE_SOIL_WHEEL
    mov     r9, rax
    movaps  xmm2, xmm5
    lea     rdx, [rsp+0x40]
    mov     rcx, rsi
    sub     rsp, 0x30
    REL_ABS64_RAX TWCT_T1
    mov     [rsp+0x20], rax
    REL_ABS64_RAX TWCT_FN_SOIL_WHEEL
    call    rax
    add     rsp, 0x30
    REL_JMP32 TWCT_T0
CAVE_END

/* D13861, just before the native score branch. Save the unrounded
 * grid phases, cover, score, native threshold and depth-limit flag. */
CAVE_BEGIN TWCAVE_SOIL_GATE
    cvttss2si eax, xmm0
    sub     rsp, 0xd0
    movss   [rsp+0x20], xmm10
    movss   [rsp+0x24], xmm14
    movss   [rsp+0x28], xmm11
    mov     [rsp+0x2c], esi
    mov     [rsp+0x30], eax
    movzx   eax, r14b
    mov     [rsp+0x34], eax
    mov     [rsp+0x38], rcx
    mov     [rsp+0x40], rdx
    mov     [rsp+0x48], r8
    mov     [rsp+0x50], r9
    mov     [rsp+0x58], r10
    mov     [rsp+0x60], r11
    movaps  [rsp+0x70], xmm0
    movaps  [rsp+0x80], xmm1
    movaps  [rsp+0x90], xmm2
    movaps  [rsp+0xa0], xmm3
    movaps  [rsp+0xb0], xmm4
    movaps  [rsp+0xc0], xmm5
    lea     rcx, [rsp+0xd0]
    mov     edx, r12d
    mov     r8d, r15d
    lea     r9, [rsp+0x20]
    REL_ABS64_RAX TWCT_FN_SOIL_GATE
    call    rax
    movaps  xmm0, [rsp+0x70]
    movaps  xmm1, [rsp+0x80]
    movaps  xmm2, [rsp+0x90]
    movaps  xmm3, [rsp+0xa0]
    movaps  xmm4, [rsp+0xb0]
    movaps  xmm5, [rsp+0xc0]
    mov     eax, [rsp+0x30]
    mov     rcx, [rsp+0x38]
    mov     rdx, [rsp+0x40]
    mov     r8,  [rsp+0x48]
    mov     r9,  [rsp+0x50]
    mov     r10, [rsp+0x58]
    mov     r11, [rsp+0x60]
    add     rsp, 0xd0
    cmp     esi, eax
    REL_JMP32 TWCT_T0
CAVE_END

/* D13AF3. All volatile registers are dead before LeaveCriticalSection.
 * Reuse the exact lock pointer saved at D13289 for native unwinding. */
CAVE_BEGIN TWCAVE_SOIL_END
    mov     rcx, rsp
    movzx   edx, bl
    sub     rsp, 0x20
    REL_ABS64_RAX TWCT_FN_SOIL_END
    call    rax
    add     rsp, 0x20
    mov     rcx, [rsp+0x68]
    REL_JMP32 TWCT_T0
CAVE_END

/* Tail relays at existing CALLs retain the caller's stack and shadow space. */
CAVE_BEGIN TWCAVE_REF_CALL
    REL_ABS64_RAX TWCT_T0
    jmp     rax
CAVE_END

/* 13FD92E. Native subresource is zero. Only when a measured draw is
 * active pass the current staging object in r8 to the forwarding hook. */
CAVE_BEGIN TWCAVE_REF_UPLOAD
    REL_ABS64_RAX TWCT_T1
    cmp     dword ptr [rax], 0
    jne     1f
    jmp     qword ptr [r10+0x180]
1:
    mov     r8, rbx
    REL_ABS64_RAX TWCT_T0
    jmp     rax
CAVE_END

/* 116275E tail relay. RSI=context, RDI=slot. The original return address
 * of 1162700 is above its saved RSI, shadow space and this CALL's return. */
CAVE_BEGIN TWCAVE_REF_SLOT
    cmp     edi, 4
    jne     1f
    lea     r8, [rsi+10000]
    cmp     rcx, r8
    jne     1f
    mov     r8, rsi
    mov     r9, [rsp+0x30]
    REL_ABS64_RAX TWCT_T0
    jmp     rax
1:
    REL_JMP32 TWCT_T1
CAVE_END

/* 1163F25: retain native RCX/EDX/R8 and forward the live material record
 * as the fourth argument. Tail relay preserves the original return slot. */
CAVE_BEGIN TWCAVE_MATERIAL_CB
    mov     r9, rbx
    REL_ABS64_RAX TWCT_T0
    jmp     rax
CAVE_END

/* Wheel event accepted, before EnterCriticalSection. RSP is already aligned.
 * No volatile register survives the original lock call. */
CAVE_BEGIN TWCAVE_WHEEL_DAMAGE
    mov     rcx, [rdi+0x98]
    lea     rdx, [rsp+0x60]
    sub     rsp, 0x20
    REL_ABS64_RAX TWCT_FN_WHEEL_DAMAGE
    call    rax
    add     rsp, 0x20
    mov     r12, [rdi+0xb8]
    REL_JMP32 TWCT_T0
CAVE_END

/* SSL STORE_LOCAL. Keep unrelated assignments entirely in the VM.
 * This opcode calls the variant assignment helper immediately after the replay. */
CAVE_BEGIN TWCAVE_DAMAGE_STORE
    cmp     r14d, 0x7fffe43b
    je      1f
    cmp     r14d, 0x7fffef3b
    je      2f
    cmp     r14d, 0x7fffff3b
    jne     4f
    cmp     dword ptr [rbp+0x10f0], 6
    je      3f
    jmp     4f
1:
    cmp     dword ptr [rbp+0x10f0], 842
    je      3f
    jmp     4f
2:
    cmp     dword ptr [rbp+0x10f0], 1102
    jne     4f
3:
    mov     rcx, r15
    mov     edx, [rbp+0x10f0]
    sub     rsp, 0x20
    REL_ABS64_RAX TWCT_FN_DAMAGE_STORE
    call    rax
    add     rsp, 0x20
4:
    mov     eax, r14d
    shr     rax, 8
    REL_JMP32 TWCT_T0
CAVE_END

/* C53CA7, after sampling and before the depth store and force threshold.
 * XMM10 is published, XMM6 controls entry. Water takes another branch. */
CAVE_BEGIN TWCAVE_MUD_CONTACT
    cmp     dword ptr [rsi + 0x3C], 0x68
    jne     1f
    comiss  xmm10, xmm9
    jbe     1f
    push    rbp
    mov     rbp, rsp
    and     rsp, -16
    sub     rsp, 0xC0
    mov     qword ptr [rsp + 0x20], rax
    mov     qword ptr [rsp + 0x28], rcx
    mov     qword ptr [rsp + 0x30], rdx
    mov     qword ptr [rsp + 0x38], r8
    mov     qword ptr [rsp + 0x40], r9
    mov     qword ptr [rsp + 0x48], r10
    mov     qword ptr [rsp + 0x50], r11
    movaps  xmmword ptr [rsp + 0x60], xmm0
    movaps  xmmword ptr [rsp + 0x70], xmm1
    movaps  xmmword ptr [rsp + 0x80], xmm2
    movaps  xmmword ptr [rsp + 0x90], xmm3
    movaps  xmmword ptr [rsp + 0xA0], xmm4
    movaps  xmmword ptr [rsp + 0xB0], xmm5
    mov     rcx, [rdi + 0x18]
    REL_ABS64_RAX TWCT_FN_MUD_CONTACT
    call    rax
    movaps  xmm0, xmmword ptr [rsp + 0x60]
    movaps  xmm1, xmmword ptr [rsp + 0x70]
    movaps  xmm2, xmmword ptr [rsp + 0x80]
    movaps  xmm3, xmmword ptr [rsp + 0x90]
    movaps  xmm4, xmmword ptr [rsp + 0xA0]
    movaps  xmm5, xmmword ptr [rsp + 0xB0]
    mov     rcx, qword ptr [rsp + 0x28]
    mov     rdx, qword ptr [rsp + 0x30]
    mov     r8,  qword ptr [rsp + 0x38]
    mov     r9,  qword ptr [rsp + 0x40]
    mov     r10, qword ptr [rsp + 0x48]
    mov     r11, qword ptr [rsp + 0x50]
    test    eax, eax
    mov     rax, qword ptr [rsp + 0x20]
    mov     rsp, rbp
    pop     rbp
    jz      1f
    xorps   xmm10, xmm10
    xorps   xmm6, xmm6
1:
    movss   [rdi + 0x178], xmm10
    REL_JMP32 TWCT_T0
CAVE_END

/* Both impulse locals are final. The next original call clobbers volatile registers. */
CAVE_BEGIN TWCAVE_LOW_DRIVE
    REL_RIP32 TWCT_T0, 0, lea rax, [rip + 0]
    sub rax, 0xe7f
    cmp [rsp + 0x248], rax
    jne 1f
    mov rcx, rsi
    mov rdx, rdi
    mov r8d, r13d
    mov r9, rsp
    REL_ABS64_RAX TWCT_FN_LOW_DRIVE
    call rax
1:
    mov rbx, [rdi + 0x18]
    mov rcx, rbx
    REL_JMP32 TWCT_T0
CAVE_END

/* C42D5B: final inertia-weighted angular impulse. Original next call
 * clobbers volatile registers. T0=C42D62, return=C41CB5. */
CAVE_BEGIN TWCAVE_GEAR_COAST
    cmp dword ptr [rsi+0x74], 0
    je 1f
    REL_RIP32 TWCT_T0, 0, lea rax, [rip + 0]
    sub rax, 0x10ad
    cmp [rsp+0x248], rax
    jne 1f
    mov rcx, rsi
    mov rdx, rdi
    mov r8d, r13d
    mov r9, rsp
    REL_ABS64_RAX TWCT_FN_GEAR_COAST
    call rax
1:
    mov rbx, [rdi+0x18]
    mov rcx, rbx
    REL_JMP32 TWCT_T0
CAVE_END

SR_CAVE_SECTION_END g_twk_cave
