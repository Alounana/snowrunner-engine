#ifndef HZ240_EMIT_APPLY_H
#define HZ240_EMIT_APPLY_H

#include "cave_ids.h"
#include "ice_observe.h"

/* ------------------------------------------------------------------ */
/* assembly cave relocator & shared constants                          */
/* ------------------------------------------------------------------ */
typedef SrCaveDesc CaveDesc;
typedef SrCaveReloc CaveReloc;

extern const uint8_t g_cave_blob_begin[];
extern const uint8_t g_cave_descs_begin[];
extern const uint8_t g_cave_descs_end[];
extern const uint8_t g_cave_relocs_begin[];
extern const uint8_t g_cave_relocs_end[];

static inline SrCaveTable hz_cave_table(void)
{
    SrCaveTable tbl;
    tbl.blob_begin = g_cave_blob_begin;
    tbl.descs_begin = g_cave_descs_begin;
    tbl.descs_end = g_cave_descs_end;
    tbl.relocs_begin = g_cave_relocs_begin;
    tbl.relocs_end = g_cave_relocs_end;
    return tbl;
}

static int find_cave_desc(uint16_t cave_id, CaveDesc *out)
{
    SrCaveTable tbl = hz_cave_table();
    return sr_cave_find_desc(&tbl, cave_id, out);
}

static float f32_from_bits(unsigned int bits)
{
    float v;
    memcpy(&v, &bits, 4);
    return v;
}

static void set_vec4f(float dst[4], float x, float y, float z, float w)
{
    dst[0] = x;
    dst[1] = y;
    dst[2] = z;
    dst[3] = w;
}

static const void *resolve_cave_target(const HzMem *m, uint8_t tid, const void *t0, const void *t1)
{
    const SharedConsts *K;
    switch (tid) {
    case CT_FLUID_OBSERVER: {
#ifdef SR_ENGINE_MODULE
        extern volatile uintptr_t g_offroad_fluid_cb;
        return (const void *)&g_offroad_fluid_cb;
#else
        static const uintptr_t disabled = 0u;
        return &disabled;
#endif
    }
    case CT_T0: return t0;
    case CT_T1: return t1;
    case CT_FN_WINCH_REEL: return (const void *)(uintptr_t)winch_reel_hook;
    case CT_FN_MUD_STAGE: return (const void *)(uintptr_t)ice_mud_stage;
    case CT_FN_MUD_WHEEL: return (const void *)(uintptr_t)ice_mud_wheel;
    case CT_FN_MUD_LIST: return (const void *)(uintptr_t)ice_mud_list;
    case CT_FN_MUD_Z: return (const void *)(uintptr_t)ice_mud_z;
    case CT_FN_MUD_DRAW: return (const void *)(uintptr_t)ice_mud_draw;
    case CT_ICE50_PHYS: return (const void *)(uintptr_t)ice50_phys;
    case CT_ICE50_DONE: return (const void *)(uintptr_t)ice50_done;
    case CT_ICE50_IO: return (const void *)&ice50_io;
    case CT_ICE50_REPLAY: return (const void *)(uintptr_t)ice50_replay;
    case CT_ICE50_SCENE: return (const void *)(uintptr_t)ice50_scene;
    case CT_FN_MUD_TRANSFER: return (const void *)(uintptr_t)ice_mud_transfer;
    case CT_FN_ICE_IMPRINT: return (const void *)(uintptr_t)ice_imprint_hook;
    case CT_FN_ICE_NEAR: return (const void *)(uintptr_t)ice_near_hook;
    case CT_FN_ICE_OCC: return (const void *)(uintptr_t)ice_occ_hook;
    case CT_FN_ICE_REMOVED: return (const void *)(uintptr_t)ice_removed_hook;
    case CT_FN_ICE_VISUAL: return (const void *)(uintptr_t)ice_visual_hook;
    case CT_FN_ICE_APPLY: return (const void *)(uintptr_t)ice_apply_hook;
    case CT_FN_ICE_VIEW: return (const void *)(uintptr_t)ice_view_hook;
    case CT_FN_ICE_BLOCK: return (const void *)(uintptr_t)ice_block_hook;
    case CT_FN_ICE_LIFE: return (const void *)(uintptr_t)ice_lifecycle_hook;
    case CT_FN_ICE_REPLAY: return (const void *)(uintptr_t)ice_replay_hook;
    case CT_FN_ICE_IDLE: return (const void *)(uintptr_t)ice_restore_hook;
    case CT_FN_ICE_MOTION: return (const void *)(uintptr_t)ice_motion_hook;
    case CT_FN_ICE: return (const void *)(uintptr_t)ice_hook;
    case CT_FN_PLANT_OBSERVE: return (const void *)(uintptr_t)plant_observe_hook;
    case CT_FN_ICE_OBSERVE: return (const void *)(uintptr_t)ice_observe_hook;
    case CT_FN_BREAKABLE: return (const void *)(uintptr_t)breakable_eval_hook;
    case CT_FN_CAM_FP: return (const void *)(uintptr_t)cam_fp_smooth_hook;
    case CT_FN_BODY_DIG: return (const void *)(uintptr_t)body_dig_allow_hook;
    case CT_FN_BRAKE_POW: return (const void *)(uintptr_t)brake_pow_hook;
    default: break;
    }
    if (!m || !m->consts || !m->state) return NULL;
    K = m->consts;
    switch (tid) {
    case CT_PHYS_STEP: return (const void *)(uintptr_t)&m->state->phys_step;
    case CT_STEP_PHASE: return (const void *)(uintptr_t)&m->state->step_phase;
    case CT_SUBSTEP_N: return &K->substep_n;
    case CT_SUSP_STRENGTH: return &K->susp_strength;
    case CT_SUSP_DAMPING: return &K->susp_damping;
    case CT_ONE: return &K->one;
    case CT_B2_CAP: return &K->b2_cap;
    case CT_INV_SUBSTEPS: return &K->inv_substeps;
    case CT_WINCH_STRENGTH: return &K->winch_strength;
    case CT_MUD_VEC: return K->mud_vec;
    case CT_WATER_ACTIVE: return &K->water_active;
    case CT_MUD_ACTIVE: return &K->mud_active;
    case CT_WHEEL_WATER_ACTIVE: return &K->wheel_water_active;
    case CT_WHEEL_MUD_ACTIVE: return &K->wheel_mud_active;
    case CT_WATER_VEC: return K->water_vec;
    case CT_WMUD_ANG: return K->wmud_ang;
    case CT_WWAT_ANG: return K->wwat_ang;
    case CT_WMUD_LIN: return K->wmud_lin;
    case CT_WWAT_LIN: return K->wwat_lin;
    case CT_WMUD_THRUST: return K->wmud_thrust;
    case CT_WWAT_THRUST: return K->wwat_thrust;
    case CT_HYD_SCALE: return &K->hyd_scale;
    case CT_FRIC_SCALE: return &K->fric_scale;
    case CT_THRESH_999: return &K->thresh_999;
    case CT_BRAKE_LOCK_V2: return &K->brake_lock_v2;
    case CT_DRIVE_DT: return &K->drive_dt;
    case CT_DRIVE_REACT: return &K->drive_react;
    case CT_DRIVE_OVERSPEED: return &K->drive_overspeed;
    case CT_RHS_NORM: return &K->rhs_norm;
    case CT_CONTACT_BOUNCE: return &K->contact_bounce;
    case CT_LIMIT_RATIO: return &K->limit_ratio;
    case CT_LIMIT_BOUNCE: return &K->limit_bounce;
    case CT_SOFT_RHS_NORM: return &K->soft_rhs_norm;
    case CT_FRAME_DT_CAP: return &K->frame_dt_cap;
    case CT_WHEEL_VFWD_KEEP: return &K->wheel_vfwd_keep;
    case CT_WHEEL_VFWD_NEW: return &K->wheel_vfwd_new;
    case CT_PLANT_DMG: return &K->plant_dmg;
    case CT_CLIENT_POS_VEC: return K->client_pos_vec;
    case CT_LAUNCH_INV_W: return &K->launch_inv_w;
    case CT_LAUNCH_RNG: return &K->launch_rng;
    case CT_LAUNCH_MIN: return &K->launch_min;
    case CT_SHIFT_KICK: return &K->shift_kick;
    case CT_PEN_DECAY_SOFT: return &K->contact_pen_decay_soft;
    case CT_PEN_DECAY_HARD: return &K->contact_pen_decay_hard;
    case CT_PEN_VEL_SOFT: return &K->contact_pen_vel;
    case CT_WORLD_PTR: return (const void *)(uintptr_t)&m->state->world_ptr;
    default: return NULL;
    }
}

static const void *resolve_cave_target_cb(void *user_ctx, uint8_t tid, const void *t0, const void *t1)
{
    return resolve_cave_target((const HzMem *)user_ctx, tid, t0, t1);
}

static unsigned char *emit_cave(unsigned char **cursor, const unsigned char *code_end, uint16_t cave_id, const HzMem *m,
                                const void *t0, const void *t1, int *err)
{
    SrCaveTable tbl;
    tbl.blob_begin = g_cave_blob_begin;
    tbl.descs_begin = g_cave_descs_begin;
    tbl.descs_end = g_cave_descs_end;
    tbl.relocs_begin = g_cave_relocs_begin;
    tbl.relocs_end = g_cave_relocs_end;
    return sr_cave_emit(&tbl, cursor, code_end, cave_id, resolve_cave_target_cb, (void *)m, t0, t1, err);
}

/* Shared between cave creation and transaction selection. */
static int winch_strength_active(void)
{
    return g_on[G_WINCH] && g_winch_strength_fix && (g_on[G_CORE] || g_winch_strength_scale != 1.0f);
}

static int winch_reel_active(void)
{
    return g_on[G_CORE] && g_on[G_WINCH] && g_winch_reel_control;
}

static int wheel_substance_active(void)
{
    return g_on[G_CORE] && g_on[G_WHEEL_SUB] && (g_wheel_water_fix || g_wheel_mud_fix);
}

static int camera_first_person_active(void)
{
    return g_on[G_CORE] && g_on[G_CAMERA] && g_camera_first_person_smooth;
}

static int breakable_impulse_active(void)
{
    return g_on[G_CORE] && g_on[G_BREAKABLE] && g_breakable_impulse_fix;
}

static int plant_damage_active(void)
{
    return g_on[G_CORE] && g_on[G_BREAKABLE] && g_plant_damage_fix;
}

static int plant_check_active(void)
{
    return plant_damage_active() && g_trace_log;
}

static void update_shared_consts_only(HzMem *m)
{
    SharedConsts *K = m->consts;
    int n = active_substeps();
    int micro = active_microsteps();
    float inv_n = 1.0f / (float)n;
    float dt_step = 1.0f / (60.0f * (float)n);
    float rhs_norm = 4.0f / (float)(n * micro);
    float cb_base = rhs_norm * rhs_norm;
    float fp_keep = powf(0.50f, inv_n);
    float fp_alpha = 1.0f - fp_keep;

    float mraw_xz = g_mud_on ? (60.0f * inv_n * g_mud_drag) : 60.0f;
    float mraw_y = g_mud_on ? (60.0f * inv_n * g_mud_support) : 60.0f;
    float wraw_xz = g_on[G_WATER] ? (60.0f * inv_n * g_water_drag) : 60.0f;
    float wraw_y = g_on[G_WATER] ? (60.0f * inv_n * g_water_buoyancy) : 60.0f;
    float f_b2_cap = active_b2_cap();
    float f_wmud_xz = 60.0f * inv_n * g_wheel_mud_scale, f_wmud_y = 60.0f * inv_n * g_wheel_mud_support;
    float f_wwat_xz = 60.0f * inv_n * g_wheel_water_scale, f_wwat_y = 60.0f * inv_n * g_wheel_water_buoy;
    float f_mthr_xz = g_wheel_mud_thrust / g_wheel_mud_scale;
    float f_mthr_y = g_wheel_mud_thrust / g_wheel_mud_support;
    float f_wthr_xz = g_wheel_water_thrust / g_wheel_water_scale;
    float f_wthr_y = g_wheel_water_thrust / g_wheel_water_buoy;
    float f_max_dt = substep_cap_active() ? ((float)g_max_substeps * dt_step) : 1.0f;

    g_cam_fp_keep = fp_keep;
    g_cam_fp_alpha = fp_alpha;

    set_vec4f(K->mud_vec, mraw_xz, mraw_y, mraw_xz, mraw_xz);
    K->water_active = g_on[G_WATER] != 0;
    K->mud_active = g_mud_on && g_on[G_WHEEL_SUB];
    /* One shared site handles both media. Native final scaling is 60, not 60/N.
     * Neutralize the preceding thrust factor too, without changing body sampling. */
    K->wheel_water_active = K->water_active && g_wheel_water_fix;
    K->wheel_mud_active = K->mud_active && g_wheel_mud_fix;
    if (!g_wheel_water_fix) {
        f_wwat_xz = f_wwat_y = 60.0f;
        f_wthr_xz = f_wthr_y = 1.0f;
    }
    if (!g_wheel_mud_fix) {
        f_wmud_xz = f_wmud_y = 60.0f;
        f_mthr_xz = f_mthr_y = 1.0f;
    }
    set_vec4f(K->water_vec, wraw_xz, wraw_y, wraw_xz, wraw_xz);
    set_vec4f(K->cabin_dt_vec, dt_step, dt_step, dt_step, dt_step);
    set_vec4f(K->wmud_ang, f_wmud_xz, f_wmud_xz, f_wmud_xz, f_wmud_xz);
    set_vec4f(K->wwat_ang, f_wwat_xz, f_wwat_xz, f_wwat_xz, f_wwat_xz);
    set_vec4f(K->wmud_lin, f_wmud_xz, f_wmud_y, f_wmud_xz, f_wmud_xz);
    set_vec4f(K->wwat_lin, f_wwat_xz, f_wwat_y, f_wwat_xz, f_wwat_xz);
    set_vec4f(K->wmud_thrust, f_mthr_xz, f_mthr_y, f_mthr_xz, 1.0f);
    set_vec4f(K->wwat_thrust, f_wthr_xz, f_wthr_y, f_wthr_xz, 1.0f);
    set_vec4f(K->client_pos_vec, inv_n, inv_n, inv_n, inv_n);

    K->susp_strength = g_susp_strength;
    K->susp_damping = g_susp_damping;
    K->inv_substeps = inv_n;
    K->fric_scale = g_fric_scale;
    K->dt_step = dt_step;

    K->launch_min = g_launch_min;
    K->launch_inv_w = 1.0f / g_launch_ramp_w;
    K->launch_rng = 1.0f - g_launch_min;
    K->shift_kick = g_shift_kick_scale;
    K->brake_lock_v2 = g_brake_lock_v * g_brake_lock_v;
    K->drive_dt = (1.0f / 60.0f) * inv_n * g_drive_torque_scale;
    K->drive_react = (1.0f / 120.0f) * inv_n * g_drive_torque_scale;
    K->drive_overspeed = (-1.0f / 60.0f) * inv_n * g_drive_overspeed_scale;
    K->hyd_scale = (4.0f / (float)micro) * g_hyd_scale;
    K->winch_strength = g_winch_strength_scale;
    K->contact_bounce = cb_base * g_contact_bounce_scale;
    K->limit_bounce = rhs_norm * g_limit_bounce_scale;
    K->rhs_norm = rhs_norm;
    K->limit_ratio = g_limit_bounce_scale;
    K->b2_cap = f_b2_cap;
    K->soft_rhs_norm = rhs_norm;
    K->one = f32_from_bits(0x3F800000u);
    K->thresh_999 = f32_from_bits(0x3F7FBE77u);
    K->plant_dmg = inv_n / ((g_breakable_scale > 0.01f) ? g_breakable_scale : 0.01f);

    K->cam_ori_k = 0.0008f * inv_n * inv_n;
    K->cam_ori_smooth = 51.020408f * inv_n;
    K->cam_ori_damp = powf(0.96f, inv_n);
    K->cam_ori_dead = powf(0.60f, inv_n);
    K->cam_posxz_smooth = 156.25f * inv_n;
    K->cam_posy_smooth = 100.0f * inv_n;
    K->cam_pos_damp = powf(0.98f, inv_n);
    K->cam_pos_dead = powf(0.70f, inv_n);
    K->cam_fp_lead = camera_first_person_active() ? ((1.0f + fp_keep / fp_alpha) * dt_step - (1.0f / 120.0f))
                                                  : (2.0f * dt_step - (1.0f / 120.0f));
    if (K->cam_fp_lead < 0.0f) K->cam_fp_lead = 0.0f;

    K->wheel_imp_50 = 50.0f * inv_n * g_wheel_impulse_scale;
    K->wheel_imp_500 = 500.0f * inv_n * g_wheel_impulse_scale;
    K->addon_imp_420 = 420.0f * inv_n;

    K->ema_load_keep = powf(0.60f, inv_n);
    K->ema_load_new = 1.0f - K->ema_load_keep;
    K->ema_dw_keep = powf(0.30f, inv_n);
    K->ema_dw_new = (float)n * (1.0f - K->ema_dw_keep);
    K->ema_tq_keep = powf(0.80f, inv_n);
    K->ema_tq_new = 1.0f - K->ema_tq_keep;

    K->frame_dt_cap = f_max_dt;

    K->wheel_vfwd_keep = fp_keep;
    K->wheel_vfwd_new = fp_alpha;
    K->wheel_wet_dry = (1.0f / 12.0f) * inv_n;
    K->wheel_mud_shed = 0.025f * inv_n;
    K->wheel_mud_gain = 0.008f * inv_n;
    K->wheel_mud_wash = 0.002f * inv_n;

    K->contact_pen_vel = (float)n;
    K->contact_pen_decay_soft = 0.05f;
    K->contact_pen_decay_hard = 0.05f * inv_n;
    if (g_sim_hz != (uint32_t)n * 60u && g_phys_step_ptr == &m->state->phys_step)
        hz_account_steps(__atomic_load_n(&m->state->phys_step, __ATOMIC_RELAXED), (uint32_t)n * 60u);
    ice_set_rate((unsigned)n * 60u, g_ice_horizontal_half_life);
    K->substep_n = (uint32_t)n;
    if (m->state->step_phase >= K->substep_n) {
        m->state->step_phase = 0u;
    }
}

/* Only while detached. Keep cumulative physics time and hit counters. */
static void hz_clear_step_windows(void)
{
    memset(&ice_bridge, 0, sizeof ice_bridge);
    memset(ice_steps, 0, sizeof ice_steps);
    memset(g_winch_win, 0, sizeof(g_winch_win));
    memset(g_body_dig_buckets, 0, sizeof(g_body_dig_buckets));
    memset(g_breakable_buckets, 0, sizeof(g_breakable_buckets));
}

static void fill_shared_consts(HzMem *m)
{
    update_shared_consts_only(m);
    m->state->phys_step = 0u;
    g_sim_ticks = g_sim_step = 0;
    g_sim_hz = m->consts->substep_n * 60u;
    m->state->step_phase = 0u;
    m->state->world_ptr = 0u;
    g_phys_step_ptr = &m->state->phys_step;
    g_body_dig_logged = 0;
    hz_clear_step_windows();
}

static int emit_all_caves(const HzMem *m, const Locate *L, CaveSet *C, unsigned int *out_used)
{
    unsigned char *c = m->code;
    const unsigned char *end = m->code + m->code_cap;
    int err = 0;

    memset(C, 0, sizeof(*C));

    if (g_on[G_SUSP] && (g_on[G_CORE] || g_susp_strength != 1.0f || g_susp_damping != 1.0f)) {
        C->B1 = emit_cave(&c, end, CAVE_B1, m, L->s[S_B1].site + 8, NULL, &err);
        C->B2 = emit_cave(&c, end, CAVE_B2, m, L->s[S_B2].site + 8, NULL, &err);
    }

    if (g_on[G_CORE] && g_on[G_ENGINE]) {
        C->ENG = emit_cave(&c, end, CAVE_ENG, m, L->s[S_ENG].site + 8, NULL, &err);
    }

    if (winch_strength_active()) {
        C->WINCH = emit_cave(&c, end, CAVE_WINCH, m, NULL, NULL, &err);
    }

    if (g_on[G_CORE] && g_on[G_HANDBRAKE]) {
        int32_t rel;
        const unsigned char *setter;
        memcpy(&rel, L->s[S_HB].site + 1, 4);
        setter = L->s[S_HB].site + 5 + rel;
        C->HB = emit_cave(&c, end, CAVE_HB, m, setter, NULL, &err);
    }

    if (g_on[G_CORE] && (g_on[G_WATER] || g_mud_on)) {
        C->BODY_SUPPORT = emit_cave(&c, end, CAVE_BODY_SUPPORT, m, NULL, NULL, &err);
        C->WATER = emit_cave(&c, end, CAVE_WATER, m, NULL, NULL, &err);
    }

    if (wheel_substance_active() && L->s[S_WHEEL_SUB_ANG].found && L->s[S_WHEEL_SUB_LIN].found &&
        L->s[S_WHEEL_SUB_THRUST].found) {
        C->WHEEL_SUB_ANG = emit_cave(&c, end, CAVE_WHEEL_SUB_ANG, m, NULL, NULL, &err);
        C->WHEEL_SUPPORT = emit_cave(&c, end, CAVE_WHEEL_SUPPORT, m, NULL, NULL, &err);
        C->WHEEL_SUB_LIN = emit_cave(&c, end, CAVE_WHEEL_SUB_LIN, m, NULL, NULL, &err);
        C->WHEEL_SUB_THRUST =
            emit_cave(&c, end, CAVE_WHEEL_SUB_THRUST, m, L->s[S_WHEEL_SUB_THRUST].site + 8, NULL, &err);
    }

    if (g_on[G_CORE] && g_on[G_HYD]) {
        C->HYD = emit_cave(&c, end, CAVE_HYD, m, L->s[S_HYD].site + 6, NULL, &err);
    }

    if (g_on[G_CORE] && g_on[G_FRIC] && L->s[S_FRIC_BUILD_ROLL].found && L->s[S_FRIC_BUILD_2D3D].found &&
        L->s[S_FRIC_2D_S1].found && L->s[S_FRIC_3D_S1].found && L->s[S_FRIC_2D_S2].found && L->s[S_FRIC_3D_S2].found &&
        L->s[S_FRIC_2D_S3].found && L->s[S_FRIC_3D_S3].found && L->s[S_FRIC_ROLL].found) {
        const unsigned char *s;
        C->FRIC_BUILD_ROLL = emit_cave(&c, end, CAVE_FRIC_BUILD_ROLL, m, L->s[S_FRIC_BUILD_ROLL].site + 6, NULL, &err);
        C->FRIC_BUILD_2D3D = emit_cave(&c, end, CAVE_FRIC_BUILD_2D3D, m, L->s[S_FRIC_BUILD_2D3D].site + 6, NULL, &err);

        s = L->s[S_FRIC_2D_S1].site;
        C->FRIC_2D_S1 = emit_cave(&c, end, CAVE_FRIC_2D_564_RDI, m, s + 0x1A2, s + 0x1A9, &err);

        s = L->s[S_FRIC_3D_S1].site;
        C->FRIC_3D_S1 = emit_cave(&c, end, CAVE_FRIC_3D_5, m, s + 0x5D1, s + 0x5D8, &err);

        s = L->s[S_FRIC_2D_S2].site;
        C->FRIC_2D_S2 = emit_cave(&c, end, CAVE_FRIC_2D_564_RDI, m, s + 0x19A, s + 0x1A1, &err);

        s = L->s[S_FRIC_3D_S2].site;
        C->FRIC_3D_S2 = emit_cave(&c, end, CAVE_FRIC_3D_6, m, s + 0x653, s + 0x65A, &err);

        s = L->s[S_FRIC_2D_S3].site;
        C->FRIC_2D_S3 = emit_cave(&c, end, CAVE_FRIC_2D_674_RDI, m, s + 0x19A, s + 0x1A1, &err);

        s = L->s[S_FRIC_3D_S3].site;
        C->FRIC_3D_S3 = emit_cave(&c, end, CAVE_FRIC_3D_6, m, s + 0x66E, s + 0x675, &err);

        s = L->s[S_FRIC_ROLL].site;
        C->FRIC_ROLL = emit_cave(&c, end, CAVE_FRIC_2D_546_RAX, m, s + 0x57, s + 0x5E, &err);
    }

    if (winch_reel_active()) {
        C->WINCH_REEL = emit_cave(&c, end, CAVE_WINCH_REEL, m, L->s[S_WINCH_REEL].site + 0x61, NULL, &err);
    }

    if (g_on[G_CORE] && g_on[G_BRAKE]) {
        uint16_t brake_id = (active_substeps() == 4) ? CAVE_BRAKE : CAVE_BRAKE_POW;
        uint16_t lock_id = (g_brake_lock_v > 0.0f) ? CAVE_BRAKE_LOCK_SPEED : CAVE_BRAKE_LOCK_PURE;
        C->BRAKE = emit_cave(&c, end, brake_id, m, L->s[S_BRAKE].site + 10, NULL, &err);
        C->HB_BRAKE = emit_cave(&c, end, CAVE_HB_BRAKE, m, L->s[S_HB_BRAKE].site + 16, NULL, &err);
        C->BRAKE_LOCK =
            emit_cave(&c, end, lock_id, m, L->s[S_BRAKE_LOCK].site + 10, L->s[S_BRAKE_LOCK].site + 0x63, &err);
    }

    if (g_on[G_CORE] && g_on[G_DRIVE]) {
        C->DRIVE_DT = emit_cave(&c, end, CAVE_DRIVE_DT, m, L->s[S_DRIVE_DT].site + 9, NULL, &err);
        C->DRIVE_REACTION = emit_cave(&c, end, CAVE_DRIVE_REACTION, m, L->s[S_DRIVE_REACTION].site + 8, NULL, &err);
        C->DRIVE_OVERSPEED = emit_cave(&c, end, CAVE_DRIVE_OVERSPEED, m, L->s[S_DRIVE_OVERSPEED].site + 8, NULL, &err);
    }

    if (g_on[G_CORE] && g_on[G_CONTACT_REC]) {
        C->CONTACT_PEN_VEL = emit_cave(&c, end, CAVE_CONTACT_PEN_VEL, m, L->s[S_CONTACT_PEN_VEL].site + 16, NULL, &err);
        C->CONTACT_RHS = emit_cave(&c, end, CAVE_CONTACT_RHS, m, L->s[S_CONTACT_RHS].site + 11, NULL, &err);
        C->LIMIT_RHS = emit_cave(&c, end, CAVE_LIMIT_RHS, m, L->s[S_LIMIT_RHS].site + 9, NULL, &err);
        C->LIMIT_BOUNDS = emit_cave(&c, end, CAVE_LIMIT_BOUNDS, m, L->s[S_LIMIT_BOUNDS].site + 8, NULL, &err);
        C->ANG_LIMIT_RHS = emit_cave(&c, end, CAVE_ANG_LIMIT_RHS, m, L->s[S_ANG_LIMIT_RHS].site + 15, NULL, &err);
        C->ANG_FRIC_RHS = emit_cave(&c, end, CAVE_ANG_FRIC_RHS, m, L->s[S_ANG_FRIC_RHS].site + 16, NULL, &err);
        C->SOFT_EFF = emit_cave(&c, end, CAVE_SOFT_EFF, m, L->s[S_SOFT_EFF].site + 8, NULL, &err);
        C->SOFT_RHS = emit_cave(&c, end, CAVE_SOFT_RHS, m, L->s[S_SOFT_RHS].site + 9, NULL, &err);
    }

    if (g_on[G_CORE] && L->s[S_ACTIVE_SUSP].found && L->s[S_ACTIVE_SUSP2].found) {
        C->ACTIVE_SUSP = emit_cave(&c, end, CAVE_ACTIVE_SUSP, m, L->s[S_ACTIVE_SUSP].site + 8, NULL, &err);
        C->ACTIVE_SUSP2 = emit_cave(&c, end, CAVE_ACTIVE_SUSP, m, L->s[S_ACTIVE_SUSP2].site + 8, NULL, &err);
    }

    if (ice_observe_mode() && L->s[S_BREAKABLE].found) {
        unsigned char *site = L->s[S_BREAKABLE].site;
        if (!L->ice_set_broken ||
            !hexcmp(site - 30, "488bc30fb7cdf30f10084883c0080fc6c9000f59c90f58d94883e90175e8", 30))
            return 0;
        C->BREAKABLE = emit_cave(&c, end, CAVE_ICE_OBSERVE, m, site + 5, NULL, &err);
    } else if (breakable_impulse_active() && L->s[S_BREAKABLE].found) {
        ice_native_break = (IceNativeBreak)(uintptr_t)L->ice_set_broken;
        C->BREAKABLE = emit_cave(&c, end, CAVE_BREAKABLE, m, L->s[S_BREAKABLE].site + 5, NULL, &err);
    }

    if (g_on[G_CORE] && L->s[S_SUB_BODY_ANG].found) {
        C->SUB_BODY_ANG = emit_cave(&c, end, CAVE_SUB_BODY_ANG, m, L->s[S_SUB_BODY_ANG].site + 14, NULL, &err);
    }

    if (camera_first_person_active() && L->s[S_CAM_FP].found) {
        C->CAM_FP = emit_cave(&c, end, CAVE_CAM_FP, m, L->s[S_CAM_FP].site + 0x182, NULL, &err);
    }

    if (g_on[G_CORE] && L->s[S_PHYS_STEP_TICK].found) {
        C->PHYS_STEP_TICK = emit_cave(&c, end, CAVE_PHYS_STEP_TICK, m, L->s[S_PHYS_STEP_TICK].site + 7, NULL, &err);
    }

    if (substep_cap_active() && L->s[S_FRAME_DT_CAP].found) {
        C->FRAME_DT_CAP = emit_cave(&c, end, CAVE_FRAME_DT_CAP, m, L->s[S_FRAME_DT_CAP].site + 7, NULL, &err);
    }

    if (g_on[G_CORE] && L->s[S_DEACT_MT].found && L->s[S_DEACT_ST].found) {
        C->DEACT_MT =
            emit_cave(&c, end, CAVE_DEACT_GATE, m, L->s[S_DEACT_MT].site + 7, L->s[S_DEACT_MT].site + 0x4D, &err);
        C->DEACT_ST =
            emit_cave(&c, end, CAVE_DEACT_GATE, m, L->s[S_DEACT_ST].site + 7, L->s[S_DEACT_ST].site + 0x50, &err);
    }

    if (g_on[G_CORE] && L->s[S_DEACT_INTEG_S].found && L->s[S_DEACT_INTEG_M].found) {
        C->DEACT_INTEG_S = emit_cave(&c, end, CAVE_DEACT_INTEG_S, m, L->s[S_DEACT_INTEG_S].site + 9,
                                     L->s[S_DEACT_INTEG_S].site + 0x217, &err);
        C->DEACT_INTEG_M = emit_cave(&c, end, CAVE_DEACT_INTEG_M, m, L->s[S_DEACT_INTEG_M].site + 9,
                                     L->s[S_DEACT_INTEG_M].site + 0x218, &err);
    }

    if (g_on[G_BODY_DIG] && g_on[G_CORE] && L->s[S_BODY_DIG].found) {
        C->BODY_DIG = emit_cave(&c, end, CAVE_BODY_DIG, m, L->s[S_BODY_DIG].site + 9, L->s[S_BODY_DIG].site + 14, &err);
    }

    if (g_on[G_CORE] && L->s[S_WHEEL_VFWD].found) {
        C->WHEEL_VFWD = emit_cave(&c, end, CAVE_WHEEL_VFWD, m, L->s[S_WHEEL_VFWD].site + 16, NULL, &err);
    }

    if (plant_damage_active() && L->s[S_PLANT_DMG].found) {
        uint16_t plant_cid = g_trace_log ? CAVE_PLANT_DMG : CAVE_PLANT_DMG_FAST;
        C->PLANT_DMG = emit_cave(&c, end, plant_cid, m, L->s[S_PLANT_DMG].site + 8, NULL, &err);
    }

    if (g_on[G_CORE] && L->s[S_ICE_ENTER].found)
        C->ICE_ENTER = emit_cave(&c, end, CAVE_ICE_ENTER, m, L->s[S_ICE_ENTER].site + 8, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE_SAMPLE].found)
        C->ICE_SAMPLE = emit_cave(&c, end, CAVE_ICE_SAMPLE, m, L->s[S_ICE_SAMPLE].site + 6, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE_LINEAR].found)
        C->ICE_LINEAR = emit_cave(&c, end, CAVE_ICE_LINEAR, m, L->s[S_ICE_LINEAR].site + 6, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE_ANGULAR].found)
        C->ICE_ANGULAR = emit_cave(&c, end, CAVE_ICE_ANGULAR, m, L->s[S_ICE_ANGULAR].site + 6, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE_EXIT].found)
        C->ICE_EXIT = emit_cave(&c, end, CAVE_ICE_EXIT, m, L->s[S_ICE_EXIT].site + 8, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE_POSE].found) {
        unsigned char *site = L->s[S_ICE_POSE].site;
        C->ICE_POSE = emit_cave(&c, end, CAVE_ICE_POSE, m, site + 5, site + 0x353, &err);
    }
    if (g_on[G_CORE] && L->s[S_ICE_LIST].found) {
        unsigned char *site = L->s[S_ICE_LIST].site;
        C->ICE_LIST = emit_cave(&c, end, CAVE_ICE_LIST, m, site + 7, site + 150, &err);
    }
    if (g_on[G_CORE] && L->s[S_ICE_UNLOAD].found) {
        unsigned char *site = L->s[S_ICE_UNLOAD].site;
        C->ICE_UNLOAD = emit_cave(&c, end, CAVE_ICE_UNLOAD, m, site + 5, site + 15, &err);
    }
    if (g_on[G_CORE] && L->s[S_ICE_RETIRED].found)
        C->ICE_RETIRED = emit_cave(&c, end, CAVE_ICE_RETIRED, m, L->s[S_ICE_RETIRED].site + 5, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE_CREATED].found)
        C->ICE_CREATED = emit_cave(&c, end, CAVE_ICE_CREATED, m, L->s[S_ICE_CREATED].site + 7, NULL, &err);
    if (g_on[G_CORE] && L->s[S_MUD_SURFACE].found) {
        unsigned char *site = L->s[S_MUD_SURFACE].site;
        C->MUD_SURFACE = emit_cave(&c, end, CAVE_MUD_SURFACE, m, site + 5, NULL, &err);
    }
    if (g_on[G_CORE] && L->s[S_MUD_TERRAIN].found) {
        unsigned char *site = L->s[S_MUD_TERRAIN].site;
        C->MUD_TERRAIN = emit_cave(&c, end, CAVE_MUD_TERRAIN, m, site + 5, NULL, &err);
    }
    if (g_on[G_CORE] && L->s[S_ICE50_PHYS].found) {
        unsigned char *site = L->s[S_ICE50_PHYS].site;
        C->ICE50_PHYS = emit_cave(&c, end, CAVE_ICE50_PHYS, m, site + 5, NULL, &err);
    }
    if (g_on[G_CORE] && L->s[S_ICE50_PRE].found) {
        unsigned char *site = L->s[S_ICE50_PRE].site;
        C->ICE50_PRE = emit_cave(&c, end, CAVE_ICE50_PRE, m, site + 5, NULL, &err);
    }
    if (g_on[G_CORE] && L->s[S_ICE50_SAVE_IN].found)
        C->ICE50_SAVE_IN = emit_cave(&c, end, CAVE_ICE50_SAVE_IN, m, L->s[S_ICE50_SAVE_IN].site + 7, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE50_READ_IN].found)
        C->ICE50_READ_IN = emit_cave(&c, end, CAVE_ICE50_READ_IN, m, L->s[S_ICE50_READ_IN].site + 5, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE50_SAVE_OUT].found)
        C->ICE50_SAVE_OUT = emit_cave(&c, end, CAVE_ICE50_SAVE_OUT, m, L->s[S_ICE50_SAVE_OUT].site + 8, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE50_READ_OUT].found)
        C->ICE50_READ_OUT = emit_cave(&c, end, CAVE_ICE50_READ_OUT, m, L->s[S_ICE50_READ_OUT].site + 8, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE50_REPLAY].found) {
        unsigned char *site = L->s[S_ICE50_REPLAY].site;
        C->ICE50_REPLAY = emit_cave(&c, end, CAVE_ICE50_REPLAY, m, site + 11, site + 0x266, &err);
    }
    if (g_on[G_CORE] && L->s[S_ICE50_LIST].found)
        C->ICE50_LIST = emit_cave(&c, end, CAVE_ICE50_LIST, m, L->s[S_ICE50_LIST].site + 7, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE50_TICK].found)
        C->ICE50_TICK = emit_cave(&c, end, CAVE_ICE50_TICK, m, L->s[S_ICE50_TICK].site + 5, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE50_RAW].found)
        C->ICE50_RAW = emit_cave(&c, end, CAVE_ICE50_RAW, m, L->s[S_ICE50_RAW].site + 7, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE50_PARSE].found)
        C->ICE50_PARSE = emit_cave(&c, end, CAVE_ICE50_PARSE, m, L->s[S_ICE50_PARSE].site + 6, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE50_LOAD].found)
        C->ICE50_LOAD = emit_cave(&c, end, CAVE_ICE50_LOAD, m, L->s[S_ICE50_LOAD].site + 7, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE50_OPEN].found)
        C->ICE50_OPEN = emit_cave(&c, end, CAVE_ICE50_OPEN, m, L->s[S_ICE50_OPEN].site + 9, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE50_SKIPPED].found) {
        unsigned char *site = L->s[S_ICE50_SKIPPED].site;
        C->ICE50_SKIPPED = emit_cave(&c, end, CAVE_ICE50_SKIPPED, m, site + 8, site + 0x162, &err);
    }
    if (g_on[G_CORE] && L->s[S_ICE50_REFRESH].found) {
        unsigned char *site = L->s[S_ICE50_REFRESH].site;
        C->ICE50_REFRESH = emit_cave(&c, end, CAVE_ICE50_REFRESH, m, site + 8, site - 0xb280, &err);
    }
    if (g_on[G_CORE] && L->s[S_ICE50_CLOSE].found)
        C->ICE50_CLOSE = emit_cave(&c, end, CAVE_ICE50_CLOSE, m, L->s[S_ICE50_CLOSE].site + 6, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE50_DONE].found) {
        unsigned char *site = L->s[S_ICE50_DONE].site;
        C->ICE50_DONE = emit_cave(&c, end, CAVE_ICE50_DONE, m, site + 9, NULL, &err);
    }
    if (g_on[G_CORE] && L->s[S_MUD_QUEUE].found) {
        unsigned char *site = L->s[S_MUD_QUEUE].site;
        C->MUD_QUEUE = emit_cave(&c, end, CAVE_MUD_QUEUE, m, site + 5, NULL, &err);
    }
    if (g_on[G_CORE] && L->s[S_MUD_ALT].found)
        C->MUD_ALT = emit_cave(&c, end, CAVE_MUD_ALT, m, L->s[S_MUD_ALT].site + 5, NULL, &err);
    if (g_on[G_CORE] && L->s[S_MUD_START].found)
        C->MUD_START = emit_cave(&c, end, CAVE_MUD_START, m, L->s[S_MUD_START].site + 7, NULL, &err);
    if (g_on[G_CORE] && L->s[S_MUD_MODEL].found)
        C->MUD_MODEL = emit_cave(&c, end, CAVE_MUD_MODEL, m, L->s[S_MUD_MODEL].site + 8, NULL, &err);
    if (g_on[G_CORE] && L->s[S_MUD_TREAD].found)
        C->MUD_TREAD = emit_cave(&c, end, CAVE_MUD_TREAD, m, L->s[S_MUD_TREAD].site + 8, NULL, &err);
    if (g_on[G_CORE] && L->s[S_MUD_END].found)
        C->MUD_END = emit_cave(&c, end, CAVE_MUD_END, m, L->s[S_MUD_END].site + 7, NULL, &err);
    if (g_on[G_CORE] && L->s[S_MUD_WHEEL].found)
        C->MUD_WHEEL = emit_cave(&c, end, CAVE_MUD_WHEEL, m, L->s[S_MUD_WHEEL].site + 8, NULL, &err);
    if (g_on[G_CORE] && L->s[S_MUD_FINISH].found)
        C->MUD_FINISH = emit_cave(&c, end, CAVE_MUD_FINISH, m, L->s[S_MUD_FINISH].site + 6, NULL, &err);
    if (g_on[G_CORE] && L->s[S_MUD_EXEC].found)
        C->MUD_EXEC = emit_cave(&c, end, CAVE_MUD_EXEC, m, L->s[S_MUD_EXEC].site + 6, NULL, &err);
    if (g_on[G_CORE] && L->s[S_Z_TRUCK].found)
        C->Z_TRUCK = emit_cave(&c, end, CAVE_Z_TRUCK, m, L->s[S_Z_TRUCK].site + 7, NULL, &err);
    if (g_on[G_CORE] && L->s[S_Z_AREA].found)
        C->Z_AREA = emit_cave(&c, end, CAVE_Z_AREA, m, L->s[S_Z_AREA].site + 11, NULL, &err);
    if (g_on[G_CORE] && L->s[S_Z_MAIN].found)
        C->Z_MAIN = emit_cave(&c, end, CAVE_Z_MAIN, m, L->s[S_Z_MAIN].site + 7, NULL, &err);
    if (g_on[G_CORE] && L->s[S_Z_BREAK].found)
        C->Z_BREAK = emit_cave(&c, end, CAVE_Z_BREAK, m, L->s[S_Z_BREAK].site + 7, NULL, &err);
    if (g_on[G_CORE] && L->s[S_Z_ADDON].found)
        C->Z_ADDON = emit_cave(&c, end, CAVE_Z_ADDON, m, L->s[S_Z_ADDON].site + 7, NULL, &err);
    if (g_on[G_CORE] && L->s[S_Z_BEGIN].found)
        C->Z_BEGIN = emit_cave(&c, end, CAVE_Z_BEGIN, m, L->s[S_Z_BEGIN].site + 5, NULL, &err);
    if (g_on[G_CORE] && L->s[S_Z_INST].found)
        C->Z_INST =
            emit_cave(&c, end, CAVE_Z_INST, m, L->s[S_Z_INST].site + 5, L->s[S_Z_INST].site + 5 + 0x397F72, &err);
    if (g_on[G_CORE] && L->s[S_Z_DRAW].found)
        C->Z_DRAW =
            emit_cave(&c, end, CAVE_Z_DRAW, m, L->s[S_Z_DRAW].site + 5, L->s[S_Z_DRAW].site + 5 + 0x397DD2, &err);
    if (g_on[G_CORE] && L->s[S_SEAM_IN].found && L->s[S_SEAM_OUT].found) {
        C->SEAM_IN = emit_cave(&c, end, CAVE_SEAM_IN, m, L->s[S_SEAM_IN].site + 9, NULL, &err);
        C->SEAM_OUT = emit_cave(&c, end, CAVE_SEAM_OUT, m, L->s[S_SEAM_OUT].site + 6, NULL, &err);
    }
    if (g_on[G_CORE] && L->s[S_Z_DONE].found)
        C->Z_DONE = emit_cave(&c, end, CAVE_Z_DONE, m, L->s[S_Z_DONE].site + 7, NULL, &err);

    if (g_on[G_CORE] && L->s[S_MUD_COPY].found) {
        unsigned char *site = L->s[S_MUD_COPY].site;
        C->MUD_COPY = emit_cave(&c, end, CAVE_MUD_COPY, m, site + 5, site + 5 + 0x114f862, &err);
    }
    if (g_on[G_CORE] && L->s[S_ICE_IMPRINT].found)
        C->ICE_IMPRINT = emit_cave(&c, end, CAVE_ICE_IMPRINT, m, L->s[S_ICE_IMPRINT].site + 8, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE_NEAR].found)
        C->ICE_NEAR =
            emit_cave(&c, end, CAVE_ICE_NEAR, m, L->s[S_ICE_NEAR].site + 6, L->s[S_ICE_NEAR].site + 0xdd, &err);
    if (g_on[G_CORE] && L->s[S_ICE_OCC].found)
        C->ICE_OCC = emit_cave(&c, end, CAVE_ICE_OCC, m, L->s[S_ICE_OCC].site + 7, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE_REMOVED].found)
        C->ICE_REMOVED = emit_cave(&c, end, CAVE_ICE_REMOVED, m, L->s[S_ICE_REMOVED].site + 5,
                                   L->s[S_ICE_REMOVED].site + 0x184bf3, &err);
    if (g_on[G_CORE] && L->s[S_ICE_SHOW].found)
        C->ICE_SHOW =
            emit_cave(&c, end, CAVE_ICE_SHOW, m, L->s[S_ICE_SHOW].site + 5, L->s[S_ICE_SHOW].site - 0x146041, &err);
    if (g_on[G_CORE] && L->s[S_ICE_HIDE].found)
        C->ICE_HIDE = emit_cave(&c, end, CAVE_ICE_HIDE, m, L->s[S_ICE_HIDE].site + 7, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE_APPLY].found)
        C->ICE_APPLY = emit_cave(&c, end, CAVE_ICE_APPLY, m, L->s[S_ICE_APPLY].site + 9, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE_EXTRA].found)
        C->ICE_EXTRA = emit_cave(&c, end, CAVE_ICE_EXTRA, m, L->s[S_ICE_EXTRA].site + 6, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE_VIEW].found)
        C->ICE_VIEW = emit_cave(&c, end, CAVE_ICE_VIEW, m, L->s[S_ICE_VIEW].site + 9, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE_BLOCK].found)
        C->ICE_BLOCK = emit_cave(&c, end, CAVE_ICE_BLOCK, m, L->s[S_ICE_BLOCK].site + 5, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE_REPLAYED].found)
        C->ICE_REPLAYED = emit_cave(&c, end, CAVE_ICE_REPLAYED, m, L->s[S_ICE_REPLAYED].site + 7, NULL, &err);
    if (g_on[G_CORE] && L->s[S_ICE_REPLAY].found) {
        unsigned char *site = L->s[S_ICE_REPLAY].site;
        C->ICE_REPLAY = emit_cave(&c, end, CAVE_ICE_REPLAY, m, site + 8, site + 0x124, &err);
    }
    if (g_on[G_CORE] && L->s[S_ICE_MOTION].found) {
        unsigned char *site = L->s[S_ICE_MOTION].site;
        C->ICE_MOTION = emit_cave(&c, end, CAVE_ICE_MOTION, m, site + 15, site + 1473, &err);
    }
    if (g_on[G_CORE] && L->s[S_ICE_IDLE].found) {
        unsigned char *site = L->s[S_ICE_IDLE].site;
        C->ICE_IDLE = emit_cave(&c, end, CAVE_ICE_IDLE, m, site + 23, site - 0x14c, &err);
    }
    if (g_on[G_CORE] && L->s[S_ICE_BREAK].found)
        C->ICE_BREAK = emit_cave(&c, end, CAVE_ICE_BREAK, m, L->s[S_ICE_BREAK].site + 8, NULL, &err);
    if (plant_check_active() && L->s[S_PLANT_CHECK].found) {
        C->PLANT_CHECK = emit_cave(&c, end, CAVE_PLANT_CHECK, m, L->s[S_PLANT_CHECK].site + 7, NULL, &err);
    }
    if (g_on[G_CORE] && L->s[S_CLIENT_MOVE_POS].found) {
        C->CLIENT_MOVE_POS = emit_cave(&c, end, CAVE_CLIENT_MOVE_POS, m, L->s[S_CLIENT_MOVE_POS].site + 13, NULL, &err);
    }

    if (g_on[G_CORE] && L->s[S_MALLEABLE_COOP_WINCH].found && L->s[S_MALLEABLE_CARGO_BALL].found &&
        L->s[S_MALLEABLE_TRAILER_FOOT].found && L->s[S_MALLEABLE_MODEL_XML].found) {
        C->MALLEABLE_SCALE = emit_cave(&c, end, CAVE_MALLEABLE_SCALE, m, NULL, NULL, &err);
    }

    if (g_on[G_LAUNCH] && L->s[S_LAUNCH_RAMP].found && L->s[S_SHIFT_KICK].found) {
        C->LAUNCH = emit_cave(&c, end, CAVE_LAUNCH, m, L->s[S_LAUNCH_RAMP].site + 9, NULL, &err);
        C->SHIFT_KICK = emit_cave(&c, end, CAVE_SHIFT_KICK, m, L->s[S_SHIFT_KICK].site + 13, NULL, &err);
    }

    *out_used = (unsigned int)(c - m->code);
    return (!err && c <= end);
}

#endif /* HZ240_EMIT_APPLY_H */
