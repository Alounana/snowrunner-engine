#ifndef HZ240_LAYOUT_H
#define HZ240_LAYOUT_H

/* Archived experiments are writable only inside the offline harness. */
#ifdef SR_OFFLINE_EXPERIMENTS
static int g_trace_log, g_ice_diagnostic, g_ice_bearing, g_ice_drive_assist, g_ice_refreeze, g_ice_near_guard;
static int g_ice_no_imprint, g_ice_cancel_drag, g_ice_keep_horizontal, g_ice_vertical_rotation;
#else
enum {
    g_trace_log = 0,
    g_ice_diagnostic = 0,
    g_ice_bearing = 0,
    g_ice_drive_assist = 0,
    g_ice_refreeze = 0,
    g_ice_near_guard = 0,
    g_ice_no_imprint = 0,
    g_ice_cancel_drag = 0,
    g_ice_keep_horizontal = 0,
    g_ice_vertical_rotation = 0
};
#endif
enum { g_trace_interval = 250, g_trace_max = 2000 };
static const float g_ice_horizontal_half_life = 0.5f;

/* ------------------------------------------------------------------ */
/* 3-region W^X memory layout & struct offsets                         */
/* ------------------------------------------------------------------ */
#define HZ_MEM_CODE_SIZE 0x3000u  /* 12 KB: code caves (RW while emitting -> RX before patching) */
#define HZ_MEM_CONST_SIZE 0x1000u /* 4 KB: SharedConsts (RW, 16-byte aligned vectors) */
#define HZ_MEM_STATE_SIZE 0x1000u /* 4 KB: RuntimeState (RW, isolated from code & consts) */
#define HZ_MEM_TOTAL_SIZE (HZ_MEM_CODE_SIZE + HZ_MEM_CONST_SIZE + HZ_MEM_STATE_SIZE) /* 20 KB */

typedef struct {
    /* 16-byte aligned 4-lane vectors (used by movaps/mulps) */
    __attribute__((aligned(16))) float mud_vec[4];
    __attribute__((aligned(16))) float water_vec[4];
    __attribute__((aligned(16))) float cabin_dt_vec[4];
    __attribute__((aligned(16))) float wmud_ang[4];
    __attribute__((aligned(16))) float wwat_ang[4];
    __attribute__((aligned(16))) float wmud_lin[4];
    __attribute__((aligned(16))) float wwat_lin[4];
    __attribute__((aligned(16))) float wmud_thrust[4];
    __attribute__((aligned(16))) float wwat_thrust[4];
    __attribute__((aligned(16))) float client_pos_vec[4];

    /* Scalar constants */
    float susp_strength;
    float susp_damping;
    float inv_substeps;
    float fric_scale;
    float dt_step;

    float launch_min;
    float launch_inv_w;
    float launch_rng;
    float shift_kick;
    float brake_lock_v2;
    float drive_dt;
    float drive_react;
    float drive_overspeed;
    float hyd_scale;
    float winch_strength;
    float contact_bounce;
    float limit_bounce;
    float rhs_norm;
    float limit_ratio;
    float b2_cap;
    float soft_rhs_norm;
    float one;
    float thresh_999;
    float plant_dmg;

    float cam_ori_k;
    float cam_ori_smooth;
    float cam_ori_damp;
    float cam_ori_dead;
    float cam_posxz_smooth;
    float cam_posy_smooth;
    float cam_pos_damp;
    float cam_pos_dead;
    float cam_fp_lead;

    float wheel_imp_50;
    float wheel_imp_500;
    float addon_imp_420;

    float ema_load_keep;
    float ema_load_new;
    float ema_dw_new;
    float ema_dw_keep;
    float ema_tq_keep;
    float ema_tq_new;

    float frame_dt_cap;

    float wheel_vfwd_keep;
    float wheel_vfwd_new;
    float wheel_wet_dry;
    float wheel_mud_shed;
    float wheel_mud_gain;
    float wheel_mud_wash;

    float contact_pen_vel;
    float contact_pen_decay_soft;
    float contact_pen_decay_hard;
    uint32_t substep_n, water_active, mud_active;
    uint32_t wheel_water_active, wheel_mud_active;
} SharedConsts;

typedef struct {
    __attribute__((aligned(64))) volatile uint32_t phys_step;
    volatile uint32_t step_phase;
    volatile uintptr_t world_ptr;
} RuntimeState;

typedef struct {
    unsigned char *base;  /* VirtualAlloc base (20 KB contiguous) */
    unsigned char *code;  /* base + 0x0000 (12 KB, RX after protect) */
    SharedConsts *consts; /* base + 0x3000 (4 KB, RW) */
    RuntimeState *state;  /* base + 0x4000 (4 KB, RW) */
    SIZE_T total_size;
    SIZE_T code_cap;
} HzMem;

_Static_assert(sizeof(SharedConsts) <= HZ_MEM_CONST_SIZE, "SharedConsts exceeds 4KB const page");
_Static_assert(sizeof(RuntimeState) <= HZ_MEM_STATE_SIZE, "RuntimeState exceeds 4KB state page");
_Static_assert((offsetof(SharedConsts, mud_vec) & 15u) == 0u, "mud_vec must be 16B aligned");
_Static_assert((offsetof(SharedConsts, water_vec) & 15u) == 0u, "water_vec must be 16B aligned");
_Static_assert((offsetof(SharedConsts, cabin_dt_vec) & 15u) == 0u, "cabin_dt_vec must be 16B aligned");
_Static_assert((offsetof(SharedConsts, wmud_ang) & 15u) == 0u, "wmud_ang must be 16B aligned");
_Static_assert((offsetof(SharedConsts, wwat_ang) & 15u) == 0u, "wwat_ang must be 16B aligned");
_Static_assert((offsetof(SharedConsts, wmud_lin) & 15u) == 0u, "wmud_lin must be 16B aligned");
_Static_assert((offsetof(SharedConsts, wwat_lin) & 15u) == 0u, "wwat_lin must be 16B aligned");
_Static_assert((offsetof(SharedConsts, wmud_thrust) & 15u) == 0u, "wmud_thrust must be 16B aligned");
_Static_assert((offsetof(SharedConsts, wwat_thrust) & 15u) == 0u, "wwat_thrust must be 16B aligned");
_Static_assert((offsetof(SharedConsts, client_pos_vec) & 15u) == 0u, "client_pos_vec must be 16B aligned");
_Static_assert((offsetof(RuntimeState, phys_step) & 63u) == 0u, "phys_step must be 64B aligned");

#define OFF_STEPINFO_DT 0x08u
#define OFF_PULL_CUR_STRENGTH 0x74u
#define OFF_PULL_MAX_STRENGTH 0x80u
#define OFF_CAM_SP_POS 0x30u
#define OFF_CAM_SP_TGT 0x40u
#define OFF_CAM_SP_UP 0x50u
#define OFF_CAM_ST_POS 0x260u
#define OFF_CAM_ST_TGT 0x284u
#define OFF_CAM_ST_UP 0x2A8u
#define OFF_CONTEV_BODY0 0x08u
#define OFF_CONTEV_BODY1 0x10u
#define OFF_TERRAIN_BODY0 0x160u
#define OFF_TERRAIN_BODY1 0x168u

/* (feature groups G_* and g_group_ini moved to generated hz240_cfg_gen.h) */

/* ------------------------------------------------------------------ */
/* patterns                                                            */
/* ------------------------------------------------------------------ */
enum {
    S_P1,
    S_P4,
    S_B1,
    S_B2,
    S_ENG,
    S_WINCH,
    S_WINCH_REEL,
    S_HB,
    S_WATER,
    S_HYD,
    S_BRAKE,
    S_HB_BRAKE,
    S_BRAKE_LOCK,
    S_DRIVE_DT,
    S_DRIVE_REACTION,
    S_DRIVE_OVERSPEED,
    S_CONTACT_RHS,
    S_LIMIT_RHS,
    S_LIMIT_BOUNDS,
    S_ANG_LIMIT_RHS,
    S_ANG_FRIC_RHS,
    S_SOFT_EFF,
    S_SOFT_RHS,
    S_SUB_BODY_DT,
    S_SUB_OBJ_DT,
    S_WHEEL_SUB_ANG,
    S_WHEEL_SUB_LIN,
    S_ACTIVE_SUSP,
    S_ACTIVE_SUSP2,
    S_BREAKABLE,
    S_CAM_FP,
    S_CAM_ORI_K,
    S_CAM_ORI_SMOOTH,
    S_CAM_ORI_DAMP,
    S_CAM_ORI_DEAD,
    S_CAM_POSX_SMOOTH,
    S_CAM_POSY_SMOOTH,
    S_CAM_POSZ_SMOOTH,
    S_CAM_POS_K,
    S_CAM_POS_DAMP,
    S_CAM_POS_DEAD,
    S_WHEEL_IMP_50,
    S_WHEEL_IMP_500,
    S_PHYS_STEP_TICK,
    S_BODY_DIG,
    S_CABIN_DT,
    S_CLIENT_MOVE_DT,
    S_ADDON_IMP,
    S_SUB_BODY_ANG,
    S_WHEEL_SUB_THRUST,
    S_EMA_LOAD_KEEP,
    S_EMA_LOAD_NEW,
    S_EMA_DW_NEW,
    S_EMA_DW_KEEP,
    S_EMA_TQ_KEEP,
    S_EMA_TQ_NEW,
    S_DEACT_MT,
    S_DEACT_ST,
    S_CAM_FP_LEAD,
    S_FRAME_DT_CAP,
    S_WHEEL_VFWD,
    S_WHEEL_WET_DRY,
    S_WHEEL_MUD_SHED,
    S_WHEEL_MUD_GAIN,
    S_WHEEL_MUD_WASH,
    S_PLANT_DMG,
    S_PLANT_CHECK,
    S_CLIENT_MOVE_POS,
    S_MALLEABLE_COOP_WINCH,
    S_MALLEABLE_CARGO_BALL,
    S_MALLEABLE_TRAILER_FOOT,
    S_MALLEABLE_MODEL_XML,
    S_CONTACT_PEN_VEL,
    S_CONTACT_PEN_VEL2,
    S_LAUNCH_RAMP,
    S_SHIFT_KICK,
    S_FRIC_BUILD_ROLL,
    S_FRIC_BUILD_2D3D,
    S_FRIC_2D_S1,
    S_FRIC_3D_S1,
    S_FRIC_2D_S2,
    S_FRIC_3D_S2,
    S_FRIC_2D_S3,
    S_FRIC_3D_S3,
    S_FRIC_ROLL,
    S_DEACT_INTEG_S,
    S_DEACT_INTEG_M,
    S_BODY_SUPPORT,
    S_WHEEL_SUPPORT,
    S_ICE_ENTER,
    S_ICE_SAMPLE,
    S_ICE_LINEAR,
    S_ICE_ANGULAR,
    S_ICE_EXIT,
    S_ICE_BREAK,
    S_ICE_IDLE,
    S_ICE_POSE,
    S_ICE_LIST,
    S_ICE_UNLOAD,
    S_ICE_MOTION,
    S_ICE_REPLAY,
    S_ICE_RETIRED,
    S_ICE_CREATED,
    S_ICE_REPLAYED,
    S_ICE_SHOW,
    S_ICE_HIDE,
    S_ICE_APPLY,
    S_ICE_EXTRA,
    S_ICE_VIEW,
    S_ICE_BLOCK,
    S_ICE_OCC,
    S_ICE_REMOVED,
    S_ICE_NEAR,
    S_ICE_IMPRINT,
    S_MUD_SURFACE,
    S_MUD_TERRAIN,
    S_ICE50_PHYS,
    S_ICE50_PRE,
    S_ICE50_DONE,
    S_ICE50_SAVE_IN,
    S_ICE50_READ_IN,
    S_ICE50_SAVE_OUT,
    S_ICE50_READ_OUT,
    S_ICE50_REPLAY,
    S_ICE50_LIST,
    S_ICE50_TICK,
    S_ICE50_RAW,
    S_ICE50_PARSE,
    S_ICE50_LOAD,
    S_ICE50_OPEN,
    S_ICE50_CLOSE,
    S_ICE50_REFRESH,
    S_ICE50_SKIPPED,
    S_MUD_QUEUE,
    S_MUD_ALT,
    S_MUD_COPY,
    S_MUD_START,
    S_MUD_MODEL,
    S_MUD_TREAD,
    S_MUD_END,
    S_MUD_WHEEL,
    S_MUD_FINISH,
    S_MUD_EXEC,
    S_Z_TRUCK,
    S_Z_AREA,
    S_Z_MAIN,
    S_Z_BREAK,
    S_Z_ADDON,
    S_Z_BEGIN,
    S_Z_INST,
    S_Z_DRAW,
    S_Z_DONE,
    S_SEAM_IN,
    S_SEAM_OUT,
    S_COUNT
};

typedef struct {
    Found s[S_COUNT];
    unsigned char *ice_set_broken;
} Locate;

typedef struct {
    unsigned char *B1, *B2, *ENG, *WINCH, *WINCH_REEL, *HB, *WATER, *HYD;
    unsigned char *FRIC_BUILD_ROLL, *FRIC_BUILD_2D3D;
    unsigned char *FRIC_2D_S1, *FRIC_3D_S1, *FRIC_2D_S2, *FRIC_3D_S2;
    unsigned char *FRIC_2D_S3, *FRIC_3D_S3, *FRIC_ROLL;
    unsigned char *BRAKE, *HB_BRAKE, *BRAKE_LOCK;
    unsigned char *DRIVE_DT, *DRIVE_REACTION, *DRIVE_OVERSPEED;
    unsigned char *CONTACT_RHS, *LIMIT_RHS, *LIMIT_BOUNDS, *ANG_LIMIT_RHS, *ANG_FRIC_RHS, *SOFT_EFF, *SOFT_RHS;
    unsigned char *WHEEL_SUB_ANG, *WHEEL_SUB_LIN, *WHEEL_SUB_THRUST, *BODY_SUPPORT, *WHEEL_SUPPORT;
    unsigned char *ACTIVE_SUSP, *ACTIVE_SUSP2, *BREAKABLE, *CAM_FP;
    unsigned char *PHYS_STEP_TICK, *BODY_DIG, *SUB_BODY_ANG, *DEACT_MT, *DEACT_ST, *DEACT_INTEG_S, *DEACT_INTEG_M;
    unsigned char *FRAME_DT_CAP, *WHEEL_VFWD, *PLANT_DMG, *PLANT_CHECK, *CLIENT_MOVE_POS, *MALLEABLE_SCALE;
    unsigned char *LAUNCH, *SHIFT_KICK, *CONTACT_PEN_VEL;
    unsigned char *ICE_ENTER;
    unsigned char *ICE_SAMPLE;
    unsigned char *ICE_LINEAR;
    unsigned char *ICE_ANGULAR;
    unsigned char *ICE_EXIT;
    unsigned char *ICE_BREAK, *ICE_IDLE;
    unsigned char *ICE_POSE;
    unsigned char *ICE_LIST;
    unsigned char *ICE_UNLOAD;
    unsigned char *ICE50_PHYS, *ICE50_PRE, *ICE50_DONE;
    unsigned char *ICE50_SAVE_IN, *ICE50_READ_IN, *ICE50_SAVE_OUT, *ICE50_READ_OUT;
    unsigned char *ICE50_REPLAY, *ICE50_REFRESH, *ICE50_SKIPPED;
    unsigned char *ICE50_LIST, *ICE50_TICK, *ICE50_RAW, *ICE50_PARSE, *ICE50_LOAD, *ICE50_OPEN, *ICE50_CLOSE;
    unsigned char *MUD_SURFACE, *MUD_TERRAIN, *MUD_QUEUE, *MUD_ALT, *MUD_COPY;
    unsigned char *MUD_START, *MUD_MODEL, *MUD_TREAD, *MUD_END, *MUD_WHEEL, *MUD_FINISH, *MUD_EXEC;
    unsigned char *SEAM_IN, *SEAM_OUT;
    unsigned char *Z_TRUCK, *Z_AREA, *Z_MAIN, *Z_BREAK, *Z_ADDON, *Z_BEGIN, *Z_INST, *Z_DRAW, *Z_DONE;
    unsigned char *ICE_OCC, *ICE_REMOVED, *ICE_NEAR, *ICE_IMPRINT;
    unsigned char *ICE_SHOW, *ICE_HIDE, *ICE_APPLY, *ICE_EXTRA, *ICE_VIEW, *ICE_BLOCK;
    unsigned char *ICE_RETIRED, *ICE_CREATED, *ICE_REPLAYED;
    unsigned char *ICE_MOTION, *ICE_REPLAY;
} CaveSet;

/* float bit patterns (all little-endian dwords) */
#define FB_1_60 0x3C888889u
#define FB_1_240 0x3B888889u
#define FB_025 0x3E800000u
#define FB_050 0x3F000000u

typedef enum {
    PK_DISP32 = 0, /* 4-byte RIP-relative disp32 -> SharedConsts at target_off */
    PK_IMM4,       /* 4-byte little-endian immediate value = (uint32_t)target_off */
    PK_REL32_JMP,  /* 0xE9 rel32 + 0x90 pad (patch_len bytes) -> CaveSet ptr at target_off */
    PK_REL32_CALL  /* 0xE8 rel32 + 0x90 pad (patch_len bytes) -> CaveSet ptr at target_off */
} PatchKind;

enum {
    SFLAG_NONE = 0u,
    SFLAG_P4_ONLY = 1u << 0,      /* located by find_p4(), skipped in find_core() */
    SFLAG_DATA_PASS = 1u << 1,    /* applied in Pass 0 (data/disp32/imm4) before Pass 1 (jmp/call) */
    SFLAG_WATER_OR_MUD = 1u << 2, /* g_on[G_CORE] && (g_on[G_WATER] || g_mud_on) */
    SFLAG_SUSP_ACTIVE = 1u << 3,  /* g_on[G_SUSP] && (g_on[G_CORE] || susp_strength!=1 || susp_damping!=1) */
    SFLAG_WINCH_STR = 1u << 4,    /* WinchStrengthFix, including custom strength without Core */
    SFLAG_SUBSTEP_CAP = 1u << 5,  /* g_on[G_CORE] && g_max_substeps > 0 && g_max_substeps < 12 */
    SFLAG_ICE50 = 1u << 8,
    SFLAG_ICE_SOLO = 1u << 7,
    SFLAG_NO_CORE_REQ = 1u << 6 /* active whenever g_on[group] is set, even if Core=0 (Launch) */
};

typedef struct {
    const char *name;
    int group;
    const char *pattern;
    int pat_off;
    PatchKind kind;
    unsigned int patch_len;
    size_t target_off;
    unsigned int flags;
} SiteDesc;

static const SiteDesc g_sites[S_COUNT] = {
    [S_P1] = { "P1_step", G_CORE, "84 C0 75 49 F3 0F 10 35 ?? ?? ?? ?? 66 66 0F 1F 84 00 00 00 00 00 49 8B 4F 20 80 3D",
               8, PK_DISP32, 4u, offsetof(SharedConsts, dt_step), SFLAG_DATA_PASS },
    [S_P4] = { "P4_microsteps", G_CORE,
               "C7 81 88 00 00 00 9A 99 19 3F C7 81 8C 00 00 00 00 00 80 3F C7 81 90 00 00 00 04 00 00 00", 26, PK_IMM4,
               4u, 2u, SFLAG_P4_ONLY | SFLAG_DATA_PASS },
    [S_B1] = { "B1_strength", G_SUSP,
               "49 8B CF E8 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 48 8B 43 28 F3 0F 11 80 C4 00 00 00", 8, PK_REL32_JMP,
               8u, offsetof(CaveSet, B1), SFLAG_SUSP_ACTIVE },
    [S_B2] = { "B2_damping", G_SUSP,
               "49 8B CF E8 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 48 8B 43 28 F3 0F 11 80 C8 00 00 00", 8, PK_REL32_JMP,
               8u, offsetof(CaveSet, B2), SFLAG_SUSP_ACTIVE },
    [S_ENG] = { "ENG_response", G_ENGINE, "48 8D 8D 28 22 00 00 E8 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 4C 8D 44 24 40",
                12, PK_REL32_JMP, 8u, offsetof(CaveSet, ENG), SFLAG_NONE },
    [S_WINCH] = { "WINCH", G_WINCH, "F3 0F 11 44 24 20 E8 ?? ?? ?? ?? 41 B1 01 ?? ?? ?? ?? ?? 45 0F B6 C1 48 8D 15", 14,
                  PK_REL32_CALL, 5u, offsetof(CaveSet, WINCH), SFLAG_WINCH_STR },
    [S_WINCH_REEL] = { "WINCH_reel", G_WINCH,
                       "F3 0F 5C D3 F3 0F 11 9F 84 00 00 00 ?? ?? ?? ?? ?? ?? ?? ?? 0F 2F D1 76 05 0F 57 C9 EB 4F F3 "
                       "0F 5C 0D ?? ?? ?? ?? F3 0F 5C 15",
                       12, PK_REL32_JMP, 8u, offsetof(CaveSet, WINCH_REEL), SFLAG_NONE },
    [S_HB] = { "HANDBRAKE", G_HANDBRAKE, "0F 28 C8 49 8B CC E8 ?? ?? ?? ?? 8B 0D ?? ?? ?? ?? FF 15", 6, PK_REL32_CALL,
               5u, offsetof(CaveSet, HB), SFLAG_NONE },
    [S_WATER] = { "WATER", G_WATER, "F3 41 0F 5F C9 ?? ?? ?? ?? ?? ?? ?? ?? 0F 28 45 40", 5, PK_REL32_CALL, 8u,
                  offsetof(CaveSet, WATER), SFLAG_WATER_OR_MUD },
    [S_HYD] = { "HYD_position", G_HYD, "41 0F 2F F1 76 04 41 0F 28 F1 ?? ?? ?? ?? ?? ?? 45 33 C9 41 0F 28 D0", 10,
                PK_REL32_JMP, 6u, offsetof(CaveSet, HYD), SFLAG_NONE },
    [S_BRAKE] = { "BRAKE_foot", G_BRAKE,
                  "41 0F 2F F1 76 52 48 8B 5F 18 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 0F C6 C9 00 0F 59 8B 40 02 00 00", 10,
                  PK_REL32_JMP, 10u, offsetof(CaveSet, BRAKE), SFLAG_NONE },
    [S_HB_BRAKE] = { "BRAKE_hb_move", G_BRAKE,
                     "48 8D 8B 50 01 00 00 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 44 0F 2F C7 40 0F 92 C5 EB "
                     "58",
                     7, PK_REL32_JMP, 16u, offsetof(CaveSet, HB_BRAKE), SFLAG_NONE },
    [S_BRAKE_LOCK] = { "BRAKE_lock_guard", G_BRAKE,
                       "41 0F 2F C0 40 0F 97 C5 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 74 57 40 84 ED 74 34", 8, PK_REL32_JMP,
                       10u, offsetof(CaveSet, BRAKE_LOCK), SFLAG_NONE },
    [S_DRIVE_DT] = { "DRIVE_dt", G_DRIVE, "0F 59 E8 ?? ?? ?? ?? ?? ?? ?? ?? ?? 41 0F 28 DA 0F C6 DB 00 41 0F 28 CB", 3,
                     PK_REL32_JMP, 9u, offsetof(CaveSet, DRIVE_DT), SFLAG_NONE },
    [S_DRIVE_REACTION] = { "DRIVE_reaction", G_DRIVE,
                           "41 0F 28 DA F3 0F 59 9F 28 01 00 00 ?? ?? ?? ?? ?? ?? ?? ?? 0F C6 DB 00 F3 0F 10 45 D0", 12,
                           PK_REL32_JMP, 8u, offsetof(CaveSet, DRIVE_REACTION), SFLAG_NONE },
    [S_DRIVE_OVERSPEED] = { "DRIVE_overspeed", G_DRIVE,
                            "0F 57 05 ?? ?? ?? ?? F3 0F 59 05 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 0F 28 E0 0F C6 E4 00",
                            15, PK_REL32_JMP, 8u, offsetof(CaveSet, DRIVE_OVERSPEED), SFLAG_NONE },
    [S_CONTACT_RHS] = { "CONTACT_rhs", G_CONTACT_REC,
                        "0F 29 7C 24 60 0F 29 74 24 40 F3 0F 11 47 05 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 75 78 F3 0F 10 "
                        "03 0F B6 4F FF",
                        15, PK_REL32_JMP, 11u, offsetof(CaveSet, CONTACT_RHS), SFLAG_NONE },
    [S_LIMIT_RHS] = { "LIMIT_rhs", G_CONTACT_REC,
                      "49 8D 42 40 0F 15 C3 ?? ?? ?? ?? ?? ?? ?? ?? ?? 0F 28 7C 24 10 41 0F 28 C8", 7, PK_REL32_JMP, 9u,
                      offsetof(CaveSet, LIMIT_RHS), SFLAG_NONE },
    [S_LIMIT_BOUNDS] = { "LIMIT_bounds", G_CONTACT_REC,
                         "F3 0F 10 52 20 49 89 00 0F 57 15 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? F3 41 0F 11 42 30 F3 41 "
                         "0F 10 02 F3 41 0F 11 4A 34",
                         15, PK_REL32_JMP, 8u, offsetof(CaveSet, LIMIT_BOUNDS), SFLAG_NONE },
    [S_ANG_LIMIT_RHS] = { "ANG_LIMIT_rhs", G_CONTACT_REC,
                          "0F 29 0B F3 0F 10 45 58 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 49 89 00 0F 57 1D ?? "
                          "?? ?? ?? F3 0F 59 C3 F3 0F 59 CB F3 0F 59 D3",
                          8, PK_REL32_JMP, 15u, offsetof(CaveSet, ANG_LIMIT_RHS), SFLAG_NONE },
    [S_ANG_FRIC_RHS] = { "ANG_FRIC_rhs", G_CONTACT_REC,
                         "0F C6 C8 C4 0F 29 4A D0 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? F3 0F 11 85 68 13 00 "
                         "00 F3 0F 10 8D 68 13 00 00 0F 28 C2 0F C6 C9 00",
                         8, PK_REL32_JMP, 16u, offsetof(CaveSet, ANG_FRIC_RHS), SFLAG_NONE },
    [S_SOFT_EFF] = { "SOFT_eff", G_CONTACT_REC,
                     "48 8B 42 30 4C 8B 4A 38 ?? ?? ?? ?? ?? ?? ?? ?? 0F 28 09 4D 8B 10 F3 0F 11 44 24 40", 8,
                     PK_REL32_JMP, 8u, offsetof(CaveSet, SOFT_EFF), SFLAG_NONE },
    [S_SOFT_RHS] = { "SOFT_rhs", G_CONTACT_REC,
                     "44 0F 5C 01 8B 41 30 0F 28 74 24 20 0F 59 D9 0F 28 C5 0F 15 C3 ?? ?? ?? ?? ?? ?? ?? ?? ?? 0F 28 "
                     "7C 24 10 41 0F 28 C8",
                     21, PK_REL32_JMP, 9u, offsetof(CaveSet, SOFT_RHS), SFLAG_NONE },
    [S_SUB_BODY_DT] = { "SUB_BODY_dt", G_CORE,
                        "48 8B CB E8 ?? ?? ?? ?? 48 8B 06 4C 8D 44 24 40 F3 0F 10 0D ?? ?? ?? ?? 48 8B CE FF 90 D8 00 "
                        "00 00 90 48 8B CF",
                        20, PK_DISP32, 4u, offsetof(SharedConsts, dt_step), SFLAG_DATA_PASS },
    [S_SUB_OBJ_DT] = { "SUB_OBJ_dt", G_CORE,
                       "48 8B CE E8 ?? ?? ?? ?? 48 8B 07 4C 8D 44 24 40 F3 0F 10 0D ?? ?? ?? ?? 48 8B CF FF 90 D8 00 "
                       "00 00 90 48 8B CB",
                       20, PK_DISP32, 4u, offsetof(SharedConsts, dt_step), SFLAG_DATA_PASS },
    [S_WHEEL_SUB_ANG] = { "WHEEL_SUB_ang", G_WHEEL_SUB,
                          "44 0F 28 5C 24 40 ?? ?? ?? ?? ?? ?? ?? ?? 44 0F 29 5C 24 40 48 8B 5F 18 48 8B CB E8 ?? ?? "
                          "?? ?? 48 8D 8B 50 01 00 00",
                          6, PK_REL32_CALL, 8u, offsetof(CaveSet, WHEEL_SUB_ANG), SFLAG_NONE },
    [S_BODY_SUPPORT] = { "BODY_support", G_WATER,
                         "F3 0F 5C C8 F3 41 0F 5F C9 ?? ?? ?? ?? ?? F3 41 0F 5F C9 ?? ?? ?? ?? ?? ?? ?? ?? 0F 28 45 40",
                         9, PK_REL32_CALL, 5u, offsetof(CaveSet, BODY_SUPPORT), SFLAG_WATER_OR_MUD },
    [S_WHEEL_SUPPORT] = { "WHEEL_support", G_WHEEL_SUB,
                          "F3 0F 5C C8 F3 41 0F 5F C9 ?? ?? ?? ?? ?? ?? F3 41 0F 5F C9 F3 0F 11 4C 24 34 F3 0F 10 46",
                          9, PK_REL32_CALL, 6u, offsetof(CaveSet, WHEEL_SUPPORT), SFLAG_NONE },
    [S_WHEEL_SUB_LIN] = { "WHEEL_SUB_lin", G_WHEEL_SUB,
                          "FF 90 C8 00 00 00 0F 28 44 24 30 ?? ?? ?? ?? ?? ?? ?? 0F 29 44 24 30 48 8B 5F 18 48 8B CB "
                          "E8 ?? ?? ?? ?? 48 8D 8B 50 01 00 00",
                          11, PK_REL32_CALL, 7u, offsetof(CaveSet, WHEEL_SUB_LIN), SFLAG_NONE },
    [S_ACTIVE_SUSP] = { "ACTIVE_SUSP", G_CORE,
                        "8B 91 A0 0F 00 00 3B 91 9C 0F 00 00 0F 84 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 41 0F 2F C5 0F "
                        "86",
                        18, PK_REL32_JMP, 8u, offsetof(CaveSet, ACTIVE_SUSP), SFLAG_NONE },
    [S_ACTIVE_SUSP2] = { "ACTIVE_SUSP2", G_CORE,
                         "8B 91 A0 0F 00 00 3B 91 9C 0F 00 00 0F 84 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 0F 2F 05 ?? ?? "
                         "?? ?? 0F 86 ?? ?? ?? ?? 48 89 5C 24 50",
                         18, PK_REL32_JMP, 8u, offsetof(CaveSet, ACTIVE_SUSP2), SFLAG_NONE },
    [S_BREAKABLE] = { "BREAKABLE_thresh", G_BREAKABLE,
                      "48 83 E9 01 75 E8 ?? ?? ?? ?? ?? 0F C6 FF 00 0F 28 C7 0F 59 C7 0F 2E D8 0F 86", 6, PK_REL32_JMP,
                      5u, offsetof(CaveSet, BREAKABLE), SFLAG_NONE },
    [S_CAM_FP] = { "CAM_fp_lowpass", G_CAMERA,
                   "24 40 0F 84 E6 00 00 00 ?? ?? ?? ?? ?? ?? ?? ?? ?? F3 44 0F 58 AB 64 02 00 00", 8, PK_REL32_JMP, 9u,
                   offsetof(CaveSet, CAM_FP), SFLAG_NONE },
    [S_CAM_ORI_K] = { "CAM_ori_k", G_CAMERA,
                      "F3 0F 5D 05 ?? ?? ?? ?? F3 44 0F 10 3D ?? ?? ?? ?? 0F 28 D0 F3 0F 59 D0 0F 28 CF F3 0F 59 15",
                      13, PK_DISP32, 4u, offsetof(SharedConsts, cam_ori_k), SFLAG_DATA_PASS },
    [S_CAM_ORI_SMOOTH] = { "CAM_ori_smooth", G_CAMERA,
                           "0F 28 D0 F3 0F 59 D0 0F 28 CF F3 0F 59 15 ?? ?? ?? ?? F3 0F 59 C2 F3 0F 59 15 ?? ?? ?? ?? "
                           "F3 0F 58 C0",
                           14, PK_DISP32, 4u, offsetof(SharedConsts, cam_ori_smooth), SFLAG_DATA_PASS },
    [S_CAM_ORI_DAMP] = { "CAM_ori_damp", G_CAMERA,
                         "0F 86 88 00 00 00 F3 0F 10 0D ?? ?? ?? ?? 0F 28 D8 F3 0F 5D 1D ?? ?? ?? ?? 0F 28 EF F3 0F 5E "
                         "E8",
                         10, PK_DISP32, 4u, offsetof(SharedConsts, cam_ori_damp), SFLAG_DATA_PASS },
    [S_CAM_ORI_DEAD] = { "CAM_ori_dead", G_CAMERA,
                         "F3 0F 11 6C 24 38 EB 68 F3 0F 10 15 ?? ?? ?? ?? F3 0F 10 25 ?? ?? ?? ?? F3 0F 10 83 48 02 00 "
                         "00",
                         12, PK_DISP32, 4u, offsetof(SharedConsts, cam_ori_dead), SFLAG_DATA_PASS },
    [S_CAM_POSX_SMOOTH] = { "CAM_posX_smooth", G_CAMERA,
                            "44 0F 28 D7 F3 0F 59 C1 F3 0F 59 05 ?? ?? ?? ?? F3 0F 59 C8 F3 0F 59 05 ?? ?? ?? ?? F3 0F "
                            "58 C9 F3 0F 5C C1 0F 28 CB",
                            12, PK_DISP32, 4u, offsetof(SharedConsts, cam_posxz_smooth), SFLAG_DATA_PASS },
    [S_CAM_POSY_SMOOTH] = { "CAM_posY_smooth", G_CAMERA,
                            "44 0F 28 CF F3 0F 59 C1 F3 0F 59 05 ?? ?? ?? ?? F3 0F 59 C8 F3 0F 59 05 ?? ?? ?? ?? F3 0F "
                            "58 C9 F3 0F 5C C1 0F 28 CC",
                            12, PK_DISP32, 4u, offsetof(SharedConsts, cam_posy_smooth), SFLAG_DATA_PASS },
    [S_CAM_POSZ_SMOOTH] = { "CAM_posZ_smooth", G_CAMERA,
                            "0F 28 D3 F3 0F 59 D3 F3 0F 59 0D ?? ?? ?? ?? 0F 28 C1 F3 0F 59 0D ?? ?? ?? ?? F3 41 0F 59 "
                            "C0",
                            11, PK_DISP32, 4u, offsetof(SharedConsts, cam_posxz_smooth), SFLAG_DATA_PASS },
    [S_CAM_POS_K] = { "CAM_pos_k", G_CAMERA,
                      "0F 86 94 00 00 00 F3 44 0F 10 05 ?? ?? ?? ?? 0F 28 D8 F3 0F 5D 1D ?? ?? ?? ?? F3 0F 10 0D", 11,
                      PK_DISP32, 4u, offsetof(SharedConsts, cam_ori_k), SFLAG_DATA_PASS },
    [S_CAM_POS_DAMP] = { "CAM_pos_damp", G_CAMERA,
                         "F3 0F 5D 1D ?? ?? ?? ?? F3 0F 10 0D ?? ?? ?? ?? F3 0F 5E F8 F3 0F 10 83 3C 02 00 00", 12,
                         PK_DISP32, 4u, offsetof(SharedConsts, cam_pos_damp), SFLAG_DATA_PASS },
    [S_CAM_POS_DEAD] = { "CAM_pos_dead", G_CAMERA,
                         "F3 0F 10 3D ?? ?? ?? ?? F3 0F 10 15 ?? ?? ?? ?? F3 0F 10 25 ?? ?? ?? ?? F3 0F 10 83 3C 02 00 "
                         "00",
                         12, PK_DISP32, 4u, offsetof(SharedConsts, cam_pos_dead), SFLAG_DATA_PASS },
    [S_WHEEL_IMP_50] = { "WHEEL_imp_50", G_WHEEL_IMP,
                         "0F 28 C8 F3 0F 59 CF F3 0F 58 CF F3 0F 59 0D ?? ?? ?? ?? F3 41 0F 58 C2 F3 0F 59 C6 F3 0F 59 "
                         "05 ?? ?? ?? ?? F3 0F 58 C8 41 83 FE 01",
                         15, PK_DISP32, 4u, offsetof(SharedConsts, wheel_imp_50), SFLAG_DATA_PASS },
    [S_WHEEL_IMP_500] = { "WHEEL_imp_500", G_WHEEL_IMP,
                          "0F 28 C8 F3 0F 59 CF F3 0F 58 CF F3 0F 59 0D ?? ?? ?? ?? F3 41 0F 58 C2 F3 0F 59 C6 F3 0F "
                          "59 05 ?? ?? ?? ?? F3 0F 58 C8 41 83 FE 01",
                          32, PK_DISP32, 4u, offsetof(SharedConsts, wheel_imp_500), SFLAG_DATA_PASS },
    [S_PHYS_STEP_TICK] = { "PHYS_step_tick", G_CORE,
                           "E8 ?? ?? ?? ?? EB 08 0F 28 CE E8 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? E8 ?? ?? ?? ?? 84 C0 74 "
                           "C9 41 8B C6",
                           15, PK_REL32_JMP, 7u, offsetof(CaveSet, PHYS_STEP_TICK), SFLAG_NONE },
    [S_BODY_DIG] = { "BODY_dig", G_BODY_DIG,
                     "0F 54 15 ?? ?? ?? ?? F3 0F 59 D6 0F 28 74 24 50 0F 2F 15 ?? ?? ?? ?? 76 0E ?? ?? ?? ?? ?? ?? ?? "
                     "?? ?? E8 ?? ?? ?? ?? 48 8B 7C 24 70 48 8B 5C 24 78",
                     25, PK_REL32_JMP, 9u, offsetof(CaveSet, BODY_DIG), SFLAG_NONE },
    [S_CABIN_DT] = { "CABIN_dt", G_CORE,
                     "48 8B 43 30 0F 28 0D ?? ?? ?? ?? F3 0F 10 77 08 0F 29 44 24 20 48 8B 48 18 0F 59 89 30 02 00 00",
                     7, PK_DISP32, 4u, offsetof(SharedConsts, cabin_dt_vec), SFLAG_DATA_PASS },
    [S_CLIENT_MOVE_DT] = { "CLIENT_move_dt", G_CORE,
                           "0F 28 E6 0F 28 DF 0F 14 E6 0F 14 E2 F3 0F 10 15 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? "
                           "?? ?? ?? 0F 29 A4 24 90 00 00 00 0F 29 A4 24 A0 00 00 00",
                           16, PK_DISP32, 4u, offsetof(SharedConsts, dt_step), SFLAG_DATA_PASS },
    [S_ADDON_IMP] = { "ADDON_imp_420", G_CORE,
                      "83 38 67 74 10 FF C1 48 83 C0 10 3B 8B C0 00 00 00 7C ED EB 39 F3 0F 10 05 ?? ?? ?? ?? F3 0F 11 "
                      "84 24 B8 00 00 00",
                      25, PK_DISP32, 4u, offsetof(SharedConsts, addon_imp_420), SFLAG_DATA_PASS },
    [S_SUB_BODY_ANG] = { "SUB_BODY_ang", G_CORE,
                         "83 7D 88 01 75 51 F3 0F 10 85 C8 04 00 00 41 0F 2F C5 76 43 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? "
                         "?? ?? ?? 41 0F 28 CA",
                         20, PK_REL32_JMP, 14u, offsetof(CaveSet, SUB_BODY_ANG), SFLAG_NONE },
    [S_WHEEL_SUB_THRUST] = { "WHEEL_SUB_thrust", G_WHEEL_SUB,
                             "F3 0F 10 9F 48 01 00 00 0F 14 D8 0F 14 D1 0F 14 DA ?? ?? ?? ?? ?? ?? ?? ?? 0F 58 C3 0F "
                             "29 44 24 30 E9 ?? ?? ?? ??",
                             17, PK_REL32_JMP, 8u, offsetof(CaveSet, WHEEL_SUB_THRUST), SFLAG_NONE },
    [S_EMA_LOAD_KEEP] = { "EMA_load_keep", G_CORE,
                          "44 0F 29 7C 24 60 F3 44 0F 10 3D ?? ?? ?? ?? C7 44 24 38 FF FF 7F 7F 44 8B 74 24 38", 11,
                          PK_DISP32, 4u, offsetof(SharedConsts, ema_load_keep), SFLAG_DATA_PASS },
    [S_EMA_LOAD_NEW] = { "EMA_load_new", G_CORE,
                         "F3 0F 5F D9 F3 41 0F 5D D9 F3 0F 10 87 28 01 00 00 F3 0F 59 1D ?? ?? ?? ?? 48 8B 8F 20 01 00 "
                         "00 F3 41 0F 59 C7",
                         21, PK_DISP32, 4u, offsetof(SharedConsts, ema_load_new), SFLAG_DATA_PASS },
    [S_EMA_DW_NEW] = { "EMA_dw_new", G_CORE,
                       "F3 0F 5C 88 14 01 00 00 F3 0F 11 80 14 01 00 00 F3 0F 59 0D ?? ?? ?? ?? F3 0F 10 80 18 01 00 "
                       "00",
                       20, PK_DISP32, 4u, offsetof(SharedConsts, ema_dw_new), SFLAG_DATA_PASS },
    [S_EMA_DW_KEEP] = { "EMA_dw_keep", G_CORE,
                        "F3 0F 10 80 18 01 00 00 F3 0F 59 05 ?? ?? ?? ?? F3 0F 58 C8 F3 0F 11 88 18 01 00 00 44 8B 80 "
                        "E8 00 00 00",
                        12, PK_DISP32, 4u, offsetof(SharedConsts, ema_dw_keep), SFLAG_DATA_PASS },
    [S_EMA_TQ_KEEP] = { "EMA_tq_keep", G_CORE,
                        "F3 0F 5C C1 F3 0F 59 C3 F3 0F 10 8A 10 01 00 00 F3 0F 59 0D ?? ?? ?? ?? F3 0F 59 05 ?? ?? ?? "
                        "?? F3 0F 58 C8",
                        20, PK_DISP32, 4u, offsetof(SharedConsts, ema_tq_keep), SFLAG_DATA_PASS },
    [S_EMA_TQ_NEW] = { "EMA_tq_new", G_CORE,
                       "F3 0F 10 8A 10 01 00 00 F3 0F 59 0D ?? ?? ?? ?? F3 0F 59 05 ?? ?? ?? ?? F3 0F 58 C8 F3 0F 11 "
                       "8A 10 01 00 00",
                       20, PK_DISP32, 4u, offsetof(SharedConsts, ema_tq_new), SFLAG_DATA_PASS },
    [S_DEACT_MT] = { "DEACT_mt", G_CORE,
                     "48 8D 55 F7 49 8B CE E8 ?? ?? ?? ?? 48 8B 4B 18 ?? ?? ?? ?? ?? ?? ?? FE C0 0F B6 D0 88 91 EF 03 "
                     "00 00 8D 42 FC A8 07 75 07 40 30 B1 ED 03 00 00",
                     16, PK_REL32_JMP, 7u, offsetof(CaveSet, DEACT_MT), SFLAG_NONE },
    [S_DEACT_ST] = { "DEACT_st", G_CORE,
                     "48 8B 46 18 FF 80 E8 00 00 00 48 8B 4E 18 ?? ?? ?? ?? ?? ?? ?? FE C0 0F B6 D0 88 91 EF 03 00 00 "
                     "8D 42 FC A8 07 75 07 80 B1 ED 03 00 00 01",
                     14, PK_REL32_JMP, 7u, offsetof(CaveSet, DEACT_ST), SFLAG_NONE },
    [S_CAM_FP_LEAD] = { "CAM_fp_lead", G_CORE,
                        "0F 2F D0 72 0B F3 0F 5D 15 ?? ?? ?? ?? 0F 28 C2 F3 0F 59 05 ?? ?? ?? ?? 4C 8D 44 24 70 48 8D "
                        "54 24 20 F3 0F 10 1D ?? ?? ?? ??",
                        20, PK_DISP32, 4u, offsetof(SharedConsts, cam_fp_lead), SFLAG_DATA_PASS },
    [S_FRAME_DT_CAP] = { "FRAME_dt_cap", G_CORE,
                         "49 8B 4F 20 E8 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? E8 ?? ?? ?? ?? 49 8B 4F 20 E8 ?? ?? ?? ?? 49 "
                         "8B 4F 20 E8 ?? ?? ?? ?? 84 C0 75 49",
                         9, PK_REL32_JMP, 7u, offsetof(CaveSet, FRAME_DT_CAP), SFLAG_SUBSTEP_CAP },
    [S_WHEEL_VFWD] = { "WHEEL_vfwd", G_CORE,
                       "0F 58 D0 0F C6 C9 AA 0F 58 D1 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? F3 0F 11 93 70 "
                       "01 00 00 49 63 80 C0 00 00 00",
                       10, PK_REL32_JMP, 16u, offsetof(CaveSet, WHEEL_VFWD), SFLAG_NONE },
    [S_WHEEL_WET_DRY] = { "WHEEL_wet_dry", G_CORE,
                          "75 08 F3 0F 10 15 ?? ?? ?? ?? F3 0F 59 15 ?? ?? ?? ?? F3 0F 5C CA F3 0F 5F CC F3 0F 11 8B "
                          "90 01 00 00",
                          14, PK_DISP32, 4u, offsetof(SharedConsts, wheel_wet_dry), SFLAG_DATA_PASS },
    [S_WHEEL_MUD_SHED] = { "WHEEL_mud_shed", G_CORE,
                           "0F 28 CA 0F 28 C2 F3 0F 59 08 F3 0F 59 15 ?? ?? ?? ?? F3 0F 59 0D ?? ?? ?? ?? F3 0F 59 C3 "
                           "F3 0F 58 8B 8C 01 00 00",
                           14, PK_DISP32, 4u, offsetof(SharedConsts, wheel_mud_shed), SFLAG_DATA_PASS },
    [S_WHEEL_MUD_GAIN] = { "WHEEL_mud_gain", G_CORE,
                           "0F 28 CA 0F 28 C2 F3 0F 59 08 F3 0F 59 15 ?? ?? ?? ?? F3 0F 59 0D ?? ?? ?? ?? F3 0F 59 C3 "
                           "F3 0F 58 8B 8C 01 00 00",
                           22, PK_DISP32, 4u, offsetof(SharedConsts, wheel_mud_gain), SFLAG_DATA_PASS },
    [S_WHEEL_MUD_WASH] = { "WHEEL_mud_wash", G_CORE,
                           "F3 0F 58 8B 8C 01 00 00 F3 0F 59 D5 F3 0F 59 05 ?? ?? ?? ?? F3 0F 5C C8 F3 0F 5C CA 0F 2F "
                           "CC 73 0A F3 0F 11 A3 8C 01 00 00",
                           16, PK_DISP32, 4u, offsetof(SharedConsts, wheel_mud_wash), SFLAG_DATA_PASS },
    [S_ICE_ENTER] = { "ICE_enter", G_CORE,
                      "44 0F 29 40 B8 44 0F 29 48 A8 ?? ?? ?? ?? ?? ?? ?? ?? 0F 84 ?? ?? ?? ?? 48 8B 79 38 F3 0F 10 BB "
                      "A8 01 00 00",
                      10, PK_REL32_JMP, 8u, offsetof(CaveSet, ICE_ENTER), SFLAG_ICE_SOLO },
    [S_ICE_SAMPLE] = { "ICE_sample", G_CORE,
                       "48 8D 8C 24 E8 00 00 00 ?? ?? ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? F3 44 0F 58 44 24 54", 8,
                       PK_REL32_JMP, 6u, offsetof(CaveSet, ICE_SAMPLE), SFLAG_ICE_SOLO },
    [S_ICE_LINEAR] = { "ICE_linear", G_CORE,
                       "48 8B 06 48 8D 15 ?? ?? ?? ?? 48 8B CE ?? ?? ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 48 8B 06 48 "
                       "8D 15 ?? ?? ?? ?? 48 8B CE",
                       13, PK_REL32_JMP, 6u, offsetof(CaveSet, ICE_LINEAR), SFLAG_NONE },
    [S_ICE_ANGULAR] = { "ICE_angular", G_CORE,
                        "48 8B 06 48 8D 15 ?? ?? ?? ?? 48 8B CE ?? ?? ?? ?? ?? ?? 41 0F 2F F0 0F 83 ?? ?? ?? ?? F3 0F "
                        "10 84 24 D0 00 00 00",
                        13, PK_REL32_JMP, 6u, offsetof(CaveSet, ICE_ANGULAR), SFLAG_NONE },
    [S_ICE_EXIT] = { "ICE_exit", G_CORE,
                     "4C 8B C3 33 D2 48 8B 49 38 E8 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 41 0F 28 73 F0 41 0F 28 7B E0 "
                     "45 0F 28 43 D0",
                     14, PK_REL32_JMP, 8u, offsetof(CaveSet, ICE_EXIT), SFLAG_ICE_SOLO },
    [S_ICE_IDLE] = { "ICE_idle", G_CORE,
                     "83 B9 18 01 00 00 00 0F 85 AD FE FF FF ?? ?? ?? ?? ?? ?? 45 84 DB 75 44 45 38 5D 42 74 06 44 38 "
                     "58 19 75 38 48 89 7C 24 20",
                     13, PK_REL32_JMP, 6u, offsetof(CaveSet, ICE_IDLE), SFLAG_NONE },
    [S_ICE_POSE] = { "ICE_pose", G_CORE,
                     "41 38 5D 40 0F 85 5D 03 00 00 41 38 5D 42 0F 85 53 03 00 00 ?? ?? ?? ?? ?? 33 D2 48 8B 09 E8 31 "
                     "99 07 00",
                     20, PK_REL32_JMP, 5u, offsetof(CaveSet, ICE_POSE), SFLAG_NONE },
    [S_ICE_LIST] = { "ICE_list", G_CORE,
                     "0F 5C D9 0F 29 9D 60 01 00 00 ?? ?? ?? ?? ?? ?? ?? 4C 89 85 50 02 00 00 49 8B 9F A0 00 00 00", 10,
                     PK_REL32_JMP, 7u, offsetof(CaveSet, ICE_LIST), SFLAG_NONE },
    [S_ICE_UNLOAD] = { "ICE_unload", G_CORE,
                       "?? ?? ?? ?? ?? 45 84 E4 75 05 41 B0 01 EB 03 45 33 C0 4C 89 4C 24 20 41 B1 01 49 8B D5 48 8B "
                       "CF",
                       0, PK_REL32_JMP, 5u, offsetof(CaveSet, ICE_UNLOAD), SFLAG_NONE },
    [S_ICE_RETIRED] = { "ICE_retired", G_CORE,
                        "?? ?? ?? ?? ?? C6 44 24 20 00 4D 8B CC 45 8B 44 36 0C 33 D2 49 8B CD E8 AB DF FF FF", 0,
                        PK_REL32_JMP, 5u, offsetof(CaveSet, ICE_RETIRED), SFLAG_ICE_SOLO },
    [S_ICE_CREATED] = { "ICE_created", G_CORE,
                        "4C 8D 46 20 48 8B D3 49 8B CD E8 0C D2 FF FF ?? ?? ?? ?? ?? ?? ?? 0F 84 DB 02 00 00 45 33 C0 "
                        "48 8B D3 49 8B CD",
                        15, PK_REL32_JMP, 7u, offsetof(CaveSet, ICE_CREATED), SFLAG_ICE_SOLO },
    [S_ICE_OCC] = { "ICE_occ", G_CORE, "49 8B 44 36 18 ?? ?? ?? ?? ?? ?? ?? 0F 85 2C 05 00 00 41 8B 4C 24 28", 5,
                    PK_REL32_JMP, 7u, offsetof(CaveSet, ICE_OCC), SFLAG_ICE_SOLO },
    [S_MUD_SURFACE] = { "mud_surface", G_CORE,
                        "E8 F7 AE DC FF 4C 89 64 24 20 41 B1 03 4C 8B C3 BA A2 00 00 00 49 8B CF E8 6F BA DC FF", 5,
                        PK_REL32_JMP, 5u, offsetof(CaveSet, MUD_SURFACE), SFLAG_ICE_SOLO },
    [S_MUD_TERRAIN] = { "mud_terrain", G_CORE,
                        "4C 8B 47 28 48 89 74 24 20 41 B1 01 BA A2 00 00 00 49 8B CE E8 E2 F1 DE FF", 4, PK_REL32_JMP,
                        5u, offsetof(CaveSet, MUD_TERRAIN), SFLAG_ICE_SOLO },
    [S_ICE50_PHYS] = { "ice50_phys", G_CORE, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 0F B7 C2 44",
                       0, PK_REL32_JMP, 5u, offsetof(CaveSet, ICE50_PHYS), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_PRE] = { "ice50_pre", G_CORE,
                      "48 8B C4 41 56 48 83 EC 60 48 C7 40 C8 FE FF FF FF 48 89 58 08 48 89 70 10 48 89 78 18 8B DA", 0,
                      PK_REL32_JMP, 5u, offsetof(CaveSet, ICE50_PRE), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_DONE] = { "ice50_done", G_CORE,
                       "C6 46 10 01 4C 8D 5C 24 50 49 8B 5B 30 49 8B 6B 40 49 8B E3 41 5F 41 5E 41 5C 5F 5E C3", 0,
                       PK_REL32_JMP, 9u, offsetof(CaveSet, ICE50_DONE), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_SAVE_IN] = { "ice50_save_in", G_CORE,
                          "48 8B C4 4C 89 40 18 48 89 50 10 48 89 48 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8D A8 "
                          "D8 FE FF FF 48 81 EC E8 01 00",
                          0, PK_REL32_JMP, 7u, offsetof(CaveSet, ICE50_SAVE_IN), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_READ_IN] = { "ice50_read_in", G_CORE,
                          "44 89 4C 24 20 48 89 54 24 10 48 89 4C 24 08 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 "
                          "A0 EC FF FF B8 60 14 00",
                          0, PK_REL32_JMP, 5u, offsetof(CaveSet, ICE50_READ_IN), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_SAVE_OUT] = { "ice50_save_out", G_CORE,
                           "48 8B 8D 70 01 00 00 E8 2B B9 F9 FF 0F 28 B4 24 D0 01 00 00 48 81 C4 E8 01 00 00 41 5F 41 "
                           "5E 41",
                           12, PK_REL32_JMP, 8u, offsetof(CaveSet, ICE50_SAVE_OUT), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_READ_OUT] = { "ice50_read_out", G_CORE,
                           "48 8D 8D 20 01 00 00 E8 65 C9 15 00 0F B6 C3 48 8B 9C 24 B0 14 00 00 48 81 C4 60 14 00 00 "
                           "41 5F",
                           15, PK_REL32_JMP, 8u, offsetof(CaveSet, ICE50_READ_OUT), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_REPLAY] = { "ice50_replay", G_CORE,
                         "49 8B 56 38 48 8B 8E 18 01 00 00 48 85 D2 75 34 48 85 C9 74 0C E8 75 EA B7", 0, PK_REL32_JMP,
                         11u, offsetof(CaveSet, ICE50_REPLAY), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_LIST] = { "ice50_list", G_CORE,
                       "4C 8B 40 08 4C 2B 00 49 C1 F8 03 4D 85 C0 0F 84 F5 12 00 00 33 FF F3 44 0F 10", 0, PK_REL32_JMP,
                       7u, offsetof(CaveSet, ICE50_LIST), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_TICK] = { "ice50_tick", G_CORE,
                       "48 8B 4C 24 60 48 8B 54 24 68 48 3B CA 0F 84 A4 00 00 00 48 83 C1 0C F3 0F 10", 0, PK_REL32_JMP,
                       5u, offsetof(CaveSet, ICE50_TICK), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_RAW] = { "ice50_raw", G_CORE,
                      "48 8B 55 30 49 8B CE E8 75 8F FF FF 48 85 DB 74 08 48 8B CB E8 28 D0 B9 00 48", 0, PK_REL32_JMP,
                      7u, offsetof(CaveSet, ICE50_RAW), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_PARSE] = { "ice50_parse", G_CORE,
                        "4C 8B C5 48 8B D6 48 8B CB E8 27 FF 01 00 48 8B 0B 48 85 C9 74 08 E8 DA EA B9", 0,
                        PK_REL32_JMP, 6u, offsetof(CaveSet, ICE50_PARSE), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_LOAD] = { "ice50_load", G_CORE,
                       "4C 8D 45 08 49 8B D6 49 8B CD E8 C4 5D 3A 00 FF C6 89 75 A4 41 3B 76 20 0F 82", 0, PK_REL32_JMP,
                       7u, offsetof(CaveSet, ICE50_LOAD), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_OPEN] = { "ice50_open", G_CORE,
                       "41 8B F0 44 8B F2 4C 8B F9 45 33 C9 45 33 C0 33 D2 B9 F8 00 00 00 E8 91 0F B4", 0, PK_REL32_JMP,
                       9u, offsetof(CaveSet, ICE50_OPEN), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_SKIPPED] = { "ice50_skipped", G_CORE,
                          "84 C0 0F 84 5A 01 00 00 48 8B CE E8 0C 10 15 00 48 8D 88 88 07 00 00 48", 0, PK_REL32_JMP,
                          8u, offsetof(CaveSet, ICE50_SKIPPED), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_REFRESH] = { "ice50_refresh", G_CORE,
                          "48 8B CE E8 78 4D FF FF F3 0F 10 95 00 01 00 00 48 8B 95 D8 00 00 00 48", 0, PK_REL32_JMP,
                          8u, offsetof(CaveSet, ICE50_REFRESH), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_ICE50_CLOSE] = { "ice50_close", G_CORE,
                        "48 8B 1F 48 8B 0B 48 85 C9 74 0F 48 8B 01 FF 50 08 48 8B 07 48 89 28 48 8B 1F", 0,
                        PK_REL32_JMP, 6u, offsetof(CaveSet, ICE50_CLOSE), SFLAG_ICE_SOLO | SFLAG_ICE50 },
    [S_MUD_QUEUE] = { "mud_queue", G_CORE,
                      "48 8D 45 9F 48 89 44 24 20 44 8B CE 4F 8B 44 F7 08 4B 8B 14 F7 48 8D 0D 3A B7 E6 01 E8 F5 67 F7 "
                      "FF",
                      4, PK_REL32_JMP, 5u, offsetof(CaveSet, MUD_QUEUE), SFLAG_ICE_SOLO },
    [S_MUD_ALT] = { "mud_alt", G_CORE,
                    "48 8D 45 A7 48 89 44 24 20 44 8B CE 4F 8B 44 F7 08 4B 8B 14 F7 48 8D 0D 86 AF E6 01 E8 41 60 F7 "
                    "FF",
                    4, PK_REL32_JMP, 5u, offsetof(CaveSet, MUD_ALT), SFLAG_ICE_SOLO },
    [S_MUD_START] = { "mud_start", G_CORE, "80 BE DD 00 00 00 00 74 31 F3 0F 10 05 20 B7 93 01 F3 0F 11 44 24 20 F3", 0,
                      PK_REL32_JMP, 7u, offsetof(CaveSet, MUD_START), SFLAG_ICE_SOLO },
    [S_MUD_MODEL] = { "mud_model", G_CORE, "45 33 C9 44 8B 44 24 54 8B 54 24 50 48 8B 4C 24 58 E8 6D EB 52 00 90 C7", 0,
                      PK_REL32_JMP, 8u, offsetof(CaveSet, MUD_MODEL), SFLAG_ICE_SOLO },
    [S_MUD_TREAD] = { "mud_tread", G_CORE, "48 8B 46 58 48 39 46 50 0F 84 AE 01 00 00 C7 45 D0 A8 00 00 00 48 89 7D", 0,
                      PK_REL32_JMP, 8u, offsetof(CaveSet, MUD_TREAD), SFLAG_ICE_SOLO },
    [S_MUD_END] = { "mud_end", G_CORE, "80 BD 90 01 00 00 00 74 3D 4D 8B C5 33 D2 48 8B CF E8 82 ED 52 00 4D 85", 0,
                    PK_REL32_JMP, 7u, offsetof(CaveSet, MUD_END), SFLAG_ICE_SOLO },
    [S_MUD_WHEEL] = { "mud_wheel", G_CORE, "44 0F 2F AB 70 01 00 00 F3 0F 10 35 60 C0 5E 01 73 05 0F 28 C6 EB 08 F3", 0,
                      PK_REL32_JMP, 8u, offsetof(CaveSet, MUD_WHEEL), SFLAG_ICE_SOLO },
    [S_MUD_FINISH] = { "mud_finish", G_CORE, "FF 90 90 03 00 00 8B F8 85 C0 0F 89 81 02 00 00 8B C8 E8 9C 33 01 00 48",
                       0, PK_REL32_JMP, 6u, offsetof(CaveSet, MUD_FINISH), SFLAG_ICE_SOLO },
    [S_MUD_EXEC] = { "mud_exec", G_CORE, "FF 90 D0 01 00 00 48 8B 03 48 8B CB FF 50 20 48 83 C4 20 5B C3 CC CC CC", 0,
                     PK_REL32_JMP, 6u, offsetof(CaveSet, MUD_EXEC), SFLAG_ICE_SOLO },
    [S_Z_TRUCK] = { "z_truck", G_CORE, "49 8B 8F E8 01 00 00 49 8B 87 F0 01 00 00 48 2B C1 48 C1 F8 03 48 85 C0", 0,
                    PK_REL32_JMP, 7u, offsetof(CaveSet, Z_TRUCK), SFLAG_ICE_SOLO },
    [S_Z_AREA] = { "z_area", G_CORE, "49 8B 4D 30 48 8B B9 A8 00 00 00 48 8B 81 B0 00 00 00 4C 8B E0 4C 2B E7", 0,
                   PK_REL32_JMP, 11u, offsetof(CaveSet, Z_AREA), SFLAG_ICE_SOLO },
    [S_Z_MAIN] = { "z_main", G_CORE, "0F 10 83 CC 00 00 00 0F 11 85 58 01 00 00 F2 0F 10 8B DC 00 00 00 F2 0F", 0,
                   PK_REL32_JMP, 7u, offsetof(CaveSet, Z_MAIN), SFLAG_ICE_SOLO },
    [S_Z_BREAK] = { "z_break", G_CORE, "0F 10 87 CC 00 00 00 0F 11 85 E0 00 00 00 F2 0F 10 8F DC 00 00 00 F2 0F", 0,
                    PK_REL32_JMP, 7u, offsetof(CaveSet, Z_BREAK), SFLAG_ICE_SOLO },
    [S_Z_ADDON] = { "z_addon", G_CORE, "0F 10 87 CC 00 00 00 0F 11 85 F8 00 00 00 F2 0F 10 8F DC 00 00 00 F2 0F", 0,
                    PK_REL32_JMP, 7u, offsetof(CaveSet, Z_ADDON), SFLAG_ICE_SOLO },
    [S_Z_BEGIN] = { "z_begin", G_CORE, "BA 01 00 00 00 C7 44 24 38 FF FF FF FF 89 5C 24 30 C6 44 24 28 7F C6 44", 0,
                    PK_REL32_JMP, 5u, offsetof(CaveSet, Z_BEGIN), SFLAG_ICE_SOLO },
    [S_Z_INST] = { "z_inst", G_CORE,
                   "E8 72 7F 39 00 4C 8B 85 18 01 00 00 4D 85 C0 74 35 BA 01 00 00 00 39 54 9F 08 8B CA 0F", 0,
                   PK_REL32_JMP, 5u, offsetof(CaveSet, Z_INST), SFLAG_ICE_SOLO },
    [S_Z_DRAW] = { "z_draw", G_CORE,
                   "E8 D2 7D 39 00 4C 8B 85 18 01 00 00 4D 85 C0 74 23 8B 44 DF 14 66 41 83 FC 02 75 12 F0", 0,
                   PK_REL32_JMP, 5u, offsetof(CaveSet, Z_DRAW), SFLAG_ICE_SOLO },
    [S_Z_DONE] = { "z_done", G_CORE, "48 8D 8D B0 02 00 00 E8 D7 56 19 00 90 45 33 C9 44 8B 45 F4 8B 55 F0 48", 0,
                   PK_REL32_JMP, 7u, offsetof(CaveSet, Z_DONE), SFLAG_ICE_SOLO },

    [S_SEAM_IN] = { "seam_in", G_CORE, "48 C7 44 24 78 00 00 00 00 4C 8D 44 24 78 33 D2 48 8B 09 E8 BB 49 52 00", 0,
                    PK_REL32_JMP, 9u, offsetof(CaveSet, SEAM_IN), SFLAG_ICE_SOLO },
    [S_SEAM_OUT] = { "seam_out", G_CORE, "FF C7 41 8B 47 04 3B F8 0F 86 11 FD FF FF 41 FF C6 45 3B 77 0C 0F 86 F4", 0,
                     PK_REL32_JMP, 6u, offsetof(CaveSet, SEAM_OUT), SFLAG_ICE_SOLO },
    [S_MUD_COPY] = { "mud_copy", G_CORE,
                     "0F AF 84 24 88 00 00 00 4C 63 C0 49 8B D6 49 8B CF E8 62 F8 14 01 48 8B 07 45 33 C9 45 33 C0 48 "
                     "8B D5 48 8B CF",
                     17, PK_REL32_JMP, 5u, offsetof(CaveSet, MUD_COPY), SFLAG_ICE_SOLO },
    [S_ICE_IMPRINT] = { "ICE_imprint", G_CORE,
                        "BA 00 00 01 00 48 8B 0E E8 AE CA 07 00 41 B1 01 ?? ?? ?? ?? ?? ?? ?? ?? BA 00 00 02 00 48 8B "
                        "0E E8 96 CA 07 00",
                        16, PK_REL32_JMP, 8u, offsetof(CaveSet, ICE_IMPRINT), SFLAG_ICE_SOLO },
    [S_ICE_NEAR] = { "ICE_near", G_CORE,
                     "48 8D 54 24 30 E8 77 73 18 00 ?? ?? ?? ?? ?? ?? C1 E8 09 A8 01 0F 85 FC 00 00 00 48 8B 8E D8 07 "
                     "00 00",
                     10, PK_REL32_JMP, 6u, offsetof(CaveSet, ICE_NEAR), SFLAG_ICE_SOLO },
    [S_ICE_REMOVED] = { "ICE_removed", G_CORE,
                        "33 D2 48 8B CD 48 89 44 24 20 ?? ?? ?? ?? ?? 84 C0 74 20 48 8B 87 A8 00 00 00", 10,
                        PK_REL32_JMP, 5u, offsetof(CaveSet, ICE_REMOVED), SFLAG_ICE_SOLO },
    [S_ICE_SHOW] = { "ICE_show", G_CORE,
                     "45 33 C0 48 8B D3 4A 8B 0C C9 ?? ?? ?? ?? ?? 48 85 F6 74 07 84 C0 74 03 C6 06 01", 10,
                     PK_REL32_JMP, 5u, offsetof(CaveSet, ICE_SHOW), SFLAG_ICE_SOLO },
    [S_ICE_HIDE] = { "ICE_hide", G_CORE,
                     "45 33 C0 49 8B D6 49 8B CF E8 3F 9F EB FF ?? ?? ?? ?? ?? ?? ?? 48 83 FA 10 72 34 48 FF C2", 14,
                     PK_REL32_JMP, 7u, offsetof(CaveSet, ICE_HIDE), SFLAG_ICE_SOLO },
    [S_ICE_APPLY] = { "ICE_apply", G_CORE,
                      "4C 8D 45 30 48 8D 55 F0 FF 90 C0 00 00 00 ?? ?? ?? ?? ?? ?? ?? ?? ?? 80 BF C8 01 00 00 00 0F 84",
                      14, PK_REL32_JMP, 9u, offsetof(CaveSet, ICE_APPLY), SFLAG_ICE_SOLO },
    [S_ICE_EXTRA] = { "ICE_extra", G_CORE, "48 8B 01 48 8D 55 90 ?? ?? ?? ?? ?? ?? 48 8B 5D A0 41 FF C5 4C 8B 46 30", 7,
                      PK_REL32_JMP, 6u, offsetof(CaveSet, ICE_EXTRA), SFLAG_ICE_SOLO },
    [S_ICE_VIEW] = { "ICE_view", G_CORE,
                     "48 8B D6 48 8B 0F E8 7E B7 23 00 ?? ?? ?? ?? ?? ?? ?? ?? ?? F3 0F 10 49 18 F3 0F 10 51 28", 11,
                     PK_REL32_JMP, 9u, offsetof(CaveSet, ICE_VIEW), SFLAG_ICE_SOLO },
    [S_ICE_BLOCK] = { "ICE_block", G_CORE,
                      "48 8B 81 F0 00 00 00 4C 03 F8 ?? ?? ?? ?? ?? 74 07 32 C0 E9 C8 02 00 00 45 32 E4", 10,
                      PK_REL32_JMP, 5u, offsetof(CaveSet, ICE_BLOCK), SFLAG_ICE_SOLO },
    [S_ICE_REPLAYED] = { "ICE_replayed", G_CORE,
                         "48 8D 95 C0 01 00 00 49 8B CF E8 DB EA BE 00 ?? ?? ?? ?? ?? ?? ?? 48 8B 10 48 8B 82 50 02 00 "
                         "00 48 2B 82 48 02 00 00",
                         15, PK_REL32_JMP, 7u, offsetof(CaveSet, ICE_REPLAYED), SFLAG_ICE_SOLO },
    [S_ICE_REPLAY] = { "ICE_replay", G_CORE,
                       "48 3B D9 0F 84 73 01 00 00 ?? ?? ?? ?? ?? ?? ?? ?? 48 C1 F9 06 48 8B 46 18 48 8B 10 "
                       "48 8B 82 50 02 00 00 48 2B 82 48 02 00 00 48 C1 F8 03 48 3B C8 0F 85 F6 00 00 00",
                       9, PK_REL32_JMP, 8u, offsetof(CaveSet, ICE_REPLAY), SFLAG_NONE },
    [S_ICE_MOTION] = { "ICE_motion", G_CORE,
                       "41 B1 01 48 3B D0 73 05 EB 92 45 32 C9 ?? ?? ?? ?? ?? 41 38 4D 47 0F 84 B2 05 00 00 49 8B 44 "
                       "36 18",
                       13, PK_REL32_JMP, 5u, offsetof(CaveSet, ICE_MOTION), SFLAG_NONE },
    [S_ICE_BREAK] = { "ICE_break", G_CORE,
                      "4C 8B E9 0F 57 C0 F3 0F 7F 44 24 38 ?? ?? ?? ?? ?? ?? ?? ?? 45 33 C0 45 39 81 C0 00 00 00 7E 25",
                      12, PK_REL32_JMP, 8u, offsetof(CaveSet, ICE_BREAK), SFLAG_ICE_SOLO },
    [S_PLANT_CHECK] = { "PLANT_check", G_BREAKABLE,
                        "49 8B 44 36 18 F3 0F 59 C1 ?? ?? ?? ?? ?? ?? ?? 72 0A 48 8B 5C 24 50 E9", 9, PK_REL32_JMP, 7u,
                        offsetof(CaveSet, PLANT_CHECK), SFLAG_NONE },
    [S_PLANT_DMG] = { "PLANT_dmg", G_BREAKABLE,
                      "48 8B CB E8 ?? ?? ?? ?? 48 8B 47 10 ?? ?? ?? ?? ?? ?? ?? ?? F3 0F 11 B0 A8 00 00 00 48 85 DB 74",
                      12, PK_REL32_JMP, 8u, offsetof(CaveSet, PLANT_DMG), SFLAG_NONE },
    [S_CLIENT_MOVE_POS] = { "CLIENT_move_pos", G_CORE,
                            "0F 28 E6 0F 28 DF 0F 14 E6 0F 14 E2 F3 0F 10 15 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? "
                            "?? ?? ?? 0F 29 A4 24 90 00 00 00 0F 29 A4 24 A0 00 00 00",
                            20, PK_REL32_JMP, 13u, offsetof(CaveSet, CLIENT_MOVE_POS), SFLAG_NONE },
    [S_MALLEABLE_COOP_WINCH] = { "MALLEABLE_coop_winch", G_CORE,
                                 "F3 0F 10 0D ?? ?? ?? ?? 49 8B CE ?? ?? ?? ?? ?? 8B 0D ?? ?? ?? ?? FF 15 ?? ?? ?? ??",
                                 11, PK_REL32_CALL, 5u, offsetof(CaveSet, MALLEABLE_SCALE), SFLAG_NONE },
    [S_MALLEABLE_CARGO_BALL] = { "MALLEABLE_cargo_ball", G_CORE,
                                 "E8 ?? ?? ?? ?? 48 8B F0 EB 03 49 8B F7 41 0F 28 C9 48 8B CE ?? ?? ?? ?? ?? 8B 0D ?? "
                                 "?? ?? ?? FF 15 ?? ?? ?? ??",
                                 20, PK_REL32_CALL, 5u, offsetof(CaveSet, MALLEABLE_SCALE), SFLAG_NONE },
    [S_MALLEABLE_TRAILER_FOOT] = { "MALLEABLE_trailer_foot", G_CORE,
                                   "F3 0F 59 0D ?? ?? ?? ?? F3 0F 59 C2 F3 0F 59 05 ?? ?? ?? ?? F3 0F 5C C8 ?? ?? ?? "
                                   "?? ?? E9 ?? ?? ?? ??",
                                   24, PK_REL32_CALL, 5u, offsetof(CaveSet, MALLEABLE_SCALE), SFLAG_NONE },
    [S_MALLEABLE_MODEL_XML] = { "MALLEABLE_model_xml", G_CORE,
                                "E8 ?? ?? ?? ?? 48 8B D8 EB 03 48 8B DF 41 0F 28 C8 48 8B CB ?? ?? ?? ?? ?? 8B 0D ?? "
                                "?? ?? ?? FF 15 ?? ?? ?? ??",
                                20, PK_REL32_CALL, 5u, offsetof(CaveSet, MALLEABLE_SCALE), SFLAG_NONE },
    [S_CONTACT_PEN_VEL] = { "CONTACT_pen_vel", G_CONTACT_REC,
                            "F3 41 0F 10 5D 0C F3 0F 10 67 05 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? F3 41 0F "
                            "59 56 0C 41 0F 57 C3 F3 0F 10 6F F1",
                            11, PK_REL32_JMP, 16u, offsetof(CaveSet, CONTACT_PEN_VEL), SFLAG_NONE },
    [S_CONTACT_PEN_VEL2] = { "CONTACT_pen_vel2", G_CONTACT_REC,
                             "F3 0F 10 6A 18 F3 0F 10 05 ?? ?? ?? ?? 0F 28 E2 0F 29 34 24 0F 57 05 ?? ?? ?? ?? F3 0F "
                             "10 15 ?? ?? ?? ?? F3 0F 10 72 04 F3 0F 59 C5",
                             31, PK_DISP32, 4u, offsetof(SharedConsts, contact_pen_vel), SFLAG_DATA_PASS },
    [S_LAUNCH_RAMP] = { "LAUNCH_ramp", G_LAUNCH,
                        "73 04 44 0F 28 D0 ?? ?? ?? ?? ?? ?? ?? ?? ?? F3 44 0F 59 96 D4 00 00 00 F3 44 0F 59 55 80", 6,
                        PK_REL32_JMP, 9u, offsetof(CaveSet, LAUNCH), SFLAG_NO_CORE_REQ },
    [S_SHIFT_KICK] = { "SHIFT_kick", G_LAUNCH,
                       "F3 0F 59 3D ?? ?? ?? ?? F3 0F 58 3D ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 8B 56 "
                       "74 8B DA C1 EB 1F 80 F3 01",
                       16, PK_REL32_JMP, 13u, offsetof(CaveSet, SHIFT_KICK), SFLAG_NO_CORE_REQ },
    [S_FRIC_BUILD_ROLL] = { "FRIC_build_roll", G_FRIC,
                            "C9 44 0F 29 45 C0 41 0F 2E C1 0F 86 3D 02 00 00 ?? ?? ?? ?? ?? ?? F3 45 0F 10 5E 24 0F BF "
                            "46 08 41 0F 28 E0 41 0F",
                            16, PK_REL32_JMP, 6u, offsetof(CaveSet, FRIC_BUILD_ROLL), SFLAG_NONE },
    [S_FRIC_BUILD_2D3D] = { "FRIC_build_2d3d", G_FRIC,
                            "0F 28 4D A0 41 0F 28 C8 F3 0F 11 85 B8 00 00 00 ?? ?? ?? ?? ?? ?? 0F 59 E3 0F C6 DB FF 0F "
                            "28 43 E0 0F 28 FE 0F 59",
                            16, PK_REL32_JMP, 6u, offsetof(CaveSet, FRIC_BUILD_2D3D), SFLAG_NONE },
    [S_FRIC_2D_S1] = { "FRIC_2d_s1", G_FRIC,
                       "0F C6 F6 FF 0F 28 C5 0F 59 F3 0F 59 C5 0F 58 F1 ?? ?? ?? ?? ?? ?? 0F 58 D8 0F 2E DA 0F 29 5D "
                       "50 0F 86 8C 01 00 00 0F 52 CB 0F",
                       16, PK_REL32_JMP, 6u, offsetof(CaveSet, FRIC_2D_S1), SFLAG_NONE },
    [S_FRIC_3D_S1] = { "FRIC_3d_s1", G_FRIC,
                       "0F C6 FF FF 0F 28 C5 0F 59 FE 0F 59 C5 0F 58 F9 ?? ?? ?? ?? ?? ?? ?? 0F 59 DF 0F 58 D8 41 0F "
                       "59 C8 0F 58 D9 0F 2E DA 0F 29 9D B0 00 00 00 0F 86 AD",
                       16, PK_REL32_JMP, 7u, offsetof(CaveSet, FRIC_3D_S1), SFLAG_NONE },
    [S_FRIC_2D_S2] = { "FRIC_2d_s2", G_FRIC,
                       "0F C6 F6 FF 0F 28 C5 0F 59 F3 0F 59 C5 0F 58 F1 ?? ?? ?? ?? ?? ?? 0F 58 D8 0F 2E DA 0F 29 9D "
                       "B0 00 00 00 0F 86 81 01 00 00 0F",
                       16, PK_REL32_JMP, 6u, offsetof(CaveSet, FRIC_2D_S2), SFLAG_NONE },
    [S_FRIC_3D_S2] = { "FRIC_3d_s2", G_FRIC,
                       "0F C6 FF FF 0F 59 C6 0F 59 D4 0F 59 FD 0F 58 F9 ?? ?? ?? ?? ?? ?? ?? ?? 0F 28 DF 0F 59 DF 0F "
                       "58 D8 0F 58 D9 0F 29 9D 90 01 00 00",
                       16, PK_REL32_JMP, 8u, offsetof(CaveSet, FRIC_3D_S2), SFLAG_NONE },
    [S_FRIC_2D_S3] = { "FRIC_2d_s3", G_FRIC,
                       "0F C6 FF FF 0F 28 C6 0F 59 FD 0F 59 C6 0F 58 F9 ?? ?? ?? ?? ?? ?? 0F 58 D8 0F 2E DA 0F 29 9D "
                       "A0 00 00 00 0F 86 81 01 00 00 0F",
                       16, PK_REL32_JMP, 6u, offsetof(CaveSet, FRIC_2D_S3), SFLAG_NONE },
    [S_FRIC_3D_S3] = { "FRIC_3d_s3", G_FRIC,
                       "0F C6 FF FF 0F 59 C6 0F 59 D4 0F 59 FD 0F 58 F9 ?? ?? ?? ?? ?? ?? ?? ?? 0F 28 DF 0F 59 DF 0F "
                       "58 D8 0F 58 D9 0F 29 9D 80 01 00 00",
                       16, PK_REL32_JMP, 8u, offsetof(CaveSet, FRIC_3D_S3), SFLAG_NONE },
    [S_FRIC_ROLL] = { "FRIC_roll", G_FRIC,
                      "CC 41 0F 28 E0 41 0F C6 E0 FF 0F 5C E1 0F 59 E0 ?? ?? ?? ?? ?? ?? 0F 28 CC 0F 59 CC 0F 58 C8 0F "
                      "28 C6 0F 59 C6 0F 2E C8 76 3D",
                      16, PK_REL32_JMP, 6u, offsetof(CaveSet, FRIC_ROLL), SFLAG_NONE },
    [S_DEACT_INTEG_S] = { "DEACT_integ_s", G_CORE,
                          "0F 58 D1 0F 5C C2 0F 11 43 50 ?? ?? ?? ?? ?? ?? ?? ?? ?? A8 03 0F 85 06 02 00 00 A8 0F 74 "
                          "1C BE 20 01 00 00",
                          10, PK_REL32_JMP, 9u, offsetof(CaveSet, DEACT_INTEG_S), SFLAG_NONE },
    [S_DEACT_INTEG_M] = { "DEACT_integ_m", G_CORE,
                          "CF 07 01 0F 11 87 F0 00 00 00 ?? ?? ?? ?? ?? ?? ?? ?? ?? A8 03 0F 85 07 02 00 00 A8 0F 74 "
                          "1B BA 3D 01 00 00",
                          10, PK_REL32_JMP, 9u, offsetof(CaveSet, DEACT_INTEG_M), SFLAG_NONE },
};
_Static_assert(sizeof(g_sites) / sizeof(g_sites[0]) == S_COUNT, "g_sites size mismatch");

#endif /* HZ240_LAYOUT_H */
