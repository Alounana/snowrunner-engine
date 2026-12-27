#include "../tweaks_internal.h"

int query_truck_is_scout(uintptr_t chassis_model)
{
    uintptr_t name_str, desc, tt;
    uint64_t size, cap, tsize, tcap;
    const char *tptr;

    if (!g_find_truck_desc || !ptr_ok(chassis_model)) return 0;

    name_str = chassis_model + OFF_CHASSIS_MODEL_KEY;
    size = *(const uint64_t *)(name_str + 0x10u);
    cap = *(const uint64_t *)(name_str + 0x18u);
    if (size == 0 || size >= 128 || cap < 15 || size > cap) return 0;
    if (cap >= 16 && !ptr_ok_byte(*(const uintptr_t *)name_str)) return 0;

    desc = (uintptr_t)g_find_truck_desc((const void *)name_str);
    if (!ptr_ok(desc)) return 0;

    tt = desc + 0xE8u;
    tsize = *(const uint64_t *)(tt + 0x10u);
    tcap = *(const uint64_t *)(tt + 0x18u);
    if (tsize != 5 || tcap < 15) return 0;
    tptr = (tcap >= 16) ? *(const char *const *)tt : (const char *)tt;
    if (tcap >= 16 && !ptr_ok_byte((uintptr_t)tptr)) return 0;
    return (memcmp(tptr, "SCOUT", 5) == 0) ? 1 : 0;
}

int twk_resolve_is_scout(TruckContext *ctx, uintptr_t chassis_model, ULONGLONG now_ms)
{
    int cached = -1, need_query = 1;
    if (!ctx || !ptr_ok(chassis_model)) return 0;

    spin_lock_acquire(&ctx->lock);
    if (ctx->chassis_model == chassis_model && ctx->is_scout >= 0 && ctx->is_scout_check_ms != 0ULL &&
        now_ms >= ctx->is_scout_check_ms && (now_ms - ctx->is_scout_check_ms) < 60000ULL) {
        cached = ctx->is_scout;
        need_query = 0;
    }
    spin_lock_release(&ctx->lock);

    if (!need_query) return cached;

    cached = query_truck_is_scout(chassis_model);
    spin_lock_acquire(&ctx->lock);
    ctx->chassis_model = chassis_model;
    ctx->is_scout = cached;
    ctx->is_scout_check_ms = now_ms;
    spin_lock_release(&ctx->lock);
    return cached;
}

static void scout_snorkel_probe_hook_impl(void *truck_ptr, float snorkel_y, float water_y, int snorkel_cnt)
{
    uintptr_t truck = (uintptr_t)truck_ptr;
    uintptr_t chassis_model;
    ULONGLONG now;
    TruckContext *ctx;

    if (!g_on[G_SCOUT_FLOAT] || !ptr_ok(truck)) return;
    if (twk_truck_is_remote(truck) != 0u) return;
    chassis_model = twk_truck_chassis(truck);
    if (!ptr_ok(chassis_model)) return;

    now = phys_now_ms();
    ctx = twk_truck_ctx_acquire(truck, chassis_model, 0u, now, 1);
    if (!ctx) return;

    (void)twk_resolve_is_scout(ctx, chassis_model, now);
    if (isfinite(snorkel_y) && isfinite(water_y)) {
        spin_lock_acquire(&ctx->lock);
        ctx->scout.snorkel_y = snorkel_y;
        ctx->scout.water_y = water_y;
        ctx->scout.snorkel_cnt = snorkel_cnt;
        ctx->scout.last_ms = now;
        spin_lock_release(&ctx->lock);
    }
    twk_truck_ctx_release(ctx);
}

TWK_HOOK_WRAP_VOID(scout_snorkel_probe_hook, (void *truck_ptr, float snorkel_y, float water_y, int snorkel_cnt),
                   (truck_ptr, snorkel_y, water_y, snorkel_cnt))

void scout_float_collect_body(uintptr_t b, uintptr_t *bodies, float *masses, float *vys, size_t *n_bodies,
                              float *m_collected, float *sum_mvy)
{
    size_t j;
    float inv_m, m_b;
    const float *lv;
    if (*n_bodies >= 32 || !ptr_ok(b)) return;
    for (j = 0; j < *n_bodies; j++) {
        if (bodies[j] == b) return;
    }
    inv_m = twk_body_inv_mass(b);
    if (!isfinite(inv_m) || inv_m <= 1e-7f || inv_m >= 0.2f) return;
    lv = twk_body_linvel(b);
    if (!isfinite(lv[1]) || fabsf(lv[1]) > 100.0f) return;
    m_b = 1.0f / inv_m;
    bodies[*n_bodies] = b;
    masses[*n_bodies] = m_b;
    vys[*n_bodies] = lv[1];
    (*n_bodies)++;
    *m_collected += m_b;
    *sum_mvy += m_b * lv[1];
}

void scout_float_collect_model_bodies(uintptr_t model, uintptr_t *bodies, float *masses, float *vys, size_t *n_bodies,
                                      float *m_collected, float *sum_mvy)
{
    uintptr_t mb_beg, mb_end;
    size_t n_mb, i;
    if (!ptr_ok(model)) return;
    mb_beg = sr_rd_ptr(model, OFF_CHASSIS_MB_BEG);
    mb_end = sr_rd_ptr(model, OFF_CHASSIS_MB_END);
    if (!ptr_ok(mb_beg) || !ptr_ok(mb_end) || mb_end <= mb_beg || ((mb_end - mb_beg) & 7u) != 0u) return;
    n_mb = (size_t)((mb_end - mb_beg) >> 3);
    if (n_mb > 16) n_mb = 16;
    for (i = 0; i < n_mb; i++) {
        uintptr_t b = *(const uintptr_t *)(mb_beg + i * 8u);
        scout_float_collect_body(b, bodies, masses, vys, n_bodies, m_collected, sum_mvy);
    }
}

void scout_float_step(TruckContext *ctx, TruckFrameSnapshot *snap, float *out_ay, float *out_clear)
{
    TwkScoutFloatState sf;
    int is_sc;
    ULONGLONG now;
    float clear, ramp_h = 0.15f, depth_in;
    uintptr_t ad_beg, ad_end;
    size_t i_w, n_bodies = 0;
    float max_wheel_water_d = 0.0f, wheel_avg_m = 0.0f;
    uintptr_t bodies[32];
    float masses[32], vys[32];
    float m_collected = 0.0f, sum_mvy = 0.0f, m_cargo_extra = 0.0f, v_y_avg;
    const float g_acc = 9.8f;
    float a_spring, damp_w, a_damp, max_damp_a, a_net;

    if (out_ay) *out_ay = 0.0f;
    if (out_clear) *out_clear = 0.0f;
    if (!ctx || !snap || snap->is_trailer != 0u || (snap->flags & 0x201u) == 0u || snap->n_wheels < 1u) return;

    now = GetTickCount64();
    spin_lock_acquire(&ctx->lock);
    sf = ctx->scout;
    is_sc = ctx->is_scout;
    spin_lock_release(&ctx->lock);

    if (is_sc != 1 || sf.snorkel_cnt <= 0) return;
    if (sf.last_ms == 0ULL || now < sf.last_ms || (now - sf.last_ms) > 500ULL) return;
    if (!isfinite(sf.snorkel_y) || !isfinite(sf.water_y) || sf.snorkel_y >= 1e10f || sf.water_y <= -1e10f) return;

    clear = sf.snorkel_y - sf.water_y;
    depth_in = (g_scout_float_margin + ramp_h) - clear;
    if (depth_in <= 0.0f) return;
    if (!ptr_ok(snap->chassis)) return;

    for (i_w = 0; i_w < snap->n_wheels; i_w++) {
        uintptr_t ent = *(const uintptr_t *)(snap->wheels_beg + i_w * 8u);
        uintptr_t w, cbody, wbody;
        float wd, avg_m;
        if (!ptr_ok(ent)) continue;
        w = sr_rd_ptr(ent, OFF_WMODEL_WHEEL);
        if (!ptr_ok(w)) continue;
        wd = sr_rd_f32(w, OFF_WHEEL_WATER_DEPTH);
        if (isfinite(wd) && wd > max_wheel_water_d) max_wheel_water_d = wd;
        avg_m = sr_rd_f32(w, OFF_WHEEL_AVG_MASS);
        if (wheel_avg_m <= 0.0f && isfinite(avg_m) && avg_m > 10.0f && avg_m < 50000.0f) wheel_avg_m = avg_m;
        cbody = sr_rd_ptr(w, OFF_WHEEL_CHASSIS_BODY);
        wbody = sr_rd_ptr(w, OFF_WHEEL_WHEEL_BODY);
        scout_float_collect_body(cbody, bodies, masses, vys, &n_bodies, &m_collected, &sum_mvy);
        scout_float_collect_body(wbody, bodies, masses, vys, &n_bodies, &m_collected, &sum_mvy);
    }

    if (max_wheel_water_d <= 0.05f && clear >= 0.05f) return;

    if (ptr_ok(snap->main_body))
        scout_float_collect_body(snap->main_body, bodies, masses, vys, &n_bodies, &m_collected, &sum_mvy);
    scout_float_collect_model_bodies(snap->chassis, bodies, masses, vys, &n_bodies, &m_collected, &sum_mvy);

    ad_beg = sr_rd_ptr(snap->truck, OFF_TRUCK_ADDONS_BEG);
    ad_end = sr_rd_ptr(snap->truck, OFF_TRUCK_ADDONS_END);
    if (ptr_ok(ad_beg) && ptr_ok(ad_end) && ad_end > ad_beg && ((ad_end - ad_beg) & 7u) == 0u) {
        size_t n_ad = (size_t)((ad_end - ad_beg) >> 3);
        size_t ia;
        if (n_ad > 32) n_ad = 32;
        for (ia = 0; ia < n_ad; ia++) {
            uintptr_t amodel = *(const uintptr_t *)(ad_beg + ia * 8u);
            scout_float_collect_model_bodies(amodel, bodies, masses, vys, &n_bodies, &m_collected, &sum_mvy);
        }
    }

    if (n_bodies == 0 || m_collected < 100.0f) return;

    if (wheel_avg_m > 0.0f) {
        float m_engine_total = wheel_avg_m * (float)snap->n_wheels;
        if (isfinite(m_engine_total) && m_engine_total > m_collected && m_engine_total < 250000.0f) {
            m_cargo_extra = m_engine_total - m_collected;
            if (m_cargo_extra > 100000.0f) m_cargo_extra = 100000.0f;
        }
    }

    v_y_avg = sum_mvy / m_collected;
    if (depth_in <= ramp_h) {
        a_spring = g_acc * twk_smoothstep(0.0f, ramp_h, depth_in);
    } else {
        a_spring = g_acc * (1.0f + 4.0f * (depth_in - ramp_h));
        if (a_spring > 2.5f * g_acc) a_spring = 2.5f * g_acc;
    }

    damp_w = twk_clampf(depth_in / ramp_h, 0.0f, 1.0f);
    a_damp = -g_scout_float_damping * damp_w * v_y_avg;
    max_damp_a = (0.5f * fabsf(v_y_avg)) / snap->dt;
    a_damp = twk_clampf(a_damp, -max_damp_a, max_damp_a);

    a_net = twk_clampf(a_spring + a_damp, 0.0f, 2.5f * g_acc);

    if (a_net > 1e-4f) {
        size_t ib;
        for (ib = 0; ib < n_bodies; ib++) {
            uintptr_t b = bodies[ib];
            uintptr_t motion = b + OFF_BODY_MOTION;
            uintptr_t vtable = *(const uintptr_t *)motion;
            uintptr_t fn_lin;
            float m_eff = masses[ib] + ((b == snap->main_body) ? m_cargo_extra : 0.0f);
            __attribute__((aligned(16))) float imp[4];
            hk_apply_imp_fn apply_lin;
            if (!ptr_ok(vtable)) continue;
            fn_lin = sr_rd_ptr(vtable, OFF_MOTION_VT_APPLY_LIN);
            if (!ptr_ok(fn_lin)) continue;
            imp[0] = 0.0f;
            imp[1] = m_eff * a_net * snap->dt;
            imp[2] = 0.0f;
            imp[3] = 0.0f;
            apply_lin = (hk_apply_imp_fn)fn_lin;
            apply_lin((void *)motion, imp);
        }
    }

    if (g_scout_float_righting > 0.001f && ptr_ok(snap->main_body) && snap->has_body) {
        const float *c0 = snap->fwd;
        const float *up = snap->up;
        const float *ang = snap->angvel;
        if ((up[0] * up[0] + up[1] * up[1] + up[2] * up[2]) > 0.25f) {
            float ax = -up[2];
            float az = up[0];
            float w_stab = damp_w * g_scout_float_righting;
            float k_right = 4.5f * w_stab;
            float c_ang = 3.5f * w_stab;
            float dw_x, dw_z, dw_mag, dw_lim;
            uintptr_t motion = snap->main_body + OFF_BODY_MOTION;
            uintptr_t vtable = *(const uintptr_t *)motion;
            if (up[1] < 0.0f) {
                float sin_t = sqrtf(ax * ax + az * az);
                float gain = 1.0f + (-up[1]) * 0.5f;
                if (sin_t > 0.05f) {
                    ax = (ax / sin_t) * gain;
                    az = (az / sin_t) * gain;
                } else {
                    float f_len = sqrtf(c0[0] * c0[0] + c0[2] * c0[2]);
                    if (f_len > 0.05f) {
                        ax = (c0[0] / f_len) * gain;
                        az = (c0[2] / f_len) * gain;
                    }
                }
            }
            dw_x = (k_right * ax - c_ang * ang[0]) * snap->dt;
            dw_z = (k_right * az - c_ang * ang[2]) * snap->dt;
            dw_mag = sqrtf(dw_x * dw_x + dw_z * dw_z);
            dw_lim = twk_minf(6.0f * snap->dt, 0.15f);
            if (dw_mag > dw_lim && dw_mag > 1e-6f) {
                float sc = dw_lim / dw_mag;
                dw_x *= sc;
                dw_z *= sc;
            }
            if (ptr_ok(vtable) && (fabsf(dw_x) > 1e-6f || fabsf(dw_z) > 1e-6f)) {
                uintptr_t fn_inertia = sr_rd_ptr(vtable, OFF_MOTION_VT_INERTIA);
                uintptr_t fn_ang = sr_rd_ptr(vtable, OFF_MOTION_VT_APPLY_ANG);
                if (ptr_ok(fn_inertia) && ptr_ok(fn_ang)) {
                    __attribute__((aligned(16))) float mat[16];
                    __attribute__((aligned(16))) float imp[4];
                    hk_get_inertia_fn get_inertia = (hk_get_inertia_fn)fn_inertia;
                    hk_apply_imp_fn apply_ang = (hk_apply_imp_fn)fn_ang;
                    get_inertia((void *)motion, mat);
                    imp[0] = dw_x * mat[0] + dw_z * mat[8];
                    imp[1] = dw_x * mat[1] + dw_z * mat[9];
                    imp[2] = dw_x * mat[2] + dw_z * mat[10];
                    imp[3] = 0.0f;
                    if (isfinite(imp[0]) && isfinite(imp[1]) && isfinite(imp[2])) {
                        apply_ang((void *)motion, imp);
                        snap->float_righting = damp_w;
                    }
                }
            }
        }
    }

    if (out_ay) *out_ay = a_net;
    if (out_clear) *out_clear = clear;
}
