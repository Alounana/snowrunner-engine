/*
 * frame_skyhook.c — Viscoelastic frame torsion damping & articulated hinge stabilization
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Licensed under the GNU General Public License v3.0 (see LICENSE).
 * Attribution & Modification Notice (GPL-3.0 §5(a)):
 *   Part of SR_Engine's suspension & chassis-flex redesign inspired by Next Gen Gameplay
 *   by andizla (https://github.com/andizla/snowrunner-dashboard, GPL-3.0-only); modified
 *   in SR_Engine with dynamic per-hinge stiffness/damping scheduling and live hot-restore.
 */
#include "../tweaks_internal.h"

#define FRAME_PAIR_MAX 64
#define FRAME_MOTOR_ORIG_MAX 64u

typedef struct FrameMotorOrig {
    uintptr_t motor;
    uintptr_t atoms;
    ULONGLONG last_ms;
    float orig_k;
    float orig_d;
    float last_wrote_k;
    float last_wrote_d;
    float orig_target, last_target;
    int wrote_target;
    unsigned char has_wrote;
} FrameMotorOrig;

typedef struct {
    uintptr_t a;
    uintptr_t b;
    uintptr_t owner;
    uintptr_t bA;
    uintptr_t bB;
    uintptr_t atoms;
    uintptr_t motor;
    FrameMotorOrig *mo_cache;
    ULONGLONG last_ms;
    float orig_k;
    float orig_d;
    float min_rad;
    float max_rad;
    float theta1;
    float w_filt;
    float d_filt;
    float steer_dir;
    uint16_t idx;
    uint8_t axis_idx;
    unsigned char has_motor;
    unsigned char state_init;
} FramePairSeen;

static FramePairSeen g_frame_pairs[FRAME_PAIR_MAX];
static unsigned int g_frame_pair_cnt = 0;
static FrameMotorOrig g_frame_motor_orig[FRAME_MOTOR_ORIG_MAX];
static unsigned int g_frame_motor_orig_cnt = 0;
static volatile LONG g_frame_pair_lock = 0;
static int g_frame_mode = -1;
static float g_frame_static_ratio;
static int frame_restore_locked(void);

static int frame_update_mode_locked(int dynamic, float damping)
{
    float ratio = dynamic ? 0.0f : damping;
    if (dynamic == g_frame_mode && ratio == g_frame_static_ratio) return 0;
    int restored = frame_restore_locked();
    g_frame_mode = dynamic;
    g_frame_static_ratio = ratio;
    return restored;
}

int frame_sync_mode(int dynamic, float damping)
{
    spin_lock_acquire(&g_frame_pair_lock);
    int restored = frame_update_mode_locked(dynamic, damping);
    spin_lock_release(&g_frame_pair_lock);
    return restored;
}

static FrameMotorOrig *frame_motor_orig_find(uintptr_t motor, uintptr_t atoms)
{
    unsigned int i;
    for (i = 0; i < g_frame_motor_orig_cnt; i++) {
        if (g_frame_motor_orig[i].motor == motor && g_frame_motor_orig[i].atoms == atoms) {
            return &g_frame_motor_orig[i];
        }
    }
    return NULL;
}

static int frame_restore_motor(FrameMotorOrig *mo)
{
    if (!mo->has_wrote || !sr_mem_is_rw(mo->atoms, 0xB4u) || !sr_mem_is_rw(mo->motor, 0x28u) ||
        *(const uint16_t *)(mo->atoms + 0xA0) != 0x0012u || *(const uintptr_t *)(mo->atoms + 0xA8) != mo->motor ||
        *(const uint8_t *)(mo->motor + 0x10) != 3u)
        return 0;
    int changed = 0;
    if (mo->wrote_target && isfinite(mo->orig_k) && *(const float *)(mo->motor + 0x20) == mo->last_wrote_k) {
        *(volatile float *)(mo->motor + 0x20) = mo->orig_k;
        changed = 1;
    }
    if (isfinite(mo->orig_d) && *(const float *)(mo->motor + 0x24) == mo->last_wrote_d) {
        *(volatile float *)(mo->motor + 0x24) = mo->orig_d;
        changed = 1;
    }
    if (mo->wrote_target && isfinite(mo->orig_target) && *(const float *)(mo->atoms + 0xB0) == mo->last_target) {
        *(volatile float *)(mo->atoms + 0xB0) = mo->orig_target;
        changed = 1;
    }
    mo->has_wrote = 0;
    return changed;
}

static FrameMotorOrig *frame_motor_orig_get_or_alloc(uintptr_t motor, uintptr_t atoms, float orig_k, float orig_d,
                                                     ULONGLONG now_ms)
{
    FrameMotorOrig *mo = frame_motor_orig_find(motor, atoms);
    if (mo) {
        mo->last_ms = now_ms;
        return mo;
    }
    if (g_frame_motor_orig_cnt < FRAME_MOTOR_ORIG_MAX) {
        mo = &g_frame_motor_orig[g_frame_motor_orig_cnt++];
    } else {
        unsigned int i, oldest_i = 0;
        ULONGLONG oldest_ms = g_frame_motor_orig[0].last_ms;
        for (i = 1; i < FRAME_MOTOR_ORIG_MAX; i++) {
            if (g_frame_motor_orig[i].last_ms < oldest_ms) {
                oldest_ms = g_frame_motor_orig[i].last_ms;
                oldest_i = i;
            }
        }
        mo = &g_frame_motor_orig[oldest_i];
        frame_restore_motor(mo);
    }
    memset(mo, 0, sizeof(*mo));
    mo->motor = motor;
    mo->atoms = atoms;
    mo->last_ms = now_ms;
    mo->orig_k = orig_k;
    mo->orig_d = orig_d;
    mo->orig_target = *(const float *)(atoms + 0xB0);
    return mo;
}

static FramePairSeen *frame_pair_get(uintptr_t a, uintptr_t b, ULONGLONG now_ms, int *is_new)
{
    unsigned int i;
    FramePairSeen *fp;
    if (a > b) {
        uintptr_t t = a;
        a = b;
        b = t;
    }
    for (i = 0; i < g_frame_pair_cnt; i++) {
        if (g_frame_pairs[i].a == a && g_frame_pairs[i].b == b) {
            fp = &g_frame_pairs[i];
            if (is_new) {
                *is_new = (!fp->has_motor && now_ms >= fp->last_ms && (now_ms - fp->last_ms) > 5000ULL) ? 1 : 0;
            }
            fp->last_ms = now_ms;
            return fp;
        }
    }
    if (g_frame_pair_cnt < FRAME_PAIR_MAX) {
        fp = &g_frame_pairs[g_frame_pair_cnt++];
    } else {
        unsigned int oldest_i = 0;
        ULONGLONG oldest_ms = g_frame_pairs[0].last_ms;
        for (i = 1; i < FRAME_PAIR_MAX; i++) {
            if (g_frame_pairs[i].last_ms < oldest_ms) {
                oldest_ms = g_frame_pairs[i].last_ms;
                oldest_i = i;
            }
        }
        fp = &g_frame_pairs[oldest_i];
    }
    memset(fp, 0, sizeof(*fp));
    fp->a = a;
    fp->b = b;
    fp->last_ms = now_ms;
    if (is_new) *is_new = 1;
    return fp;
}

static void rot_body_vec(const float *r0, const float *r1, const float *r2, const float *v, float out[3])
{
    out[0] = v[0] * r0[0] + v[1] * r1[0] + v[2] * r2[0];
    out[1] = v[0] * r0[1] + v[1] * r1[1] + v[2] * r2[1];
    out[2] = v[0] * r0[2] + v[1] * r1[2] + v[2] * r2[2];
}

static int calc_hinge_angle_vel(uintptr_t bA, uintptr_t bB, uintptr_t atoms, uint8_t axis_idx, float *out_ang,
                                float *out_w)
{
    const float *rA0, *rA1, *rA2, *rB0, *rB1, *rB2, *avA, *avB;
    const float *la_c0, *la_c1, *lb_c0, *lb_c2;
    unsigned int c0_i, c1_i, c2_i;
    float a0w[3], a1w[3], b0w[3], b2w[3], b1r[3];
    float sin_v, cos_v, ang, ang_w;

    if (!ptr_ok(bA) || !ptr_ok(bB) || !ptr_ok(atoms) || axis_idx >= 3u) return 0;
    c0_i = (unsigned int)axis_idx;
    c1_i = (c0_i + 1u) % 3u;
    c2_i = (c0_i + 2u) % 3u;

    rA0 = (const float *)(bA + 0x170);
    rA1 = (const float *)(bA + 0x180);
    rA2 = (const float *)(bA + 0x190);
    rB0 = (const float *)(bB + 0x170);
    rB1 = (const float *)(bB + 0x180);
    rB2 = (const float *)(bB + 0x190);

    la_c0 = (const float *)(atoms + 0x10u + (uintptr_t)c0_i * 0x10u);
    la_c1 = (const float *)(atoms + 0x10u + (uintptr_t)c1_i * 0x10u);
    lb_c0 = (const float *)(atoms + 0x50u + (uintptr_t)c0_i * 0x10u);
    lb_c2 = (const float *)(atoms + 0x50u + (uintptr_t)c2_i * 0x10u);

    rot_body_vec(rA0, rA1, rA2, la_c0, a0w);
    rot_body_vec(rA0, rA1, rA2, la_c1, a1w);
    rot_body_vec(rB0, rB1, rB2, lb_c0, b0w);
    rot_body_vec(rB0, rB1, rB2, lb_c2, b2w);

    b1r[0] = b2w[1] * b0w[2] - b2w[2] * b0w[1];
    b1r[1] = b2w[2] * b0w[0] - b2w[0] * b0w[2];
    b1r[2] = b2w[0] * b0w[1] - b2w[1] * b0w[0];

    sin_v = a1w[0] * b2w[0] + a1w[1] * b2w[1] + a1w[2] * b2w[2];
    cos_v = a1w[0] * b1r[0] + a1w[1] * b1r[1] + a1w[2] * b1r[2];
    ang = atan2f(sin_v, cos_v);

    avA = (const float *)(bA + 0x240);
    avB = (const float *)(bB + 0x240);
    ang_w = (avA[0] - avB[0]) * a0w[0] + (avA[1] - avB[1]) * a0w[1] + (avA[2] - avB[2]) * a0w[2];

    if (!isfinite(ang) || !isfinite(ang_w) || absf_s(ang) > 3.15f) return 0;
    *out_ang = ang;
    *out_w = ang_w;
    return 1;
}

static int frame_pair_match_owner(FramePairSeen *fp)
{
    uintptr_t data, entry;
    uint16_t sz;
    uintptr_t cands[2];
    int ci;

    if (!fp || !fp->has_motor || !sr_mem_is_rw(fp->owner, 0x102u) || !sr_mem_is_rw(fp->bA, 4u) ||
        !sr_mem_is_rw(fp->bB, 4u) || !sr_mem_is_rw(fp->atoms, 0xB4u) || !sr_mem_is_rw(fp->motor, 0x28u)) {
        return 0;
    }

    if (*(const uint16_t *)(fp->atoms + 0xA0) != 0x0012u || *(const uint8_t *)(fp->atoms + 0xA2) == 0u ||
        *(const uintptr_t *)(fp->atoms + 0xA8) != fp->motor || *(const uint8_t *)(fp->motor + 0x10) != 3u) {
        return 0;
    }

    data = *(const uintptr_t *)(fp->owner + 0xF8);
    sz = *(const uint16_t *)(fp->owner + 0x100);
    if (sz > 0u && sz <= 256u && sr_mem_is_rw(data, (size_t)sz * 0x50u) && (unsigned int)fp->idx < (unsigned int)sz) {
        entry = data + (uintptr_t)fp->idx * 0x50u;
        if (*(const uintptr_t *)(entry + 0x08) == fp->bA && *(const uintptr_t *)(entry + 0x10) == fp->bB &&
            *(const uintptr_t *)(entry + 0x18) == fp->atoms && *(const uint16_t *)(entry + 0x20) >= 0x100u) {
            return 1;
        }
    }

    cands[0] = fp->owner;
    cands[1] = (fp->owner == fp->bA) ? fp->bB : fp->bA;
    for (ci = 0; ci < 2; ci++) {
        uintptr_t co = cands[ci];
        uintptr_t cdata;
        uint16_t csz;
        unsigned int k;
        if (!sr_mem_is_rw(co, 0x102u)) continue;
        cdata = *(const uintptr_t *)(co + 0xF8);
        csz = *(const uint16_t *)(co + 0x100);
        if (csz == 0u || csz > 256u || !sr_mem_is_rw(cdata, (size_t)csz * 0x50u)) continue;
        for (k = 0u; k < (unsigned int)csz; k++) {
            uintptr_t ce = cdata + (uintptr_t)k * 0x50u;
            if (*(const uintptr_t *)(ce + 0x08) == fp->bA && *(const uintptr_t *)(ce + 0x10) == fp->bB &&
                *(const uintptr_t *)(ce + 0x18) == fp->atoms && *(const uint16_t *)(ce + 0x20) >= 0x100u) {
                fp->owner = co;
                fp->idx = (uint16_t)k;
                return 1;
            }
        }
    }
    return 0;
}

static int frame_pair_step_dynamic(FramePairSeen *fp, float dt, float steer_rad, int parked_or_idle, ULONGLONG now_ms,
                                   float *out_ang_deg, float *out_eq_deg, float *out_k, float *out_d)
{
    float ang = 0.0f, ang_w = 0.0f;
    float th_deg, s, k0, k1, w_reb, steer_align, st_u, st_w;
    float t_reb_turn, t_reb_str, t_reb_eff, tm;
    float d_ref, d_in, d_vel, d_reb, vnorm, wv, d_base, d_reb_eff, d_target, ad;
    float k_tot, th_tgt;

    if (!frame_pair_match_owner(fp)) {
        if (fp) {
            fp->has_motor = 0;
            fp->state_init = 0;
        }
        return 0;
    }

    if (!calc_hinge_angle_vel(fp->bA, fp->bB, fp->atoms, fp->axis_idx, &ang, &ang_w)) {
        return 1;
    }

    if (parked_or_idle) {
        fp->theta1 *= expf(-dt / 0.12f);
        if (absf_s(fp->theta1) < 0.002f) fp->theta1 = 0.0f;
        fp->w_filt = 0.0f;
        fp->d_filt = fp->orig_d;
        fp->steer_dir = 0.0f;
        if (isfinite(fp->orig_k) && isfinite(fp->orig_d)) {
            FrameMotorOrig *mo = fp->mo_cache;
            if (!mo || mo->motor != fp->motor || mo->atoms != fp->atoms) {
                mo = frame_motor_orig_get_or_alloc(fp->motor, fp->atoms, fp->orig_k, fp->orig_d, now_ms);
                fp->mo_cache = mo;
            } else {
                mo->last_ms = now_ms;
            }
            *(volatile float *)(fp->motor + 0x20) = fp->orig_k;
            *(volatile float *)(fp->motor + 0x24) = fp->orig_d;
            if (mo->wrote_target && isfinite(mo->orig_target)) *(volatile float *)(fp->atoms + 0xB0) = mo->orig_target;
            mo->wrote_target = 0;
            mo->orig_k = fp->orig_k;
            mo->orig_d = fp->orig_d;
            mo->has_wrote = 0;
        }
        if (out_ang_deg) *out_ang_deg = ang * 57.2957795f;
        if (out_eq_deg) *out_eq_deg = 0.0f;
        if (out_k) *out_k = fp->orig_k;
        if (out_d) *out_d = fp->orig_d;
        return 1;
    }

    if (!fp->state_init || absf_s(ang - fp->theta1) > 0.6f) {
        fp->theta1 = ang;
        fp->w_filt = 0.0f;
        fp->d_filt = 0.0f;
        fp->steer_dir = 0.0f;
        fp->state_init = 1;
    }

    {
        float half_lim = (fp->min_rad < fp->max_rad) ? (0.5f * (fp->max_rad - fp->min_rad)) : 0.60f;
        float tight_t = 1.0f - clampf_s((half_lim - 0.08f) / 0.08f, 0.0f, 1.0f);
        float tight_w = tight_t * tight_t * (3.0f - 2.0f * tight_t);
        th_deg = absf_s(ang) * 57.2957795f;
        s = clampf_s(th_deg / 10.0f, 0.0f, 1.5f);
        k0 = fp->orig_k * (0.80f + 0.45f * s * s);
        k1 = fp->orig_k * g_frame_visco_gain * (1.0f - 0.72f * tight_w);
    }

    if (ang * fp->theta1 > 0.0f) {
        float shrink = absf_s(fp->theta1) - absf_s(ang);
        float u = clampf_s(shrink / 0.010f, 0.0f, 1.0f);
        w_reb = u * u * (3.0f - 2.0f * u);
    } else {
        w_reb = 0.0f;
    }

    if (absf_s(ang) > 0.012f && (ang * fp->theta1 <= 0.0f || absf_s(ang) >= absf_s(fp->theta1) - 0.002f) &&
        absf_s(steer_rad) > 0.12f) {
        float as = clampf_s(dt / (0.08f + dt), 0.01f, 1.0f);
        fp->steer_dir += as * (steer_rad - fp->steer_dir);
    } else if (absf_s(fp->theta1) < 0.008f) {
        float as = clampf_s(dt / (0.10f + dt), 0.01f, 1.0f);
        fp->steer_dir += as * (0.0f - fp->steer_dir);
    }

    steer_align = (absf_s(fp->steer_dir) > 0.05f) ? ((fp->steer_dir > 0.0f) ? steer_rad : -steer_rad) : 0.0f;
    st_u = clampf_s((steer_align - 0.12f) / 0.30f, 0.0f, 1.0f);
    st_w = st_u * st_u * (3.0f - 2.0f * st_u);

    t_reb_turn = clampf_s(g_frame_hold_time, 0.05f, 2.0f);
    t_reb_str = minf_s(0.045f, t_reb_turn);
    t_reb_eff = t_reb_str + st_w * (t_reb_turn - t_reb_str);
    tm = 0.020f + w_reb * (t_reb_eff - 0.020f);
    fp->theta1 += clampf_s(dt / (tm + dt), 0.001f, 1.0f) * (ang - fp->theta1);
    if (fp->min_rad < fp->max_rad) {
        fp->theta1 = clampf_s(fp->theta1, fp->min_rad, fp->max_rad);
    }

    fp->w_filt += clampf_s(dt / (0.015f + dt), 0.05f, 1.0f) * (ang_w - fp->w_filt);
    d_ref = (g_frame_torsion_damping > 0.0f) ? g_frame_torsion_damping : 0.10f;
    d_in = fp->orig_k * (d_ref * 0.50f);
    if (fp->orig_d > d_in) d_in = fp->orig_d;
    d_vel = fp->orig_k * (d_ref * 1.20f);
    if (d_in > d_vel) d_vel = d_in;
    d_reb = fp->orig_k * (d_ref * 2.20f);
    if (d_vel > d_reb) d_reb = d_vel;

    vnorm = absf_s(fp->w_filt) / 0.35f;
    wv = 1.0f - 1.0f / (1.0f + vnorm * vnorm);
    d_base = d_in + (d_vel - d_in) * wv;
    d_reb_eff = d_base + (0.25f + 0.75f * st_w) * (d_reb - d_base);
    d_target = d_base + w_reb * (d_reb_eff - d_base);
    ad = clampf_s(dt / (0.030f + dt), 0.02f, 1.0f);
    fp->d_filt = (fp->d_filt <= 0.0f) ? d_target : (fp->d_filt + ad * (d_target - fp->d_filt));

    k_tot = k0 + k1;
    th_tgt = (k_tot > 1.0f) ? ((k1 / k_tot) * fp->theta1) : 0.0f;
    if (fp->min_rad < fp->max_rad) {
        float half_lim = 0.5f * (fp->max_rad - fp->min_rad);
        float tight_t = 1.0f - clampf_s((half_lim - 0.08f) / 0.08f, 0.0f, 1.0f);
        float tight_w = tight_t * tight_t * (3.0f - 2.0f * tight_t);
        float eq_lim = 0.90f - 0.45f * tight_w;
        float lo = (fp->min_rad < 0.0f) ? (fp->min_rad * eq_lim) : fp->min_rad;
        float hi = (fp->max_rad > 0.0f) ? (fp->max_rad * eq_lim) : fp->max_rad;
        if (lo <= hi) th_tgt = clampf_s(th_tgt, lo, hi);
    }

    if (isfinite(k_tot) && isfinite(fp->d_filt) && isfinite(th_tgt)) {
        FrameMotorOrig *mo = fp->mo_cache;
        if (!mo || mo->motor != fp->motor || mo->atoms != fp->atoms) {
            mo = frame_motor_orig_get_or_alloc(fp->motor, fp->atoms, fp->orig_k, fp->orig_d, now_ms);
            fp->mo_cache = mo;
        } else {
            mo->last_ms = now_ms;
        }
        *(volatile float *)(fp->motor + 0x20) = k_tot;
        *(volatile float *)(fp->motor + 0x24) = fp->d_filt;
        *(volatile float *)(fp->atoms + 0xB0) = th_tgt;
        mo->orig_k = fp->orig_k;
        mo->orig_d = fp->orig_d;
        mo->last_target = th_tgt;
        mo->wrote_target = 1;
        mo->last_wrote_k = k_tot;
        mo->last_wrote_d = fp->d_filt;
        mo->has_wrote = 1;
    }
    if (out_ang_deg) *out_ang_deg = ang * 57.2957795f;
    if (out_eq_deg) *out_eq_deg = th_tgt * 57.2957795f;
    if (out_k) *out_k = k_tot;
    if (out_d) *out_d = fp->d_filt;
    return 1;
}

static char *fmt_motor(char *p, char *end, const char *tag, uintptr_t motor)
{
    uint8_t mtype;
    float max_f, k_val, d_val;
    if (!ptr_ok(motor) || p + 80 >= end) return p;
    mtype = *(const uint8_t *)(motor + 0x10);
    max_f = *(const float *)(motor + 0x1C);
    k_val = *(const float *)(motor + 0x20);
    d_val = *(const float *)(motor + 0x24);
    *p++ = ' ';
    p = ps(p, tag);
    p = ps(p, "(T=");
    p = pu(p, (unsigned int)mtype);
    p = ps(p, " max=");
    p = pf2(p, max_f);
    p = ps(p, " K=");
    p = pf2(p, k_val);
    p = ps(p, " D=");
    p = pf2(p, d_val);
    *p++ = ')';
    return p;
}

static void inspect_body_constraints(uintptr_t b1, uintptr_t b2, FramePairSeen *fp, int diag_on, int frame_dyn_on,
                                     float frame_damp_ratio, ULONGLONG now_m, char log_bufs[][384], int *log_cnt,
                                     int max_logs)
{
    uintptr_t seen_atoms[8];
    unsigned int seen_cnt = 0;
    int side;
    const float rad2deg = 57.2957795f;

    if (!ptr_ok(b1) || !ptr_ok(b2)) return;
    for (side = 0; side < 2; side++) {
        uintptr_t owner = side ? b2 : b1;
        uintptr_t target = side ? b1 : b2;
        uintptr_t data = *(const uintptr_t *)(owner + 0xF8);
        uint16_t sz = *(const uint16_t *)(owner + 0x100);
        unsigned int idx;

        if (!ptr_ok(data) || sz == 0 || sz > 256u) continue;
        for (idx = 0; idx < (unsigned int)sz; idx++) {
            uintptr_t entry = data + (uintptr_t)idx * 0x50u;
            uintptr_t bA = *(const uintptr_t *)(entry + 0x08);
            uintptr_t bB = *(const uintptr_t *)(entry + 0x10);
            uintptr_t atoms;
            uint16_t asz;
            int dup = 0;
            unsigned int si;

            if (!((bA == owner && bB == target) || (bA == target && bB == owner))) continue;
            atoms = *(const uintptr_t *)(entry + 0x18);
            asz = *(const uint16_t *)(entry + 0x20);
            if (!ptr_ok(atoms) || asz < 0x40u) continue;
            for (si = 0; si < seen_cnt; si++) {
                if (seen_atoms[si] == atoms) {
                    dup = 1;
                    break;
                }
            }
            if (dup) continue;
            if (seen_cnt < 8u) seen_atoms[seen_cnt++] = atoms;

            if (asz >= 0x100u && *(const uint16_t *)(atoms + 0xA0) == 0x0012u &&
                *(const uint16_t *)(atoms + 0xD0) == 0x000Eu) {
                uint8_t mot_en = *(const uint8_t *)(atoms + 0xA2);
                uint8_t axis_idx = *(const uint8_t *)(atoms + 0xA3);
                uintptr_t motor = *(const uintptr_t *)(atoms + 0xA8);
                float fric = *(const float *)(atoms + 0xC8);
                uint8_t lim_en = *(const uint8_t *)(atoms + 0xD2);
                float min_rad = *(const float *)(atoms + 0xD8);
                float max_rad = *(const float *)(atoms + 0xDC);
                float ax_x = 0.0f;
                int has_ax = 0, damped = 0, dyn_bound = 0;
                float old_d = 0.0f, new_d = 0.0f;

                if (*(const uint16_t *)(atoms + 0x00) == 0x0002u && axis_idx < 3u) {
                    const float *hax = (const float *)(atoms + 0x10u + (uintptr_t)axis_idx * 0x10u);
                    if (isfinite(hax[0])) {
                        ax_x = hax[0];
                        has_ax = 1;
                    }
                }
                if (mot_en && ptr_ok(motor) && has_ax && absf_s(ax_x) > 0.85f) {
                    uint8_t mtype = *(const uint8_t *)(motor + 0x10);
                    float mk = *(const float *)(motor + 0x20);
                    float md = *(const float *)(motor + 0x24);
                    if (mtype == 3u && isfinite(mk) && mk >= 10000.0f) {
                        if (frame_dyn_on &&
                            (!lim_en || (isfinite(min_rad) && isfinite(max_rad) && (max_rad - min_rad) >= 0.08f))) {
                            if (fp && !fp->has_motor) {
                                FrameMotorOrig *mo = frame_motor_orig_find(motor, atoms);
                                float orig_k = mk;
                                float orig_d = isfinite(md) ? md : 0.0f;
                                if (mo && mo->has_wrote &&
                                    absf_s(mk - mo->last_wrote_k) <= fmaxf(1.0f, 1e-3f * absf_s(mo->last_wrote_k))) {
                                    orig_k = mo->orig_k;
                                    orig_d = mo->orig_d;
                                    mo->last_ms = now_m;
                                } else if (mo) {
                                    mo->orig_k = orig_k;
                                    mo->orig_d = orig_d;
                                    mo->has_wrote = 0;
                                    mo->last_ms = now_m;
                                } else {
                                    mo = frame_motor_orig_get_or_alloc(motor, atoms, orig_k, orig_d, now_m);
                                }
                                fp->mo_cache = mo;
                                fp->owner = owner;
                                fp->bA = bA;
                                fp->bB = bB;
                                fp->idx = (uint16_t)idx;
                                fp->atoms = atoms;
                                fp->motor = motor;
                                fp->axis_idx = axis_idx;
                                fp->orig_k = orig_k;
                                fp->orig_d = orig_d;
                                if (lim_en) {
                                    fp->min_rad = min_rad;
                                    fp->max_rad = max_rad;
                                } else {
                                    fp->min_rad = -0.60f;
                                    fp->max_rad = 0.60f;
                                }
                                fp->has_motor = 1;
                                fp->state_init = 0;
                                old_d = fp->orig_d;
                                dyn_bound = 1;
                            }
                        } else if (!frame_dyn_on && frame_damp_ratio > 0.0f) {
                            float min_d = mk * frame_damp_ratio;
                            if (!isfinite(md) || md < min_d) {
                                FrameMotorOrig *mo;
                                old_d = isfinite(md) ? md : 0.0f;
                                new_d = min_d;
                                *(volatile float *)(motor + 0x24) = min_d;
                                mo = frame_motor_orig_get_or_alloc(motor, atoms, mk, old_d, now_m);
                                if (mo) {
                                    mo->orig_k = mk;
                                    mo->orig_d = old_d;
                                    mo->last_wrote_k = mk;
                                    mo->last_wrote_d = min_d;
                                    mo->has_wrote = 1;
                                }
                                damped = 1;
                            }
                        }
                    }
                }
                if ((diag_on || ((damped || dyn_bound) && g_event_log)) && *log_cnt < max_logs) {
                    char *p = log_bufs[*log_cnt];
                    char *end = p + 380;
                    p = ps(p, "[FrameInit] joint #");
                    p = pu(p, idx);
                    p = ps(p, " owner=");
                    p = px(p, (unsigned int)owner, 8);
                    p = ps(p, " asz=0x");
                    p = px(p, (unsigned int)asz, 4);
                    p = ps(p, " LimHinge motEn=");
                    p = pu(p, mot_en);
                    p = ps(p, " limEn=");
                    p = pu(p, lim_en);
                    if (has_ax) {
                        p = ps(p, " axX=");
                        p = pf2(p, ax_x);
                    }
                    p = ps(p, " lim=");
                    p = pf2(p, min_rad * rad2deg);
                    p = ps(p, "..");
                    p = pf2(p, max_rad * rad2deg);
                    p = ps(p, "deg fric=");
                    p = pf2(p, fric);
                    p = fmt_motor(p, end, "m", motor);
                    if (dyn_bound && fp && p + 48 < end) {
                        p = ps(p, " [DYN-ZENER K=");
                        p = pf2(p, fp->orig_k);
                        p = ps(p, " D=");
                        p = pf2(p, old_d);
                        *p++ = ']';
                    } else if (damped && p + 40 < end) {
                        p = ps(p, " [D:");
                        p = pf2(p, old_d);
                        p = ps(p, "->");
                        p = pf2(p, new_d);
                        *p++ = ']';
                    }
                    *p = 0;
                    (*log_cnt)++;
                }
            } else if (asz >= 0x170u && *(const uint16_t *)(atoms + 0xA0) == 0x0013u &&
                       *(const uint16_t *)(atoms + 0x110) == 0x000Fu) {
                if (diag_on && *log_cnt < max_logs) {
                    uint8_t mot_en = *(const uint8_t *)(atoms + 0xA2);
                    uintptr_t m0 = *(const uintptr_t *)(atoms + 0xE0);
                    uintptr_t m1 = *(const uintptr_t *)(atoms + 0xE8);
                    uintptr_t m2 = *(const uintptr_t *)(atoms + 0xF0);
                    uint8_t tw_en = *(const uint8_t *)(atoms + 0x112);
                    float tw_min = *(const float *)(atoms + 0x118);
                    float tw_max = *(const float *)(atoms + 0x11C);
                    float cone_max = *(const float *)(atoms + 0x13C);
                    float pl_min = *(const float *)(atoms + 0x158);
                    float pl_max = *(const float *)(atoms + 0x15C);
                    char *p = log_bufs[*log_cnt];
                    char *end = p + 380;
                    p = ps(p, "[FrameInit] joint #");
                    p = pu(p, idx);
                    p = ps(p, " owner=");
                    p = px(p, (unsigned int)owner, 8);
                    p = ps(p, " asz=0x");
                    p = px(p, (unsigned int)asz, 4);
                    p = ps(p, " Ragdoll motEn=");
                    p = pu(p, mot_en);
                    p = ps(p, " tw=");
                    p = pf2(p, tw_min * rad2deg);
                    p = ps(p, "..");
                    p = pf2(p, tw_max * rad2deg);
                    p = ps(p, " cone=");
                    p = pf2(p, cone_max * rad2deg);
                    p = ps(p, " pl=");
                    p = pf2(p, pl_min * rad2deg);
                    p = ps(p, "..");
                    p = pf2(p, pl_max * rad2deg);
                    p = ps(p, " twEn=");
                    p = pu(p, tw_en);
                    p = fmt_motor(p, end, "m0", m0);
                    p = fmt_motor(p, end, "m1", m1);
                    p = fmt_motor(p, end, "m2", m2);
                    *p = 0;
                    (*log_cnt)++;
                }
            } else if (diag_on && *log_cnt < max_logs) {
                char *p = log_bufs[*log_cnt];
                p = ps(p, "[FrameInit] joint #");
                p = pu(p, idx);
                p = ps(p, " owner=");
                p = px(p, (unsigned int)owner, 8);
                p = ps(p, " asz=0x");
                p = px(p, (unsigned int)asz, 4);
                p = ps(p, " a0=0x");
                p = px(p, *(const uint16_t *)atoms, 4);
                p = ps(p, " aA0=0x");
                p = px(p, (asz >= 0xA2u) ? *(const uint16_t *)(atoms + 0xA0) : 0u, 4);
                *p = 0;
                (*log_cnt)++;
            }
        }
    }
}

static __attribute__((noinline)) void susp_frame_inspect_cold(uintptr_t b1, uintptr_t b2, ULONGLONG now_ms, int diag_on,
                                                              int frame_dyn_on, float frame_damp_ratio)
{
    char log_bufs[12][384];
    int log_cnt = 0;
    int k;
    FramePairSeen *fp;

    spin_lock_acquire(&g_frame_pair_lock);
    fp = frame_pair_get(b1, b2, now_ms, NULL);
    inspect_body_constraints(b1, b2, fp, diag_on, frame_dyn_on, frame_damp_ratio, now_ms, log_bufs, &log_cnt, 12);
    spin_lock_release(&g_frame_pair_lock);

    for (k = 0; k < log_cnt; k++) {
        log_line(log_bufs[k]);
    }
}

/* Keep all angles from the same hinge, selecting the largest absolute deviation. */
static void frame_trace_angles(SuspTraceInfo *tr, float angle, float eq)
{
    float diff = absf_s(angle - eq);
    if ((!g_trace_log && !g_twk_bb_hook) || diff <= 0.25f || diff <= tr->fdyn_diff) return;
    tr->frame_hit = 1;
    tr->fdyn_angle = angle;
    tr->fdyn_eq = eq;
    tr->fdyn_diff = diff;
}

void frame_hinge_step(const TruckFrameSnapshot *snap, const uintptr_t *bodies, int body_cnt, int is_trailer,
                      int is_player, int diag_on, int frame_on, int frame_dyn_on, float dt, float spd, float throttle,
                      float steer_rad, ULONGLONG now_ms, SuspTraceInfo *tr, int *out_has_fdyn_diag, float *out_fdyn_ang,
                      float *out_fdyn_eq, float *out_fdyn_k, float *out_fdyn_d)
{
    int bi, bj;

    if (!is_trailer && (diag_on || frame_on) && body_cnt >= 2) {
        int handbrake_fr = (snap->handbrake != 0u);
        int parked_or_idle = (!is_player) || (handbrake_fr && spd < 0.15f && absf_s(throttle) < 0.02f);
        for (bi = 0; bi < body_cnt; bi++) {
            for (bj = bi + 1; bj < body_cnt; bj++) {
                int is_new = 0;
                int need_inspect = 0;
                FramePairSeen *fp;
                spin_lock_acquire(&g_frame_pair_lock);
                frame_update_mode_locked(frame_dyn_on, g_frame_torsion_damping);
                fp = frame_pair_get(bodies[bi], bodies[bj], now_ms, &is_new);
                if (is_new) {
                    need_inspect = 1;
                } else if (frame_dyn_on && fp->has_motor) {
                    float pa = 0.0f, pe = 0.0f, pk = 0.0f, pd = 0.0f;
                    if (frame_pair_step_dynamic(fp, dt, steer_rad, parked_or_idle, now_ms, &pa, &pe, &pk, &pd)) {
                        if (bi == 0 && bj == 1) {
                            *out_fdyn_ang = pa;
                            *out_fdyn_eq = pe;
                            *out_fdyn_k = pk;
                            *out_fdyn_d = pd;
                            *out_has_fdyn_diag = 1;
                        }
                        frame_trace_angles(tr, pa, pe);
                    } else {
                        need_inspect = 1;
                    }
                }
                spin_lock_release(&g_frame_pair_lock);
                if (need_inspect) {
                    susp_frame_inspect_cold(bodies[bi], bodies[bj], now_ms, diag_on, frame_dyn_on,
                                            g_frame_torsion_damping);
                    if (is_new && frame_dyn_on) {
                        spin_lock_acquire(&g_frame_pair_lock);
                        fp = frame_pair_get(bodies[bi], bodies[bj], now_ms, NULL);
                        if (fp && fp->has_motor) {
                            float pa = 0.0f, pe = 0.0f, pk = 0.0f, pd = 0.0f;
                            if (frame_pair_step_dynamic(fp, dt, steer_rad, parked_or_idle, now_ms, &pa, &pe, &pk,
                                                        &pd)) {
                                if (bi == 0 && bj == 1) {
                                    *out_fdyn_ang = pa;
                                    *out_fdyn_eq = pe;
                                    *out_fdyn_k = pk;
                                    *out_fdyn_d = pd;
                                    *out_has_fdyn_diag = 1;
                                }
                                frame_trace_angles(tr, pa, pe);
                            }
                        }
                        spin_lock_release(&g_frame_pair_lock);
                    }
                }
            }
        }
    }
}

static int frame_restore_locked(void)
{
    int restored = 0;
    for (unsigned i = 0; i < g_frame_pair_cnt; ++i) {
        FramePairSeen *fp = &g_frame_pairs[i];
        FrameMotorOrig *mo = fp->mo_cache;
        if (fp->has_motor && mo && fp->motor == mo->motor && fp->atoms == mo->atoms && !frame_pair_match_owner(fp))
            mo->has_wrote = 0;
    }
    for (unsigned i = 0; i < g_frame_motor_orig_cnt; i++) {
        FrameMotorOrig *mo = &g_frame_motor_orig[i];
        restored += frame_restore_motor(mo);
    }
    /* Force cold discovery even for continuously visited pairs. */
    g_frame_pair_cnt = 0;
    g_frame_motor_orig_cnt = 0;
    return restored;
}

int frame_restore_all_live(void)
{
    spin_lock_acquire(&g_frame_pair_lock);
    int restored = frame_restore_locked();
    spin_lock_release(&g_frame_pair_lock);
    return restored;
}

void frame_skyhook_reset(void)
{
    g_frame_mode = -1;
    memset(g_frame_pairs, 0, sizeof(g_frame_pairs));
    g_frame_pair_cnt = 0;
    memset(g_frame_motor_orig, 0, sizeof(g_frame_motor_orig));
    g_frame_motor_orig_cnt = 0;
    g_frame_pair_lock = 0;
}
