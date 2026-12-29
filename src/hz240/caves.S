/*
 * caves.S — x86-64 code cave templates for 240Hz.asi
 * Assembled into .rdata$cblob / .rdata$cdesc / .rdata$crel with zero COFF
 * relocations; emit_cave() copies templates into RX memory and patches slots.
 */
#include "cave_ids.h"

.intel_syntax noprefix
#include "sr_cave_macros.inc"

SR_CAVE_SECTION_BEGIN g_cave

/* Accumulated 2D friction cone clamp (CT_T0 = stick_tgt, CT_T1 = merge_tgt) */
.macro FRIC_ACCUM_2D reg_u, reg_v, reg_r, ptr_reg
    movss   xmm0, dword ptr [\ptr_reg]
    addss   xmm0, \reg_u
    movss   xmm1, dword ptr [\ptr_reg + 4]
    addss   xmm1, \reg_v
    unpcklps xmm0, xmm1
    movaps  xmm3, xmm0
    mulps   xmm3, xmm3
    movaps  xmm2, xmm3
    shufps  xmm2, xmm2, 0x55
    addss   xmm3, xmm2
    movaps  xmm2, \reg_r
    mulss   xmm2, xmm2
    ucomiss xmm3, xmm2
    ja      1f
    REL_JMP32 CT_T0
1:
    sqrtss  xmm3, xmm3
    movaps  xmm2, \reg_r
    divss   xmm2, xmm3
    movss   dword ptr [\ptr_reg + 8], xmm2
    shufps  xmm2, xmm2, 0
    mulps   xmm0, xmm2
    movaps  \reg_u, xmm0
    subss   \reg_u, dword ptr [\ptr_reg]
    shufps  \reg_u, \reg_u, 0
    movaps  \reg_v, xmm0
    shufps  \reg_v, \reg_v, 0x55
    subss   \reg_v, dword ptr [\ptr_reg + 4]
    shufps  \reg_v, \reg_v, 0
    REL_JMP32 CT_T1
.endm

/* Accumulated 3D friction cone clamp (CT_T0 = stick_tgt, CT_T1 = merge_tgt) */
.macro FRIC_ACCUM_3D reg_u
    movss   xmm0, dword ptr [rdi]
    addss   xmm0, \reg_u
    movss   xmm1, dword ptr [rdi + 4]
    addss   xmm1, xmm7
    unpcklps xmm0, xmm1
    movss   xmm2, dword ptr [rdi + 8]
    divss   xmm2, dword ptr [rbx + 0x88]
    movaps  xmm1, xmm2
    addss   xmm2, xmm8
    movlhps xmm0, xmm2
    movaps  xmm3, xmm0
    mulps   xmm3, xmm3
    movaps  xmm2, xmm3
    shufps  xmm2, xmm2, 0x55
    addss   xmm3, xmm2
    movaps  xmm2, xmm3
    shufps  xmm2, xmm2, 0xAA
    addss   xmm3, xmm2
    movaps  xmm2, xmm4
    mulss   xmm2, xmm2
    ucomiss xmm3, xmm2
    ja      1f
    REL_JMP32 CT_T0
1:
    sqrtss  xmm3, xmm3
    movaps  xmm2, xmm4
    divss   xmm2, xmm3
    movss   dword ptr [rdi + 0x0C], xmm2
    shufps  xmm2, xmm2, 0
    mulps   xmm0, xmm2
    movaps  \reg_u, xmm0
    subss   \reg_u, dword ptr [rdi]
    shufps  \reg_u, \reg_u, 0
    movaps  xmm7, xmm0
    shufps  xmm7, xmm7, 0x55
    subss   xmm7, dword ptr [rdi + 4]
    shufps  xmm7, xmm7, 0
    movaps  xmm8, xmm0
    shufps  xmm8, xmm8, 0xAA
    subss   xmm8, xmm1
    shufps  xmm8, xmm8, 0
    REL_JMP32 CT_T1
.endm

/* ------------------------------------------------------------------ */
/* Suspension, Engine, Winch, Handbrake                                */
/* ------------------------------------------------------------------ */
CAVE_BEGIN CAVE_B1
    REL_RIP32 CT_SUSP_STRENGTH, 0, mulss xmm0, dword ptr [rip + 0]
    REL_RIP32 CT_ONE,           0, minss xmm0, dword ptr [rip + 0]
    movss   dword ptr [rbx + 0xBC], xmm0
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_B2
    REL_RIP32 CT_SUSP_DAMPING, 0, mulss xmm0, dword ptr [rip + 0]
    REL_RIP32 CT_B2_CAP,       0, minss xmm0, dword ptr [rip + 0]
    movss   dword ptr [rbx + 0xC0], xmm0
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_ENG
    REL_RIP32 CT_INV_SUBSTEPS, 0, mulss xmm0, dword ptr [rip + 0]
    movss   dword ptr [rdi + 0x80], xmm0
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_WINCH
    REL_RIP32 CT_WINCH_STRENGTH, 0, mulss xmm0, dword ptr [rip + 0]
    movss   dword ptr [rbx + 4], xmm0
    ret
CAVE_END

CAVE_BEGIN CAVE_HB
    pop     rax
    REL_RIP32 CT_INV_SUBSTEPS, 0, mulss xmm1, dword ptr [rip + 0]
    push    rax
    REL_JMP32 CT_T0
CAVE_END

/* ------------------------------------------------------------------ */
/* Water & Mud                                                         */
/* ------------------------------------------------------------------ */
/* Observe XYZ and pre-clamp support / drag. The body and linear sites enter via CALL,
 * the thrust site via JMP. Preserve volatile state and Win64 home space.
 * No sink in standalone. Body outputs default to identity even on early return. */
.macro FLUID_SAMPLE kind
    pushfq
    push    rax
    REL_ABS64_RAX CT_FLUID_OBSERVER
    mov     rax, [rax]
    test    rax, rax
    jz      8f
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
.if \kind == 2
    sub     rsp, 0xB0
.elseif \kind == 0 || \kind == 4
    sub     rsp, 0xF8
.else
    sub     rsp, 0xB8
.endif
    movaps  [rsp + 0x30], xmm0
    movaps  [rsp + 0x40], xmm1
    movaps  [rsp + 0x50], xmm2
    movaps  [rsp + 0x60], xmm3
    movaps  [rsp + 0x70], xmm4
    movaps  [rsp + 0x80], xmm5
    /* [rsp+90h] is private scratch beyond all volatile saves. */
.if \kind == 3 || \kind == 4
    /* Capture the two operands BEFORE addss and maxss. */
.if \kind == 3
    mov     rcx, rbx
    mov     edx, [r14 + 0x3C]
    movss   xmm2, [rbp + 0x44]
    REL_RIP32 CT_WATER_VEC, 0, movaps xmm0, xmmword ptr [rip + 0]
.else
    mov     rcx, [rdi + 0x18]
    mov     edx, [rsi + 0x3C]
    /* game RSP = local RSP + 8 (CALL) + 64 (pushes) + 0xF8 */
    movss   xmm2, [rsp + 0x174]
    REL_RIP32 CT_WWAT_LIN, 0, movaps xmm0, xmmword ptr [rip + 0]
.endif
    cmp     edx, 0x69
    je      5f
.if \kind == 3
    REL_RIP32 CT_MUD_VEC, 0, movaps xmm0, xmmword ptr [rip + 0]
.else
    REL_RIP32 CT_WMUD_LIN, 0, movaps xmm0, xmmword ptr [rip + 0]
.endif
5:
    shufps  xmm0, xmm0, 0x55
    unpcklps xmm1, xmm2
    movq    xmm1, xmm1
    mulps   xmm0, xmm1
.elseif \kind == 0
    mov     rcx, rbx
    mov     edx, [r14 + 0x3C]
    movaps  xmm0, [rbp + 0x40]
    /* Reproduce C55615..21. Y in the stack vector still lacks support. */
    shufps  xmm0, xmm0, 0xE1
    movss   xmm0, xmm1
    shufps  xmm0, xmm0, 0xE1
    mulps   xmm0, xmm14
    movss   xmm2, [rbp + 0x104]
    movss   [rsp + 0xA0], xmm2
    movaps  xmm2, xmm14
    shufps  xmm2, xmm2, 0x55
    REL_RIP32 CT_WATER_ACTIVE, 1, cmp dword ptr [rip + 0], 0
    jne     4f
    xorps   xmm2, xmm2
4:
    movss   [rsp + 0xA4], xmm2
    mov     dword ptr [rsp + 0xA8], 0x3F800000
    mov     dword ptr [rsp + 0xAC], 0
.else
    mov     rcx, [rdi + 0x18]
    mov     edx, [rsi + 0x3C]
.if \kind == 2
    /* Thrust is added before final wheel scaling at C54725. */
    movaps  xmm0, xmm3
    cmp     edx, 0x69
    je      6f
    REL_RIP32 CT_WMUD_LIN, 0, mulps xmm0, xmmword ptr [rip + 0]
    jmp     7f
6:
    REL_RIP32 CT_WWAT_LIN, 0, mulps xmm0, xmmword ptr [rip + 0]
7:
.endif
.endif
    movaps  [rsp + 0x90], xmm0
.if \kind == 0
    movss   [rsp + 0x9C], xmm6
.endif
    lea     r8, [rsp + 0x90]
    mov     r9d, \kind
.if \kind == 3
    /* C555FF: attenuate only the speed-corrected support in saved xmm1.
       The signed drag at rbp+44h is still added by the original instruction. */
    mov     dword ptr [r8 + 8], 0x3F800000
    cmp     edx, 0x68
    jne     9f
    REL_RIP32 CT_MUD_ACTIVE, 1, cmp dword ptr [rip + 0], 0
    je      9f
    movss   [r8 + 12], xmm6
    mov     r9d, 8
9:
.endif
.if \kind == 0 || \kind == 4
.if \kind == 4
    /* Wheel pre-flow XZ multiplier, separate from support and paddle. */
    mov     dword ptr [r8 + 8], 0x3F800000
    cmp     edx, 0x69
    jne     1f
    mov     r9d, 7
    REL_RIP32 CT_WHEEL_WATER_ACTIVE, 0, mov r10d, dword ptr [rip + 0]
    mov     [r8 + 0x5C], r10d
    movaps  xmm0, [rsp + 0x170]
    REL_RIP32 CT_WWAT_LIN, 0, mulps xmm0, xmmword ptr [rip + 0]
    movaps  [r8 + 0x10], xmm0
    movss   [r8 + 0x40], xmm10
    jmp     9f
1:
.endif
    cmp     edx, 0x68
    jne     9f
.if \kind == 4
    REL_RIP32 CT_WHEEL_MUD_ACTIVE, 0, mov r10d, dword ptr [rip + 0]
.else
    REL_RIP32 CT_MUD_ACTIVE, 0, mov r10d, dword ptr [rip + 0]
.endif
    mov     [r8 + 0x5C], r10d
.if \kind == 0
    /* C55609: point, face index, grid dimensions and both local edge vectors.
       RBP offsets from C54EAB..C54F87. Never dereference cached game pointers. */
    mov     r9d, 5
    movaps  [r8 + 0x20], xmm13
    mov     r10d, [rbp + 0x4B0]
    mov     [r8 + 0x50], r10d
    mov     r11, [rbp - 0x38]
    mov     [r8 + 0x54], r11
    cmp     r10d, 5
    ja      9f
    lea     r10, [r10 + r10*2]
    movups  xmm0, [rbp + r10*4 + 0x180]
    movaps  [r8 + 0x30], xmm0
    movups  xmm0, [rbp + r10*4 + 0x130]
    movaps  [r8 + 0x40], xmm0
.else
    /* C5411F: post-limit drag before support, flow and paddle. xmm4 still
       holds the magnitude before the 8-unit cap. Game RSP = local + 140h. */
    mov     r9d, 6
    movaps  xmm0, [rsp + 0x170]
    REL_RIP32 CT_WMUD_LIN, 0, movaps xmm2, xmmword ptr [rip + 0]
    movss   [r8 + 0x0C], xmm2
    mulps   xmm0, xmm2
    movaps  [r8 + 0x10], xmm0
    movups  xmm0, [rdi + 0x148]
    movaps  [r8 + 0x20], xmm0
    movups  xmm0, [rdi + 0x154]
    movaps  [r8 + 0x30], xmm0
    movss   [r8 + 0x40], xmm10
    movss   xmm0, [rdi + 0x94]
    movss   [r8 + 0x44], xmm0
    movq    xmm0, [rdi + 0x16C]
    movq    [r8 + 0x48], xmm0
    movss   [r8 + 0x50], xmm4
    movss   xmm0, [rsi + 0x2C]
    movss   [r8 + 0x54], xmm0
.endif
9:
.endif
    call    rax
.if \kind == 3
    cmp     dword ptr [rsp + 0x98], 0x3F800000
    je      1f
    movss   xmm0, [rsp + 0x40]
    mulss   xmm0, [rsp + 0x98]
    movss   [rsp + 0x40], xmm0
1:
.endif
.if \kind == 0
    /* C55611 reads XZ from the frame, Y from the saved xmm1 low lane. */
    cmp     dword ptr [rsp + 0xA8], 0x3F800000
    je      2f
    movss   xmm0, [rbp + 0x40]
    mulss   xmm0, [rsp + 0xA8]
    movss   [rbp + 0x40], xmm0
    movss   xmm0, [rbp + 0x48]
    mulss   xmm0, [rsp + 0xA8]
    movss   [rbp + 0x48], xmm0
2:
    cmp     dword ptr [r14 + 0x3C], 0x69
    jne     3f
    cmp     dword ptr [rsp + 0xAC], 0
    je      3f
    movss   xmm0, [rsp + 0x40]
    addss   xmm0, [rsp + 0xAC]
    movss   [rsp + 0x40], xmm0
3:
.elseif \kind == 4
    cmp     dword ptr [rsp + 0x98], 0x3F800000
    je      3f
    movss   xmm0, [rsp + 0x170]
    mulss   xmm0, [rsp + 0x98]
    movss   [rsp + 0x170], xmm0
    movss   xmm0, [rsp + 0x178]
    mulss   xmm0, [rsp + 0x98]
    movss   [rsp + 0x178], xmm0
3:
.endif
    movaps  xmm0, [rsp + 0x30]
    movaps  xmm1, [rsp + 0x40]
    movaps  xmm2, [rsp + 0x50]
    movaps  xmm3, [rsp + 0x60]
    movaps  xmm4, [rsp + 0x70]
    movaps  xmm5, [rsp + 0x80]
.if \kind == 2
    add     rsp, 0xB0
.elseif \kind == 0 || \kind == 4
    add     rsp, 0xF8
.else
    add     rsp, 0xB8
.endif
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
8:
    pop     rax
    popfq
.endm

CAVE_BEGIN CAVE_WATER
    REL_RIP32 CT_MUD_VEC, 0, movaps xmm14, xmmword ptr [rip + 0]
    cmp     dword ptr [r14 + 0x3C], 0x69
    jne     1f
    REL_RIP32 CT_WATER_VEC, 0, movaps xmm14, xmmword ptr [rip + 0]
1:
    FLUID_SAMPLE 0
    ret
CAVE_END

CAVE_BEGIN CAVE_WHEEL_SUB_ANG
    cmp     dword ptr [rsi + 0x3C], 0x69
    je      1f
    REL_RIP32 CT_WMUD_ANG, 0, mulps xmm11, xmmword ptr [rip + 0]
    ret
1:
    REL_RIP32 CT_WWAT_ANG, 0, mulps xmm11, xmmword ptr [rip + 0]
    ret
CAVE_END

CAVE_BEGIN CAVE_WHEEL_SUB_LIN
    cmp     dword ptr [rsi + 0x3C], 0x69
    je      1f
    REL_RIP32 CT_WMUD_LIN, 0, mulps xmm0, xmmword ptr [rip + 0]
    jmp     2f
1:
    REL_RIP32 CT_WWAT_LIN, 0, mulps xmm0, xmmword ptr [rip + 0]
2:
    FLUID_SAMPLE 1
    ret
CAVE_END

CAVE_BEGIN CAVE_WHEEL_SUB_THRUST
    mulps   xmm3, xmm4
    cmp     dword ptr [rsi + 0x3C], 0x69
    je      1f
    REL_RIP32 CT_WMUD_THRUST, 0, mulps xmm3, xmmword ptr [rip + 0]
    jmp     2f
1:
    REL_RIP32 CT_WWAT_THRUST, 0, mulps xmm3, xmmword ptr [rip + 0]
2:
    FLUID_SAMPLE 2
    movaps  xmm0, xmmword ptr [rsp + 0x30]
    REL_JMP32 CT_T0
CAVE_END

/* ------------------------------------------------------------------ */
/* Hydraulic                                                           */
/* ------------------------------------------------------------------ */
CAVE_BEGIN CAVE_HYD
    REL_RIP32 CT_HYD_SCALE, 0, mulss xmm6, dword ptr [rip + 0]
    movss   dword ptr [r15 + 0x1C], xmm6
    REL_JMP32 CT_T0
CAVE_END

/* ------------------------------------------------------------------ */
/* ContactFriction                                                     */
/* ------------------------------------------------------------------ */
CAVE_BEGIN CAVE_FRIC_BUILD_ROLL
    mulss   xmm0, dword ptr [r14 + 0x18]
    divss   xmm0, dword ptr [r14 + 0x14]
    REL_RIP32 CT_FRIC_SCALE, 0, mulss xmm0, dword ptr [rip + 0]
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_FRIC_BUILD_2D3D
    mulss   xmm9, dword ptr [r14 + 0x18]
    divss   xmm9, dword ptr [r14 + 0x14]
    REL_RIP32 CT_FRIC_SCALE, 0, mulss xmm9, dword ptr [rip + 0]
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_FRIC_2D_564_RDI
    FRIC_ACCUM_2D xmm5, xmm6, xmm4, rdi
CAVE_END

CAVE_BEGIN CAVE_FRIC_2D_674_RDI
    FRIC_ACCUM_2D xmm6, xmm7, xmm4, rdi
CAVE_END

CAVE_BEGIN CAVE_FRIC_2D_546_RAX
    FRIC_ACCUM_2D xmm5, xmm4, xmm6, rax
CAVE_END

CAVE_BEGIN CAVE_FRIC_3D_5
    FRIC_ACCUM_3D xmm5
CAVE_END

CAVE_BEGIN CAVE_FRIC_3D_6
    FRIC_ACCUM_3D xmm6
CAVE_END

/* ------------------------------------------------------------------ */
/* Winch Reel                                                          */
/* ------------------------------------------------------------------ */
CAVE_BEGIN CAVE_WINCH_REEL
    sub     rsp, 0x20
    mov     rcx, rdi
    mov     rdx, rsi
    REL_ABS64_RAX CT_FN_WINCH_REEL
    call    rax
    movaps  xmm1, xmm0
    add     rsp, 0x20
    REL_JMP32 CT_T0
CAVE_END

/* ------------------------------------------------------------------ */
/* Brake                                                               */
/* ------------------------------------------------------------------ */
CAVE_BEGIN CAVE_BRAKE
    REL_RIP32 CT_THRESH_999, 0, ucomiss xmm6, dword ptr [rip + 0]
    jae     1f
    movaps  xmm1, xmm7
    subss   xmm1, xmm6
    xorps   xmm0, xmm0
    maxss   xmm1, xmm0
    sqrtss  xmm1, xmm1
    sqrtss  xmm1, xmm1
    jmp     3f
1:
    REL_RIP32 CT_STEP_PHASE, 1, cmp dword ptr [rip + 0], 0
    jnz     2f
    xorps   xmm1, xmm1
    jmp     3f
2:
    movaps  xmm1, xmm7
3:
    mov     rcx, rbx
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_HB_BRAKE
    REL_RIP32 CT_STEP_PHASE, 1, cmp dword ptr [rip + 0], 0
    jnz     1f
    xorps   xmm1, xmm1
    movaps  xmmword ptr [rsp + 0x20], xmm1
    mov     rax, qword ptr [rcx]
    lea     rdx, [rsp + 0x20]
    call    qword ptr [rax + 0xA0]
1:
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_BRAKE_LOCK_PURE
    test    bpl, bpl
    jz      1f
    REL_RIP32 CT_STEP_PHASE, 1, cmp dword ptr [rip + 0], 0
    jnz     2f
1:
    mov     rcx, qword ptr [rdi + 0x108]
    test    rcx, rcx
    REL_JMP32 CT_T0
2:
    REL_JMP32 CT_T1
CAVE_END

CAVE_BEGIN CAVE_BRAKE_LOCK_SPEED
    test    bpl, bpl
    jz      1f
    REL_RIP32 CT_STEP_PHASE, 1, cmp dword ptr [rip + 0], 0
    jnz     2f
    mov     rax, qword ptr [rsi + 0x30]
    test    rax, rax
    jz      1f
    mov     rax, qword ptr [rax + 0x60]
    test    rax, rax
    jz      1f
    mov     rax, qword ptr [rax + 0x230]
    test    rax, rax
    jz      1f
    movups  xmm2, xmmword ptr [rax + 0x230]
    mulps   xmm2, xmm2
    movaps  xmm0, xmm2
    shufps  xmm0, xmm0, 0x55
    addss   xmm0, xmm2
    shufps  xmm2, xmm2, 0xAA
    addss   xmm2, xmm0
    REL_RIP32 CT_BRAKE_LOCK_V2, 0, comiss xmm2, dword ptr [rip + 0]
    jb      1f
    xor     bpl, bpl
1:
    mov     rcx, qword ptr [rdi + 0x108]
    test    rcx, rcx
    REL_JMP32 CT_T0
2:
    REL_JMP32 CT_T1
CAVE_END

/* ------------------------------------------------------------------ */
/* Drive                                                               */
/* ------------------------------------------------------------------ */
CAVE_BEGIN CAVE_DRIVE_DT
    REL_RIP32 CT_DRIVE_DT, 0, mulss xmm10, dword ptr [rip + 0]
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_DRIVE_REACTION
    REL_RIP32 CT_DRIVE_REACT, 0, mulss xmm3, dword ptr [rip + 0]
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_DRIVE_OVERSPEED
    REL_RIP32 CT_DRIVE_OVERSPEED, 0, mulss xmm0, dword ptr [rip + 0]
    REL_JMP32 CT_T0
CAVE_END

/* ------------------------------------------------------------------ */
/* ContactRecovery                                                     */
/* ------------------------------------------------------------------ */
CAVE_BEGIN CAVE_CONTACT_RHS
    mulss   xmm3, dword ptr [r14 + 0x20]
    movss   xmm0, dword ptr [r14 + 0x24]
    REL_RIP32 CT_THRESH_999, 0, ucomiss xmm0, dword ptr [rip + 0]
    jb      1f
    REL_RIP32 CT_RHS_NORM, 0, mulss xmm3, dword ptr [rip + 0]
    jmp     2f
1:
    REL_RIP32 CT_CONTACT_BOUNCE, 0, mulss xmm3, dword ptr [rip + 0]
2:
    movss   dword ptr [rbx + 0x0C], xmm3
    cmp     dword ptr [rsp + 0x28], 0
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_LIMIT_RHS
    movss   xmm3, dword ptr [rdx + 0x20]
    REL_RIP32 CT_RHS_NORM, 0, mulss xmm3, dword ptr [rip + 0]
    mulps   xmm8, xmm7
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_LIMIT_BOUNDS
    REL_RIP32 CT_RHS_NORM, 0, mulss xmm2, dword ptr [rip + 0]
    mulss   xmm0, xmm2
    mulss   xmm1, xmm2
    movss   xmm3, dword ptr [r10 + 0x0C]
    xorps   xmm5, xmm5
    movaps  xmm4, xmm3
    subss   xmm4, xmm0
    ucomiss xmm4, xmm5
    jbe     1f
    REL_RIP32 CT_LIMIT_RATIO, 0, mulss xmm4, dword ptr [rip + 0]
    movaps  xmm0, xmm3
    subss   xmm0, xmm4
1:
    movaps  xmm4, xmm3
    subss   xmm4, xmm1
    ucomiss xmm5, xmm4
    jbe     2f
    REL_RIP32 CT_LIMIT_RATIO, 0, mulss xmm4, dword ptr [rip + 0]
    movaps  xmm1, xmm3
    subss   xmm1, xmm4
2:
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_ANG_LIMIT_RHS
    movss   xmm1, dword ptr [rbp + 0x50]
    movss   xmm2, dword ptr [rbp + 0x54]
    movss   xmm3, dword ptr [rsi + 0x08]
    xorps   xmm5, xmm5
    subss   xmm1, xmm0
    ucomiss xmm1, xmm5
    jbe     1f
    REL_RIP32 CT_LIMIT_BOUNCE, 0, mulss xmm1, dword ptr [rip + 0]
    jmp     2f
1:
    REL_RIP32 CT_RHS_NORM, 0, mulss xmm1, dword ptr [rip + 0]
2:
    addss   xmm1, xmm0
    subss   xmm2, xmm0
    ucomiss xmm5, xmm2
    jbe     3f
    REL_RIP32 CT_LIMIT_BOUNCE, 0, mulss xmm2, dword ptr [rip + 0]
    jmp     4f
3:
    REL_RIP32 CT_RHS_NORM, 0, mulss xmm2, dword ptr [rip + 0]
4:
    addss   xmm2, xmm0
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_ANG_FRIC_RHS
    movaps  xmm2, xmmword ptr [rdx - 0x20]
    movss   xmm0, dword ptr [rsi + 0x20]
    REL_RIP32 CT_RHS_NORM, 0, mulss xmm0, dword ptr [rip + 0]
    movss   xmm3, dword ptr [r10 + r8 - 0x0C]
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_SOFT_EFF
    REL_RIP32 CT_SOFT_RHS_NORM, 0, movss xmm0, dword ptr [rip + 0]
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_SOFT_RHS
    movss   xmm3, dword ptr [rdx + 0x20]
    REL_RIP32 CT_SOFT_RHS_NORM, 0, mulss xmm3, dword ptr [rip + 0]
    mulps   xmm8, xmm7
    REL_JMP32 CT_T0
CAVE_END

/* ------------------------------------------------------------------ */
/* Core / Breakable / Camera / BodyDig / Launch                        */
/* ------------------------------------------------------------------ */
CAVE_BEGIN CAVE_ACTIVE_SUSP
    movss   xmm0, dword ptr [rcx + 0xDE0]
    REL_RIP32 CT_INV_SUBSTEPS, 0, mulss xmm0, dword ptr [rip + 0]
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_BREAKABLE
    mov     r10, rsp
    and     rsp, -16
    sub     rsp, 0x40
    mov     qword ptr [rsp + 0x20], r10
    mov     qword ptr [rsp + 0x28], rdx
    movaps  xmmword ptr [rsp + 0x30], xmm3
    mov     rcx, rdi
    movaps  xmm1, xmm3
    mov     r9, qword ptr [rdx + 0x70]
    movss   xmm2, dword ptr [rdi + 0x44]
    REL_ABS64_RAX CT_FN_BREAKABLE
    call    rax
    movaps  xmm7, xmm0
    movaps  xmm3, xmmword ptr [rsp + 0x30]
    xorps   xmm4, xmm4
    mov     rdx, qword ptr [rsp + 0x28]
    mov     rsp, qword ptr [rsp + 0x20]
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_SUB_BODY_ANG
    addss   xmm0, xmm0
    minss   xmm0, xmm10
    REL_RIP32 CT_INV_SUBSTEPS, 0, mulss xmm0, dword ptr [rip + 0]
    subss   xmm10, xmm0
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_CAM_FP
    mov     rcx, rbx
    mov     rdx, rsp
    sub     rsp, 0x20
    REL_ABS64_RAX CT_FN_CAM_FP
    call    rax
    add     rsp, 0x20
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_PHYS_STEP_TICK
    REL_RIP32 CT_PHYS_STEP, 0, inc dword ptr [rip + 0]
    REL_RIP32 CT_STEP_PHASE, 0, mov ecx, dword ptr [rip + 0]
    inc     ecx
    REL_RIP32 CT_SUBSTEP_N, 0, cmp ecx, dword ptr [rip + 0]
    jb      1f
    xor     ecx, ecx
1:
    REL_RIP32 CT_STEP_PHASE, 0, mov dword ptr [rip + 0], ecx
    inc     r14d
    mov     rcx, qword ptr [r15 + 0x20]
    REL_RIP32 CT_WORLD_PTR, 0, mov qword ptr [rip + 0], rcx
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_FRAME_DT_CAP
    movaps  xmm1, xmm6
    REL_RIP32 CT_FRAME_DT_CAP, 0, minss xmm1, dword ptr [rip + 0]
    mov     rcx, qword ptr [r15 + 0x20]
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_DEACT_GATE
    REL_RIP32 CT_STEP_PHASE, 1, cmp dword ptr [rip + 0], 0
    jnz     1f
    movzx   eax, byte ptr [rcx + 0x3EF]
    REL_JMP32 CT_T0
1:
    REL_JMP32 CT_T1
CAVE_END

CAVE_BEGIN CAVE_DEACT_INTEG_S
    REL_RIP32 CT_STEP_PHASE, 1, cmp dword ptr [rip + 0], 0
    jnz     1f
    movzx   eax, byte ptr [rbx + 0x11]
    inc     eax
    mov     byte ptr [rbx + 0x11], al
    REL_JMP32 CT_T0
1:
    REL_JMP32 CT_T1
CAVE_END

CAVE_BEGIN CAVE_DEACT_INTEG_M
    REL_RIP32 CT_STEP_PHASE, 1, cmp dword ptr [rip + 0], 0
    jnz     1f
    movzx   eax, byte ptr [rdi + 0x11]
    inc     eax
    mov     byte ptr [rdi + 0x11], al
    REL_JMP32 CT_T0
1:
    REL_JMP32 CT_T1
CAVE_END

CAVE_BEGIN CAVE_BODY_DIG
    sub     rsp, 0x30
    movss   dword ptr [rsp + 0x20], xmm2
    mov     rcx, rbx
    mov     rdx, rsi
    REL_ABS64_RAX CT_FN_BODY_DIG
    call    rax
    movss   xmm2, dword ptr [rsp + 0x20]
    add     rsp, 0x30
    test    eax, eax
    jz      1f
    mov     rcx, qword ptr [rbp + 0x08]
    lea     rdx, [rsp + 0x30]
    REL_JMP32 CT_T0
1:
    REL_JMP32 CT_T1
CAVE_END

CAVE_BEGIN CAVE_WHEEL_VFWD
    movss   xmm0, dword ptr [rbx + 0x170]
    REL_RIP32 CT_WHEEL_VFWD_KEEP, 0, mulss xmm0, dword ptr [rip + 0]
    REL_RIP32 CT_WHEEL_VFWD_NEW,  0, mulss xmm2, dword ptr [rip + 0]
    addss   xmm2, xmm0
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_PLANT_DMG
    REL_RIP32 CT_PLANT_DMG, 0, mulss xmm6, dword ptr [rip + 0]
    /* D57C8F: rdi is the plant listener, +18h its rigid body. */
    sub     rsp, 0x30
    mov     [rsp+0x20], rax
    mov     rcx, rax
    mov     rdx, [rdi+0x18]
    movaps  xmm2, xmm6
    movss   xmm3, dword ptr [rax+0xA8]
    REL_ABS64_RAX CT_FN_PLANT_OBSERVE
    call    rax
    mov     rax, [rsp+0x20]
    add     rsp, 0x30
    addss   xmm6, dword ptr [rax + 0xA8]
    REL_JMP32 CT_T0
CAVE_END

/* Release plant-damage scaling without observation hook call or inflight atomic. */
CAVE_BEGIN CAVE_PLANT_DMG_FAST
    REL_RIP32 CT_PLANT_DMG, 0, mulss xmm6, dword ptr [rip + 0]
    addss   xmm6, dword ptr [rax + 0xA8]
    REL_JMP32 CT_T0
CAVE_END

/* D53687. Preserve volatile registers and compare the single original sample.
 * Both game functions have aligned RSP at the displaced instruction. */
CAVE_BEGIN CAVE_PLANT_CHECK
    push    rax
    mov     eax, [rax+0xA8]
    test    eax, eax
    jz      1f
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    push    rax
    sub     rsp, 0x80
    movaps  [rsp+0x20], xmm0
    movaps  [rsp+0x30], xmm1
    movaps  [rsp+0x40], xmm2
    movaps  [rsp+0x50], xmm3
    movaps  [rsp+0x60], xmm4
    movaps  [rsp+0x70], xmm5
    mov     rcx, [rsp+0xB8]
    xor     edx, edx
    movaps  xmm2, xmm0
    movd    xmm3, eax
    REL_ABS64_RAX CT_FN_PLANT_OBSERVE
    call    rax
    movaps  xmm0, [rsp+0x20]
    movaps  xmm1, [rsp+0x30]
    movaps  xmm2, [rsp+0x40]
    movaps  xmm3, [rsp+0x50]
    movaps  xmm4, [rsp+0x60]
    movaps  xmm5, [rsp+0x70]
    add     rsp, 0x80
    pop     rax
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
1:
    push    rax
    comiss  xmm0, dword ptr [rsp]
    pop     rax
    pop     rax
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_CLIENT_MOVE_POS
    movaps  xmm0, xmm4
    REL_RIP32 CT_CLIENT_POS_VEC, 0, mulps xmm0, xmmword ptr [rip + 0]
    movaps  xmmword ptr [rsp + 0x70], xmm0
    movaps  xmmword ptr [rsp + 0x80], xmm0
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_MALLEABLE_SCALE
    test    rcx, rcx
    jz      2f
    REL_RIP32 CT_ONE, 0, ucomiss xmm1, dword ptr [rip + 0]
    jae     1f
    REL_RIP32 CT_INV_SUBSTEPS, 0, mulss xmm1, dword ptr [rip + 0]
1:
    movss   dword ptr [rcx + 0x40], xmm1
2:
    ret
CAVE_END

CAVE_BEGIN CAVE_LAUNCH
    push    rax
    mov     rax, qword ptr [rsi + 0x30]
    test    rax, rax
    jz      2f
    cmp     byte ptr [rax + 0x74A], 0
    jne     2f
    pop     rax
    cmp     dword ptr [rsi + 0x74], 0
    jle     1f
    cmp     byte ptr [rsi + 0x3C], 0
    jne     0f
    cmp     dword ptr [rsi + 0x74], 1
    jle     1f
0:
    movss   xmm0, dword ptr [rsp + 0x48]
    xorps   xmm2, xmm2
    subss   xmm2, xmm0
    maxss   xmm0, xmm2
    REL_RIP32 CT_LAUNCH_INV_W, 0, mulss xmm0, dword ptr [rip + 0]
    xorps   xmm2, xmm2
    maxss   xmm0, xmm2
    REL_RIP32 CT_ONE, 0, movss xmm2, dword ptr [rip + 0]
    minss   xmm0, xmm2
    REL_RIP32 CT_LAUNCH_RNG, 0, mulss xmm0, dword ptr [rip + 0]
    REL_RIP32 CT_LAUNCH_MIN, 0, addss xmm0, dword ptr [rip + 0]
    mulss   xmm10, xmm0
1:
    mulss   xmm10, dword ptr [rsi + 0xCC]
    REL_JMP32 CT_T0
2:
    pop     rax
    jmp     1b
CAVE_END

CAVE_BEGIN CAVE_SHIFT_KICK
    REL_RIP32 CT_SHIFT_KICK, 0, mulss xmm7, dword ptr [rip + 0]
    movss   dword ptr [rsp + 0x50], xmm7
    mov     byte ptr [rbp + 0x150], 1
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_BRAKE_POW
    REL_RIP32 CT_THRESH_999, 0, ucomiss xmm6, dword ptr [rip + 0]
    jae     1f
    movaps  xmm0, xmm7
    subss   xmm0, xmm6
    xorps   xmm2, xmm2
    maxss   xmm0, xmm2
    mov     r10, rsp
    and     rsp, -16
    sub     rsp, 0x90
    mov     qword ptr [rsp + 0x20], r10
    mov     qword ptr [rsp + 0x28], rax
    mov     qword ptr [rsp + 0x30], rdx
    mov     qword ptr [rsp + 0x38], r8
    mov     qword ptr [rsp + 0x40], r9
    mov     qword ptr [rsp + 0x48], r11
    movaps  xmmword ptr [rsp + 0x50], xmm2
    movaps  xmmword ptr [rsp + 0x60], xmm3
    movaps  xmmword ptr [rsp + 0x70], xmm4
    movaps  xmmword ptr [rsp + 0x80], xmm5
    REL_ABS64_RAX CT_FN_BRAKE_POW
    call    rax
    movaps  xmm1, xmm0
    movaps  xmm5, xmmword ptr [rsp + 0x80]
    movaps  xmm4, xmmword ptr [rsp + 0x70]
    movaps  xmm3, xmmword ptr [rsp + 0x60]
    movaps  xmm2, xmmword ptr [rsp + 0x50]
    mov     r11, qword ptr [rsp + 0x48]
    mov     r9,  qword ptr [rsp + 0x40]
    mov     r8,  qword ptr [rsp + 0x38]
    mov     rdx, qword ptr [rsp + 0x30]
    mov     rax, qword ptr [rsp + 0x28]
    mov     rsp, qword ptr [rsp + 0x20]
    jmp     3f
1:
    REL_RIP32 CT_STEP_PHASE, 1, cmp dword ptr [rip + 0], 0
    jnz     2f
    xorps   xmm1, xmm1
    jmp     3f
2:
    movaps  xmm1, xmm7
3:
    mov     rcx, rbx
    REL_JMP32 CT_T0
CAVE_END

/* ------------------------------------------------------------------ */
/* Contact penetration recovery: soft vs hard split                   */
/* ------------------------------------------------------------------ */
CAVE_BEGIN CAVE_CONTACT_PEN_VEL
    movss   xmm0, dword ptr [r14 + 0x24]
    REL_RIP32 CT_THRESH_999, 0, ucomiss xmm0, dword ptr [rip + 0]
    jb      1f
    REL_RIP32 CT_PEN_DECAY_HARD, 0, movss xmm0, dword ptr [rip + 0]
    REL_RIP32 CT_ONE,            0, movss xmm2, dword ptr [rip + 0]
    jmp     2f
1:
    REL_RIP32 CT_PEN_DECAY_SOFT, 0, movss xmm0, dword ptr [rip + 0]
    REL_RIP32 CT_PEN_VEL_SOFT,   0, movss xmm2, dword ptr [rip + 0]
2:
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_BODY_SUPPORT
    FLUID_SAMPLE 3
    addss   xmm1, [rbp + 0x44]
    ret
CAVE_END

CAVE_BEGIN CAVE_WHEEL_SUPPORT
    FLUID_SAMPLE 4
    addss   xmm1, [rsp + 0x3C]
    ret
CAVE_END


/* D33C20 has aligned RSP and 32 bytes of outgoing home space. Use
 * fresh home space to leave game stack arguments and callback outputs intact.
 * Each observer gets the original frame, live body and phase-specific value. */
.macro ICE_CALL phase
    mov ecx, \phase
    mov rdx, rbx
    mov r8, rsp
    sub rsp, 0x20
    REL_ABS64_RAX CT_FN_ICE
    call rax
    add rsp, 0x20
.endm

CAVE_BEGIN CAVE_ICE_ENTER
    mov rbx, [rcx+0x30]
    mov [rsp], rcx
    mov r9, rcx
    ICE_CALL 0
    mov rcx, [rsp]
    cmp byte ptr [rcx+0x48], 0
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_ICE_SAMPLE
    call qword ptr [rdi+0xF0]
    mov [rsp], al
    movd r9d, xmm8
    shl r9, 32
    movzx eax, al
    or r9, rax
    ICE_CALL 1
    mov al, [rsp]
    REL_JMP32 CT_T0
CAVE_END

/* The original virtual calls must see the original RSP, vtable and
 * arguments. Only nonvolatile registers are live after each call. */
.macro ICE_WRITE phase, offset, velocity
    mov [rsp], rax
    mov [rsp+8], rcx
    mov [rsp+16], rdx
    movd r9d, xmm7
    /* RDI remains the live medium across both Win64 calls. */
    mov r10d, [rdi+0x3C]
    shl r10, 32
    or r9, r10
    .if \phase == 2
    /* Phase 8 is linear phase 2 with a private XYZ slot above shadow space. */
    mov ecx, 8
    mov rdx, rbx
    mov r8, rsp
    sub rsp, 0x30
    REL_ABS64_RAX CT_FN_ICE
    call rax
    cmp eax, -1
    jne 4f
    mov rcx, [rsp+0x38]
    mov rdx, [rsp+0x40]
    mov eax, [rdx+12]
    mov [rsp+0x2c], eax
    lea rdx, [rsp+0x20]
    mov rax, [rsp+0x30]
    call qword ptr [rax+\offset]
    add rsp, 0x30
    jmp 2f
4:
    add rsp, 0x30
    .else
    ICE_CALL \phase
    .endif
    mov rcx, [rsp+8]
    mov rdx, [rsp+16]
    test eax, eax
    jz 1f
    /* Private vector. Keep original W, and original Y when its factor is zero. */
    movd xmm1, eax
    shr rax, 32
    sub rsp, 0x30
    movups xmm0, [rdx]
    movaps [rsp+0x20], xmm0
    test eax, eax
    jz 3f
    movd xmm2, eax
    movss xmm0, [rbx+\velocity+4]
    mulss xmm0, xmm2
    movss [rsp+0x24], xmm0
3:
    movss xmm0, [rbx+\velocity]
    mulss xmm0, xmm1
    movss [rsp+0x20], xmm0
    movss xmm0, [rbx+\velocity+8]
    mulss xmm0, xmm1
    movss [rsp+0x28], xmm0
    lea rdx, [rsp+0x20]
    mov rax, [rsp+0x30]
    call qword ptr [rax+\offset]
    add rsp, 0x30
    jmp 2f
1:
    mov rax, [rsp]
    call qword ptr [rax+\offset]
2:
    ICE_CALL (\phase+1)
    REL_JMP32 CT_T0
.endm
CAVE_BEGIN CAVE_ICE_LINEAR
    ICE_WRITE 2, 0x98, 0x230
CAVE_END
CAVE_BEGIN CAVE_ICE_ANGULAR
    ICE_WRITE 4, 0xA0, 0x240
CAVE_END
CAVE_BEGIN CAVE_ICE_EXIT
    ICE_CALL 6
    lea r11, [rsp+0xB0]
    REL_JMP32 CT_T0
CAVE_END

/* D55362: r13 retains the event, rdi retains the listener context. */
CAVE_BEGIN CAVE_ICE_BREAK
    mov r9, [r13+8]
    ICE_CALL 7
    mov rcx, r13
    mov rax, [rcx+8]
    mov r9, [rax+0x28]
    REL_JMP32 CT_T0
CAVE_END

/* D5353B after the empty phantom test. Replicate the branches through
 * D53550. D533EF consumes AL: 1 retires the slot, 0 leaves it live. */
CAVE_BEGIN CAVE_ICE_IDLE
    test r11b, r11b
    jnz 2f
    cmp byte ptr [rax+0x1a], 0
    jne 2f
    mov rcx, rax
    mov rdx, r13
    mov r8, r12
    sub rsp, 0x20
    mov r9d, 3
    cmp byte ptr [rax+0x19], 0
    jne 5f
    mov r9d, 5
5:
    REL_ABS64_RAX CT_FN_ICE_IDLE
    call rax
    add rsp, 0x20
    test eax, eax
    js 3f
    jnz 1f
    cmp byte ptr [r13+0x42], 0
    jne 2f
1:
    REL_JMP32 CT_T0
2:
    mov al, 1
    jmp 4f
3:
    xor eax, eax
4:
    REL_JMP32 CT_T1
CAVE_END

/* D52B10. Keep pose and block together, rejoin before instancing. */
CAVE_BEGIN CAVE_ICE_POSE
    mov rcx, [r14+rsi+0x18]
    cmp dword ptr [r13+0x50], 0x656349
    jne 1f
    sub rsp, 0x20
    mov rdx, r13
    mov r8, r12
    xor r9d, r9d
    REL_ABS64_RAX CT_FN_ICE_IDLE
    call rax
    add rsp, 0x20
    test eax, eax
    jnz 2f
    mov rcx, [r14+rsi+0x18]
1:
    REL_JMP32 CT_T0
2:
    REL_JMP32 CT_T1
CAVE_END

/* D5328E. The phantom bounds are already written on the stack. */
CAVE_BEGIN CAVE_ICE_LIST
    mov rcx, [r14+rsi+0x18]
    mov rdx, r13
    mov r8, r12
    mov r9d, 1
    sub rsp, 0x20
    REL_ABS64_RAX CT_FN_ICE_IDLE
    call rax
    add rsp, 0x20
    test eax, eax
    jnz 1f
    mov r8, [r15+0xa8]
    REL_JMP32 CT_T0
1:
    REL_JMP32 CT_T1
CAVE_END

/* D519E2. Never alter serialization, activators or no-restore requests. */
CAVE_BEGIN CAVE_ICE_UNLOAD
    test r14b, r14b
    jz 2f
    sub rsp, 0x30
    mov [rsp+0x20], r9
    mov rcx, r15
    mov rdx, rdi
    mov r8, r13
    mov r9d, 8
    test r12b, r12b
    jz 3f
    or r9d, 1
3:
    cmp qword ptr [rbp+0x70], 0
    je 4f
    or r9d, 2
4:
    REL_ABS64_RAX CT_FN_ICE_IDLE
    call rax
    mov r9, [rsp+0x20]
    add rsp, 0x30
    test eax, eax
    jz 1f
    xor r12d, r12d
1:
    REL_JMP32 CT_T0
2:
    REL_JMP32 CT_T1
CAVE_END

/* D52FE1 is reached only with manager+72 and slot+96 both zero. */
CAVE_BEGIN CAVE_ICE_MOTION
    test r9b, r9b
    jnz 1f
    mov rcx, [r14+rsi+0x18]
    cmp byte ptr [rcx+0x19], 1
    jne 2f
    mov rdx, r13
    mov r8, r12
    sub rsp, 0x20
    REL_ABS64_RAX CT_FN_ICE_MOTION
    call rax
    add rsp, 0x20
    xor r11d, r11d
    test eax, eax
    jz 2f
1:
    REL_JMP32 CT_T0
2:
    REL_JMP32 CT_T1
CAVE_END

/* D52670: native activation succeeded and the block tree has an entry.
 * Both exits consume this entry via D52794. Preserve all nonvolatile state. */
CAVE_BEGIN CAVE_ICE_REPLAY
    cmp dword ptr [r13+0x50], 0x656349
    jne 1f
    mov rcx, rsi
    mov rdx, r13
    mov r8, rbx
    sub rsp, 0x20
    REL_ABS64_RAX CT_FN_ICE_REPLAY
    call rax
    add rsp, 0x20
    test eax, eax
    jnz 2f
1:
    mov rcx, [rbx+0x30]
    sub rcx, [rbx+0x28]
    REL_JMP32 CT_T0
2:
    REL_JMP32 CT_T1
CAVE_END

/* All three probes follow native calls in D52350. The outgoing frame
 * already owns Win64 home space. Restore displaced instructions/flags. */
CAVE_BEGIN CAVE_ICE_RETIRED
    cmp dword ptr [r13+0x50], 0x656349
    jne 1f
    lea rcx, [r14+rsi]
    mov rdx, r13
    xor r8d, r8d
    xor r9d, r9d
    REL_ABS64_RAX CT_FN_ICE_LIFE
    call rax
1:
    mov [rsp+0x28], rdi
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_ICE_CREATED
    mov [rsi+0x18], rax
    cmp dword ptr [r13+0x50], 0x656349
    jne 1f
    mov rcx, rsi
    mov rdx, r13
    mov r8d, 1
    xor r9d, r9d
    REL_ABS64_RAX CT_FN_ICE_LIFE
    call rax
    mov rax, [rsi+0x18]
1:
    test rax, rax
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_ICE_REPLAYED
    cmp dword ptr [r13+0x50], 0x656349
    jne 1f
    mov rcx, rsi
    mov rdx, r13
    mov r8d, 2
    mov r9, r15
    REL_ABS64_RAX CT_FN_ICE_LIFE
    call rax
1:
    inc r14d
    mov rax, [rsi+0x18]
    REL_JMP32 CT_T0
CAVE_END

/* D50301: return the exact original RAX to the native AL test. */
CAVE_BEGIN CAVE_ICE_SHOW
    REL_CALL32 CT_T1
    sub rsp, 0x30
    mov [rsp+0x20], rax
    mov rcx, r12
    mov rdx, rbx
    xor r8d, r8d
    movzx r9d, al
    REL_ABS64_RAX CT_FN_ICE_VISUAL
    call rax
    mov rax, [rsp+0x20]
    add rsp, 0x30
    REL_JMP32 CT_T0
CAVE_END

/* D4FD41, just after the native hide request. */
CAVE_BEGIN CAVE_ICE_HIDE
    mov rcx, r13
    mov rdx, r14
    mov r8, rsi
    mov r9d, 256
    REL_ABS64_RAX CT_FN_ICE_VISUAL
    call rax
    mov rbx, rsi
    mov rdx, [rbp+0x28]
    REL_JMP32 CT_T0
CAVE_END

/* After both motion calls. R13D is the wheel loop index. */
.macro ICE_APPLIED extra
    mov rcx, rsi
    mov rdx, rdi
    mov r8d, r13d
    .if \extra
        or r8d, 0x10000
    .else
        /* C42B90: XMM10 survives both Win64 calls. Preserve its bits
         * even on the tiny-command bypass (no dt multiply there). */
        movd eax, xmm10
        shl rax, 32
        or r8, rax
    .endif
    lea r9, [rbp-0x70]
    REL_ABS64_RAX CT_FN_ICE_APPLY
    call rax
.endm
CAVE_BEGIN CAVE_ICE_APPLY
    ICE_APPLIED 0
    mov rax, [r15]
    movss xmm1, dword ptr [rax+r14*4]
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_ICE_EXTRA
    call qword ptr [rax+0xc8]
    ICE_APPLIED 1
    REL_JMP32 CT_T0
CAVE_END

/* 856532, after the primary scene update. */
CAVE_BEGIN CAVE_ICE_VIEW
    mov rcx, rsi
    REL_ABS64_RAX CT_FN_ICE_VIEW
    call rax
    mov rcx, [r15+0x10]
    movss xmm0, dword ptr [rcx+8]
    REL_JMP32 CT_T0
CAVE_END

/* D517B6 precedes the slot reference veto. Preserve all live inputs. */
CAVE_BEGIN CAVE_ICE_BLOCK
    sub rsp, 0x50
    mov [rsp+0x20], r9
    mov [rsp+0x28], r10
    mov [rsp+0x30], rax
    mov [rsp+0x38], rdx
    mov rcx, rdi
    mov rdx, r13
    mov r8, r15
    mov r9, [rbp+0x70]
    REL_ABS64_RAX CT_FN_ICE_BLOCK
    call rax
    mov r9, [rsp+0x20]
    mov r10, [rsp+0x28]
    mov rax, [rsp+0x30]
    mov rdx, [rsp+0x38]
    mov rcx, rdi
    mov r8, r13
    add rsp, 0x50
    cmp dword ptr [r15+0x60], 0
    REL_JMP32 CT_T0
CAVE_END

/* D52FF5. Only the already allocated phantom path needs a sample.
 * R11B remains live across the displaced TEST until the idle check. */
CAVE_BEGIN CAVE_ICE_OCC
    cmp qword ptr [rax+0x78], 0
    je 1f
    cmp dword ptr [r13+0x50], 0x656349
    jne 1f
    sub rsp, 0x60
    mov [rsp+0x20], rax
    mov [rsp+0x28], r11
    mov [rsp+0x30], rdx
    mov [rsp+0x38], r8
    mov [rsp+0x40], r9
    mov [rsp+0x48], r10
    mov rcx, r13
    mov rdx, r12
    mov r8, rax
    mov r9, [rax+0x78]
    REL_ABS64_RAX CT_FN_ICE_OCC
    call rax
    mov rax, [rsp+0x20]
    mov r11, [rsp+0x28]
    mov rdx, [rsp+0x30]
    mov r8, [rsp+0x38]
    mov r9, [rsp+0x40]
    mov r10, [rsp+0x48]
    add rsp, 0x60
1:
    mov rcx, [rax+0x78]
    test rcx, rcx
    REL_JMP32 CT_T0
CAVE_END

/* Keep the native stack for args 5 and 6. No access to the retired slot. */
CAVE_BEGIN CAVE_ICE_REMOVED
    REL_CALL32 CT_T1
    sub rsp, 0x30
    mov [rsp+0x20], rax
    mov rcx, rbp
    mov rdx, r14
    mov r8, rdi
    movzx r9d, al
    REL_ABS64_RAX CT_FN_ICE_REMOVED
    call rax
    mov rax, [rsp+0x20]
    add rsp, 0x30
    REL_JMP32 CT_T0
CAVE_END

/* C133B9 precedes the native player skip. Submit the ice rectangle
 * through C13496 only when the matching player has nearby fragments. */
CAVE_BEGIN CAVE_ICE_NEAR
    /* Read the unexpanded vehicle box before native filtering. */
    mov rdx, rsi
    lea r8, [rsp+0x30]
    mov r9, rdi
    mov ecx, 1
    REL_ABS64_RAX CT_ICE50_SCENE
    call rax
    test dword ptr [rsi+0x768], 0x200
    jz 1f
    lea rcx, [rsp+0x70]
    mov rdx, rsi
    sub rsp, 0x20
    REL_ABS64_RAX CT_FN_ICE_NEAR
    call rax
    add rsp, 0x20
    test eax, eax
    jnz 2f
1:
    mov eax, [rsi+0x768]
    REL_JMP32 CT_T0
2:
    REL_JMP32 CT_T1
CAVE_END

/* D4FAA5. DCC550 receives the original recursive flag in r9b.
 * Resume before native edx=0x20000 and rcx=[rsi]. */
CAVE_BEGIN CAVE_ICE_IMPRINT
    movzx r8d, byte ptr [r15+0x19c]
    test r8d, r8d
    jz 1f
    cmp dword ptr [r13+0x50], 0x656349
    jne 1f
    mov rcx, r13
    mov rdx, r14
    sub rsp, 0x20
    REL_ABS64_RAX CT_FN_ICE_IMPRINT
    call rax
    add rsp, 0x20
    mov r8d, eax
    mov r9b, 1
1:
    REL_JMP32 CT_T0
CAVE_END

/* All mud entries are in aligned Win64 call frames. Reuse native home space.
 * Only R8 is already live at the terrain site's fifth-argument store. */
CAVE_BEGIN CAVE_MUD_SURFACE
    mov rcx, r13
    mov rdx, rbx
    xor r8d, r8d
    REL_ABS64_RAX CT_FN_MUD_DRAW
    call rax
    mov rbx, rax
    mov [rsp+0x20], r12
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_MUD_TERRAIN
    mov rcx, rdi
    mov rdx, r8
    movzx r8d, r15b
    add r8d, 1
    REL_ABS64_RAX CT_FN_MUD_DRAW
    call rax
    mov r8, rax
    mov [rsp+0x20], rsi
    REL_JMP32 CT_T0
CAVE_END

/* RAX points at the native callback object for the second BAE7F0. */
CAVE_BEGIN CAVE_MUD_QUEUE
    mov [rsp+0x20], rax
    mov rcx, rax
    xor edx, edx
    xor r8d, r8d
    xor r9d, r9d
    REL_ABS64_RAX CT_FN_MUD_TRANSFER
    call rax
    REL_JMP32 CT_T0
CAVE_END

CAVE_BEGIN CAVE_MUD_ALT
    mov [rsp+0x20], rax
    mov rcx, rax
    xor edx, edx
    xor r8d, r8d
    mov r9d, 1
    REL_ABS64_RAX CT_FN_MUD_TRANSFER
    call rax
    REL_JMP32 CT_T0
CAVE_END

/* Keep the actual byte count across the native memcpy. Its result is dead.
 * R15 is the destination, RBX the captured callback, pitch at old RSP+88. */
CAVE_BEGIN CAVE_MUD_COPY
    sub rsp, 0x30
    mov [rsp+0x20], r8
    REL_CALL32 CT_T1
    mov rcx, rbx
    mov rdx, r15
    mov r8, [rsp+0x20]
    mov r9d, [rsp+0xb8]
    REL_ABS64_RAX CT_FN_MUD_TRANSFER
    call rax
    add rsp, 0x30
    REL_JMP32 CT_T0
CAVE_END

/* C2E8C0, aligned native call frames. R15 is the block only at entry.
 * Recreate the exact comparisons after the observer, including flags. */
.macro MUD_STAGE_CALL phase
    mov rcx, rsi
    mov rdx, rdi
    mov r8d, \phase
    mov r9, r15
    REL_ABS64_RAX CT_FN_MUD_STAGE
    call rax
.endm
CAVE_BEGIN CAVE_MUD_START
    MUD_STAGE_CALL 0
    cmp byte ptr [rsi+0xdd], 0
    REL_JMP32 CT_T0
CAVE_END
CAVE_BEGIN CAVE_MUD_MODEL
    MUD_STAGE_CALL 1
    xor r9d, r9d
    mov r8d, [rsp+0x54]
    REL_JMP32 CT_T0
CAVE_END
CAVE_BEGIN CAVE_MUD_TREAD
    MUD_STAGE_CALL 2
    mov rax, [rsi+0x58]
    cmp [rsi+0x50], rax
    REL_JMP32 CT_T0
CAVE_END
CAVE_BEGIN CAVE_MUD_END
    MUD_STAGE_CALL 3
    cmp byte ptr [rbp+0x190], 0
    REL_JMP32 CT_T0
CAVE_END
CAVE_BEGIN CAVE_MUD_WHEEL
    mov rcx, rbx
    lea rdx, [rsp+0x70]
    lea r8, [rbp+0x5b0]
    REL_ABS64_RAX CT_FN_MUD_WHEEL
    call rax
    comiss xmm13, dword ptr [rbx+0x170]
    REL_JMP32 CT_T0
CAVE_END
/* Observe command list identity only after the original method returns. */
CAVE_BEGIN CAVE_MUD_FINISH
    call qword ptr [rax+0x390]
    mov edi, eax
    mov rcx, [rsi+0x2470]
    mov rdx, [rsi+0x4688]
    mov r8d, eax
    xor r9d, r9d
    REL_ABS64_RAX CT_FN_MUD_LIST
    call rax
    mov eax, edi
    REL_JMP32 CT_T0
CAVE_END
CAVE_BEGIN CAVE_MUD_EXEC
    sub rsp, 0x30
    mov [rsp+0x20], rdx
    call qword ptr [rax+0x1d0]
    mov rcx, [rbx+0x2470]
    lea rdx, [rsp+0x20]
    xor r8d, r8d
    mov r9d, 1
    REL_ABS64_RAX CT_FN_MUD_LIST
    call rax
    add rsp, 0x30
    REL_JMP32 CT_T0
CAVE_END

/* All sites are after calls or at verified dead volatile registers.
 * DC5FE0 saves list at +200, return at +1f8; C checks exact caller.
 * Replay the displaced, non-relative instructions byte for byte. */
CAVE_BEGIN CAVE_Z_TRUCK
    mov rcx, r15
    mov rdx, r13
    mov r8d, 0
    REL_ABS64_RAX CT_FN_MUD_Z
    call rax
    .byte 0x49,0x8b,0x8f,0xe8,0x01,0x00,0x00
    REL_JMP32 CT_T0
CAVE_END
CAVE_BEGIN CAVE_Z_AREA
    lea rcx, [rbp+0x2b0]
    mov rdx, rsi
    mov r9, [rbp+0x498]
    mov r8d, 1
    REL_ABS64_RAX CT_FN_MUD_Z
    call rax
    .byte 0x49,0x8b,0x4d,0x30,0x48,0x8b,0xb9,0xa8,0x00,0x00,0x00
    REL_JMP32 CT_T0
CAVE_END
CAVE_BEGIN CAVE_Z_MAIN
    lea rcx, [rbp+0x2b0]
    mov rdx, rbx
    mov r9, [rbp+0x498]
    mov r8d, 2
    REL_ABS64_RAX CT_FN_MUD_Z
    call rax
    .byte 0x0f,0x10,0x83,0xcc,0x00,0x00,0x00
    REL_JMP32 CT_T0
CAVE_END
CAVE_BEGIN CAVE_Z_BREAK
    lea rcx, [rbp+0x2b0]
    mov rdx, rdi
    mov r9, [rbp+0x498]
    mov r8d, 3
    REL_ABS64_RAX CT_FN_MUD_Z
    call rax
    .byte 0x0f,0x10,0x87,0xcc,0x00,0x00,0x00
    REL_JMP32 CT_T0
CAVE_END
CAVE_BEGIN CAVE_Z_ADDON
    lea rcx, [rbp+0x2b0]
    mov rdx, rdi
    mov r9, [rbp+0x498]
    mov r8d, 4
    REL_ABS64_RAX CT_FN_MUD_Z
    call rax
    .byte 0x0f,0x10,0x87,0xcc,0x00,0x00,0x00
    REL_JMP32 CT_T0
CAVE_END
CAVE_BEGIN CAVE_Z_BEGIN
    lea rcx, [rbp+0x2b0]
    mov rdx, r13
    mov r9, [rbp+0x498]
    mov r8d, 5
    REL_ABS64_RAX CT_FN_MUD_Z
    call rax
    .byte 0xba,0x01,0x00,0x00,0x00
    REL_JMP32 CT_T0
CAVE_END
/* Before 115EA20: preserve all four integer arguments. Restore RSP
 * before calling the native target so its three stack arguments stay put. */
.macro Z_BEFORE phase
    cmp byte ptr [rsp+0x220], 0x82
    jne 1f
    sub rsp, 0x40
    mov [rsp+0x20], rcx
    mov [rsp+0x28], rdx
    mov [rsp+0x30], r8
    mov [rsp+0x38], r9
    mov rcx, [rsp+0x240]
    mov rdx, r14
    mov r9, [rsp+0x238]
    mov r8d, \phase
    REL_ABS64_RAX CT_FN_MUD_Z
    call rax
    mov rcx, [rsp+0x20]
    mov rdx, [rsp+0x28]
    mov r8, [rsp+0x30]
    mov r9, [rsp+0x38]
    add rsp, 0x40
1:
    REL_CALL32 CT_T1
    REL_JMP32 CT_T0
.endm
CAVE_BEGIN CAVE_Z_INST
    Z_BEFORE 6
CAVE_END
CAVE_BEGIN CAVE_Z_DRAW
    Z_BEFORE 7
CAVE_END
CAVE_BEGIN CAVE_Z_DONE
    lea rcx, [rbp+0x2b0]
    mov rdx, r13
    mov r9, [rbp+0x498]
    mov r8d, 8
    REL_ABS64_RAX CT_FN_MUD_Z
    call rax
    .byte 0x48,0x8d,0x8d,0xb0,0x02,0x00,0x00
    REL_JMP32 CT_T0
CAVE_END

/* C32D80. The caller already has aligned call space. RCX is live at
 * entry only. R15 points to x0,x1,z0,z1. Only issue seam observations
 * where at least one neighbour draw is possible. */
.macro SEAM_CALL phase
    cmp edi, [r15]
    jne 1f
    cmp r14d, [r15+8]
    je 2f
1:
    mov r9d, r14d
    shl r9, 32
    mov eax, edi
    or r9, rax
    mov r8d, \phase
    mov rdx, rsi
    REL_ABS64_RAX CT_FN_MUD_STAGE
    call rax
2:
.endm
CAVE_BEGIN CAVE_SEAM_IN
    mov [rsp+0x78], rcx
    SEAM_CALL 4
    mov rcx, [rsp+0x78]
    mov qword ptr [rsp+0x78], 0
    REL_JMP32 CT_T0
CAVE_END
CAVE_BEGIN CAVE_SEAM_OUT
    xor ecx, ecx
    SEAM_CALL 5
    inc edi
    mov eax, [r15+4]
    REL_JMP32 CT_T0
CAVE_END

/* Isolated 120 Hz observer. No helper return value reaches postSolve. */
CAVE_BEGIN CAVE_ICE_OBSERVE
    mov r10, rsp
    and rsp, -16
    sub rsp, 0x50
    mov [rsp+0x20], r10
    mov [rsp+0x28], rdx
    movaps [rsp+0x30], xmm3
    movaps [rsp+0x40], xmm4
    mov rcx, rdi
    mov rdx, [rdx+0x70]
    mov r8, rbx
    REL_ABS64_RAX CT_FN_ICE_OBSERVE
    call rax
    movaps xmm3, [rsp+0x30]
    movaps xmm4, [rsp+0x40]
    mov rdx, [rsp+0x28]
    mov rsp, [rsp+0x20]
    movss xmm7, dword ptr [rdi+0x44]
    REL_JMP32 CT_T0
CAVE_END

#include "ice50_phys.inc"
#include "ice50_done.inc"
#include "ice50_scene.inc"
SR_CAVE_SECTION_END g_cave
