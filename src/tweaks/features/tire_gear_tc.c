/*
 * tire_gear_tc.c — Tire-radius torque compensation, torque converter, and low-range gear cap
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Licensed under the GNU General Public License v3.0 (see LICENSE).
 * Attribution & Modification Notice (GPL-3.0 §5(a)):
 *   - The torque converter stall-multiplication model (TorqueConverter / twk_math_tc_ratio)
 *     and low-range wheel speed limiting (LowRangeCap / WheelCap) draw design inspiration
 *     from Next Gen Gameplay by andizla
 *     (https://github.com/andizla/snowrunner-dashboard, GPL-3.0-only).
 *   - Independently re-implemented and modified in SR_Engine inside gear_params_hook with
 *     throttle/load buildup shaping, wheel-spin fade, reverse scaling, and multi-Hz support.
 */
#include "../tweaks_internal.h"

static uintptr_t truck_main_body_safe(uintptr_t truck)
{
    uintptr_t ch, mb;
    if (!ptr_ok(truck)) return 0u;
    ch = twk_truck_chassis(truck);
    if (!ptr_ok(ch)) return 0u;
    mb = twk_chassis_main_body(ch);
    return ptr_ok(mb) ? mb : 0u;
}

void trace_record_gear_params(uintptr_t truck, int gear_idx, float tire_k, float low_mult, float tc_ratio, float tc_sr,
                              float eff_max_w)
{
    ULONGLONG now = phys_now_ms();
    uintptr_t mb = truck_main_body_safe(truck);
    TruckContext *ctx = twk_truck_ctx_acquire(truck, 0u, mb, now, 1);
    if (!ctx) return;
    spin_lock_acquire(&ctx->lock);
    ctx->trace.gear_idx = gear_idx;
    ctx->trace.tire_k = tire_k;
    ctx->trace.low_mult = low_mult;
    ctx->trace.tc_ratio = tc_ratio;
    ctx->trace.tc_sr = tc_sr;
    ctx->trace.eff_max_w = eff_max_w;
    ctx->trace.gear_ms = now;
    ctx->trace.last_ms = now;
    spin_lock_release(&ctx->lock);
    twk_truck_ctx_release(ctx);
}

void trace_record_steer(uintptr_t body, float steer_s)
{
    ULONGLONG now;
    TruckContext *ctx;
    if (!body) return;
    now = phys_now_ms();
    ctx = twk_truck_ctx_acquire_by_body(body, now);
    if (!ctx) return;
    spin_lock_acquire(&ctx->lock);
    ctx->trace.steer_s = steer_s;
    ctx->trace.steer_ms = now;
    spin_lock_release(&ctx->lock);
    twk_truck_ctx_release(ctx);
}

void trace_record_artic(uintptr_t truck, float artic_s)
{
    ULONGLONG now;
    TruckContext *ctx;
    if (!truck) return;
    now = phys_now_ms();
    ctx = twk_truck_ctx_acquire(truck, 0u, 0u, now, 0);
    if (!ctx) return;
    spin_lock_acquire(&ctx->lock);
    ctx->trace.artic_s = artic_s;
    ctx->trace.artic_ms = now;
    spin_lock_release(&ctx->lock);
    twk_truck_ctx_release(ctx);
}

void trace_record_slip(uintptr_t truck, float slip_mu, float slip_s)
{
    ULONGLONG now;
    TruckContext *ctx;
    if (!truck) return;
    now = phys_now_ms();
    ctx = twk_truck_ctx_acquire(truck, 0u, 0u, now, 0);
    if (!ctx) return;
    spin_lock_acquire(&ctx->lock);
    if (!(ctx->trace.slip_ms != 0ULL && now >= ctx->trace.slip_ms && (now - ctx->trace.slip_ms) <= 260ULL &&
          ctx->trace.slip_s < slip_s)) {
        ctx->trace.slip_mu = slip_mu;
        ctx->trace.slip_s = slip_s;
        ctx->trace.slip_ms = now;
    }
    spin_lock_release(&ctx->lock);
    twk_truck_ctx_release(ctx);
}

static int std_str_eq_safe(const unsigned char *s1, const unsigned char *s2)
{
    uint64_t l1, c1, l2, c2;
    const char *p1, *p2;
    size_t i;
    if (!ptr_ok((uintptr_t)s1) || !ptr_ok((uintptr_t)s2)) return 0;
    l1 = *(const uint64_t *)(s1 + 0x10);
    c1 = *(const uint64_t *)(s1 + 0x18);
    l2 = *(const uint64_t *)(s2 + 0x10);
    c2 = *(const uint64_t *)(s2 + 0x18);
    if (l1 != l2 || l1 > 128u || c1 < l1 || c2 < l2) return 0;
    if (l1 == 0u) return 1;
    p1 = (c1 >= 16u) ? (const char *)(*(const uintptr_t *)s1) : (const char *)s1;
    p2 = (c2 >= 16u) ? (const char *)(*(const uintptr_t *)s2) : (const char *)s2;
    if (!ptr_ok((uintptr_t)p1) || !ptr_ok((uintptr_t)p2)) return 0;
    for (i = 0; i < (size_t)l1; i++) {
        if (p1[i] != p2[i]) return 0;
    }
    return 1;
}

static float find_stock_wheel_radius(const unsigned char *t, size_t vec_off, size_t def_off, float def_scale)
{
    uintptr_t v_beg, v_end;
    size_t count, i;
    const unsigned char *def_e = t + def_off;
    float p1 = 0.0f, p2 = 1000.0f, p3 = 1000.0f;

    v_beg = *(const uintptr_t *)(t + vec_off);
    v_end = *(const uintptr_t *)(t + vec_off + 8u);
    if (!ptr_ok(v_beg) || v_end <= v_beg || v_end > 0x00007FFFFFFFFFFFULL) return 0.0f;
    if (((v_end - v_beg) % 0x90u) != 0) return 0.0f;
    count = (size_t)((v_end - v_beg) / 0x90u);
    if (count == 0 || count > 512) return 0.0f;

    for (i = 0; i < count; i++) {
        const unsigned char *e = (const unsigned char *)(v_beg + i * 0x90u);
        float r = *(const float *)(e + 0x68u);
        float sc = *(const float *)(e + 0x70u);
        int eq_rim, eq_type, eq_sc;
        if (!isfinite(r) || r < 0.15f || r > 3.0f) continue;
        eq_rim = std_str_eq_safe(e + 0x00u, def_e + 0x00u);
        eq_type = std_str_eq_safe(e + 0x20u, def_e + 0x20u);
        eq_sc = (def_scale > 0.05f && isfinite(sc) && fabsf(sc - def_scale) < 1e-3f);
        if (eq_rim && eq_type && eq_sc) {
            p1 = r;
            break;
        }
        if (eq_rim && eq_type && r < p2) p2 = r;
        if (eq_type && r < p3) p3 = r;
    }

    if (p1 >= 0.15f) return p1;
    if (p2 < 100.0f) return p2;
    if (p3 < 100.0f) return p3;
    return 0.0f;
}

static float compute_tire_radius_k_uncached(const unsigned char *t)
{
    float def_scale, r_def1, r_def2, r_eq1, r_eq2, r_cur = 0.0f, r_base = 0.0f, k;
    float w_rad[32], w_tq[32];
    int32_t w_tqt[32];
    size_t n_w = 0, i;
    float sum_tq = 0.0f, sum_w_tq = 0.0f, sum_drv_r = 0.0f, sum_all_r = 0.0f;
    size_t n_drv = 0;

    if (!ptr_ok((uintptr_t)t)) return 1.0f;
    def_scale = *(const float *)(t + 0xC58);
    if (!isfinite(def_scale)) def_scale = 0.0f;

    r_def1 = find_stock_wheel_radius(t, 0xA38u, 0xAC8u, def_scale);
    r_def2 = find_stock_wheel_radius(t, 0xA50u, 0xBE8u, def_scale);
    r_eq1 = *(const float *)(t + 0xBC0);
    r_eq2 = *(const float *)(t + 0xCE0);

    {
        uintptr_t beg_addr = *(const uintptr_t *)(t + OFF_TRUCK_WHEELS_BEG);
        uintptr_t end_addr = *(const uintptr_t *)(t + OFF_TRUCK_WHEELS_END);
        if (ptr_ok(beg_addr) && ptr_ok(end_addr) && end_addr > beg_addr && ((end_addr - beg_addr) & 7u) == 0u) {
            size_t n_total = (size_t)((end_addr - beg_addr) >> 3);
            if (n_total >= 1 && n_total <= 32) {
                for (i = 0; i < n_total; i++) {
                    uintptr_t ent = *(const uintptr_t *)(beg_addr + i * 8u);
                    uintptr_t w;
                    float R_i, tq_i;
                    int32_t tqt_i;
                    if (!ptr_ok(ent)) continue;
                    w = *(const uintptr_t *)(ent + OFF_WMODEL_WHEEL);
                    if (!ptr_ok(w)) continue;
                    R_i = *(const float *)(w + OFF_WHEEL_RADIUS_EFF);
                    if (!isfinite(R_i) || R_i < 0.15f || R_i > 3.0f) R_i = *(const float *)(w + OFF_WHEEL_RADIUS);
                    if (!isfinite(R_i) || R_i < 0.15f || R_i > 3.0f) continue;
                    tq_i = *(const float *)(w + OFF_WHEEL_TORQUE);
                    if (!isfinite(tq_i) || tq_i < 0.0f) tq_i = 0.0f;
                    tqt_i = *(const int32_t *)(w + OFF_WHEEL_TQ_TYPE);
                    w_rad[n_w] = R_i;
                    w_tq[n_w] = tq_i;
                    w_tqt[n_w] = tqt_i;
                    sum_tq += tq_i;
                    sum_w_tq += tq_i * R_i;
                    sum_all_r += R_i;
                    if (tqt_i != 0) {
                        sum_drv_r += R_i;
                        n_drv++;
                    }
                    n_w++;
                }
            }
        }
    }

    if (sum_tq > 0.01f) {
        r_cur = sum_w_tq / sum_tq;
    } else if (n_drv > 0) {
        r_cur = sum_drv_r / (float)n_drv;
    } else if (n_w > 0) {
        r_cur = sum_all_r / (float)n_w;
    } else if (isfinite(r_eq2) && r_eq2 >= 0.15f && r_eq2 <= 3.0f) {
        r_cur = r_eq2;
    } else if (isfinite(r_eq1) && r_eq1 >= 0.15f && r_eq1 <= 3.0f) {
        r_cur = r_eq1;
    } else {
        return 1.0f;
    }

    if (r_def1 >= 0.15f && r_def2 >= 0.15f) {
        if (fabsf(r_def1 - r_def2) >= 0.005f && n_w > 0 && isfinite(r_eq1) && r_eq1 >= 0.15f && r_eq1 <= 3.0f &&
            isfinite(r_eq2) && r_eq2 >= 0.15f && r_eq2 <= 3.0f) {
            float sum_wt = 0.0f, sum_w_def = 0.0f;
            int use_tq = (sum_tq > 0.01f);
            int use_drv = (!use_tq && n_drv > 0);
            for (i = 0; i < n_w; i++) {
                float wt = use_tq ? w_tq[i] : (use_drv ? (w_tqt[i] != 0 ? 1.0f : 0.0f) : 1.0f);
                float r_def_i;
                if (wt <= 0.0f) continue;
                r_def_i = (fabsf(w_rad[i] - r_eq1) <= fabsf(w_rad[i] - r_eq2)) ? r_def1 : r_def2;
                sum_wt += wt;
                sum_w_def += wt * r_def_i;
            }
            r_base = (sum_wt > 1e-4f) ? (sum_w_def / sum_wt) : r_def2;
        } else {
            r_base = r_def2;
        }
    } else if (r_def2 >= 0.15f) {
        r_base = r_def2;
    } else if (r_def1 >= 0.15f) {
        r_base = r_def1;
    } else {
        float r_min = 1000.0f;
        size_t vo;
        for (vo = 0; vo < 2; vo++) {
            size_t vec_off = (vo == 0) ? 0xA38u : 0xA50u;
            uintptr_t v_beg = *(const uintptr_t *)(t + vec_off);
            uintptr_t v_end = *(const uintptr_t *)(t + vec_off + 8u);
            size_t count;
            if (!ptr_ok(v_beg) || v_end <= v_beg || v_end > 0x00007FFFFFFFFFFFULL) continue;
            if (((v_end - v_beg) % 0x90u) != 0) continue;
            count = (size_t)((v_end - v_beg) / 0x90u);
            if (count == 0 || count > 512) continue;
            for (i = 0; i < count; i++) {
                float r = *(const float *)(v_beg + i * 0x90u + 0x68u);
                if (isfinite(r) && r >= 0.15f && r <= 3.0f && r < r_min) r_min = r;
            }
        }
        if (r_min >= 100.0f) return 1.0f;
        r_base = r_min;
    }

    if (!isfinite(r_base) || r_base < 0.15f) return 1.0f;
    k = r_cur / r_base;
    if (!isfinite(k) || k <= 1.001f) return 1.0f;
    if (k > g_tire_max_ratio) k = g_tire_max_ratio;
    return k;
}

static int get_tire_k_cached(uintptr_t truck, float *out_k, float *out_mult_tq, float *out_inv_c, float *out_inv_t)
{
    const unsigned char *t = (const unsigned char *)truck;
    float def_scale, r_eq1, r_eq2, w0_rad = 0.0f;
    uintptr_t a38_beg, a38_end, a50_beg, a50_end, w_beg, w_end;
    ULONGLONG now_ms;
    float k = 1.0f, mult_tq = 1.0f, inv_c = 1.0f, inv_t = 1.0f;
    TruckContext *ctx;

    if (!g_on[G_TIRE_RADIUS] || !ptr_ok(truck)) {
        if (out_k) *out_k = 1.0f;
        if (out_mult_tq) *out_mult_tq = 1.0f;
        if (out_inv_c) *out_inv_c = 1.0f;
        if (out_inv_t) *out_inv_t = 1.0f;
        return 0;
    }

    def_scale = *(const float *)(t + 0xC58);
    if (!isfinite(def_scale)) def_scale = 0.0f;
    r_eq1 = *(const float *)(t + 0xBC0);
    if (!isfinite(r_eq1)) r_eq1 = -9999.0f;
    r_eq2 = *(const float *)(t + 0xCE0);
    if (!isfinite(r_eq2)) r_eq2 = -9999.0f;
    a38_beg = *(const uintptr_t *)(t + 0xA38);
    a38_end = *(const uintptr_t *)(t + 0xA40);
    a50_beg = *(const uintptr_t *)(t + 0xA50);
    a50_end = *(const uintptr_t *)(t + 0xA58);
    w_beg = *(const uintptr_t *)(t + OFF_TRUCK_WHEELS_BEG);
    w_end = *(const uintptr_t *)(t + OFF_TRUCK_WHEELS_END);
    if (ptr_ok(w_beg) && ptr_ok(w_end) && w_end > w_beg && ((w_end - w_beg) & 7u) == 0u) {
        uintptr_t ent0 = *(const uintptr_t *)w_beg;
        if (ptr_ok(ent0)) {
            uintptr_t w0 = *(const uintptr_t *)(ent0 + OFF_WMODEL_WHEEL);
            if (ptr_ok(w0)) {
                float r0 = *(const float *)(w0 + OFF_WHEEL_RADIUS_EFF);
                if (!isfinite(r0) || r0 < 0.15f || r0 > 3.0f) r0 = *(const float *)(w0 + OFF_WHEEL_RADIUS);
                if (isfinite(r0)) w0_rad = r0;
            }
        }
    }

    now_ms = phys_now_ms();
    ctx = twk_truck_ctx_acquire(truck, 0u, 0u, now_ms, 1);
    if (ctx) {
        int hit = 0;
        spin_lock_acquire(&ctx->lock);
        if (ctx->tire_k.valid && ctx->tire_k.def_scale == def_scale && ctx->tire_k.r_eq1 == r_eq1 &&
            ctx->tire_k.r_eq2 == r_eq2 && ctx->tire_k.a38_beg == a38_beg && ctx->tire_k.a38_end == a38_end &&
            ctx->tire_k.a50_beg == a50_beg && ctx->tire_k.a50_end == a50_end && ctx->tire_k.w_beg == w_beg &&
            ctx->tire_k.w_end == w_end && ctx->tire_k.w0_rad == w0_rad && now_ms >= ctx->tire_k.check_ms &&
            (now_ms - ctx->tire_k.check_ms) < 1000ULL) {
            k = ctx->tire_k.k;
            mult_tq = ctx->tire_k.mult_tq;
            inv_c = ctx->tire_k.inv_c;
            inv_t = ctx->tire_k.inv_t;
            hit = 1;
        }
        spin_lock_release(&ctx->lock);
        if (hit) {
            twk_truck_ctx_release(ctx);
            if (out_k) *out_k = k;
            if (out_mult_tq) *out_mult_tq = mult_tq;
            if (out_inv_c) *out_inv_c = inv_c;
            if (out_inv_t) *out_inv_t = inv_t;
            return 1;
        }
    }

    k = compute_tire_radius_k_uncached(t);
    if (k > 1.001f) {
        if (g_tire_torque_comp > 0.0f) {
            mult_tq = (g_tire_torque_comp == 1.0f) ? k : powf(k, g_tire_torque_comp);
        }
        if (g_tire_curve_comp > 0.0f) {
            inv_c = (g_tire_curve_comp == 1.0f) ? (1.0f / k) : powf(k, -g_tire_curve_comp);
        }
        if (g_tire_topspd_comp > 0.0f) {
            inv_t = (g_tire_topspd_comp == 1.0f) ? (1.0f / k) : powf(k, -g_tire_topspd_comp);
        }
    } else {
        k = 1.0f;
    }

    if (ctx) {
        spin_lock_acquire(&ctx->lock);
        ctx->tire_k.def_scale = def_scale;
        ctx->tire_k.a38_beg = a38_beg;
        ctx->tire_k.a38_end = a38_end;
        ctx->tire_k.a50_beg = a50_beg;
        ctx->tire_k.a50_end = a50_end;
        ctx->tire_k.w_beg = w_beg;
        ctx->tire_k.w_end = w_end;
        ctx->tire_k.r_eq1 = r_eq1;
        ctx->tire_k.r_eq2 = r_eq2;
        ctx->tire_k.w0_rad = w0_rad;
        ctx->tire_k.k = k;
        ctx->tire_k.mult_tq = mult_tq;
        ctx->tire_k.inv_c = inv_c;
        ctx->tire_k.inv_t = inv_t;
        ctx->tire_k.check_ms = now_ms;
        ctx->tire_k.valid = 1;
        spin_lock_release(&ctx->lock);
        twk_truck_ctx_release(ctx);
    }

    if (out_k) *out_k = k;
    if (out_mult_tq) *out_mult_tq = mult_tq;
    if (out_inv_c) *out_inv_c = inv_c;
    if (out_inv_t) *out_inv_t = inv_t;
    return 1;
}

static float shift_upshift_mult_hook_impl(void *truck)
{
    float k = 1.0f, inv_t = 1.0f;
    if (!g_on[G_TIRE_RADIUS] || g_tire_topspd_comp <= 0.0f || !ptr_ok((uintptr_t)truck)) return 1.05f;
    if (*(const unsigned char *)((const unsigned char *)truck + OFF_TRUCK_IS_REMOTE) != 0u) return 1.05f;
    if (!get_tire_k_cached((uintptr_t)truck, &k, NULL, NULL, &inv_t) || k <= 1.001f) return 1.05f;
    if (!isfinite(inv_t) || inv_t <= 0.05f) return 1.05f;
    return 1.05f * inv_t;
}

TWK_HOOK_WRAP(float, shift_upshift_mult_hook, (void *truck), (truck))

unsigned char get_tire_comp_gear_params(void *truck, int gear_idx, float *out_torque, float *out_min_w,
                                        float *out_opt_w, float *out_max_w, float *out_upshift_v, float *out_tire_k)
{
    unsigned char ok;
    const unsigned char *t;
    if (out_tire_k) *out_tire_k = 1.0f;
    if (!g_orig_gear_params) return 0;
    ok = g_orig_gear_params(truck, gear_idx, out_torque, out_min_w, out_opt_w, out_max_w, out_upshift_v);
    if (!ok || !ptr_ok((uintptr_t)truck)) return ok;

    t = (const unsigned char *)truck;
    if (t[OFF_TRUCK_IS_REMOTE] != 0u) return ok;
    if (g_on[G_TIRE_RADIUS]) {
        float k = 1.0f, mult_tq = 1.0f, inv_c = 1.0f, inv_t = 1.0f;
        if (get_tire_k_cached((uintptr_t)truck, &k, &mult_tq, &inv_c, &inv_t) && k > 1.001f) {
            if (out_tire_k) *out_tire_k = k;
            if (out_torque && g_tire_torque_comp > 0.0f) {
                *out_torque *= mult_tq;
            }
            if (g_tire_curve_comp > 0.0f) {
                if (out_opt_w) *out_opt_w *= inv_c;
                if (out_min_w && *out_min_w > 0.0f) *out_min_w *= inv_c;
            }
            if (g_tire_topspd_comp > 0.0f) {
                if (out_max_w && *out_max_w > 0.0f) {
                    float m = (*out_max_w) * inv_t;
                    float floor_m = (out_opt_w ? (*out_opt_w + 0.5f) : 0.5f);
                    if (m < floor_m) m = floor_m;
                    *out_max_w = m;
                }
                if (out_upshift_v) *out_upshift_v *= inv_t;
            }
        }
    }
    return ok;
}

static unsigned char gear_params_hook_impl(void *truck, int gear_idx, float *out_torque, float *out_min_w,
                                           float *out_opt_w, float *out_max_w, float *out_upshift_v)
{
    unsigned char ok;
    const unsigned char *t;
    float tr_tire_k = 1.0f, tr_low_mult = 1.0f, tr_tc_ratio = 1.0f, tr_tc_sr = 1.0f;

    ok = get_tire_comp_gear_params(truck, gear_idx, out_torque, out_min_w, out_opt_w, out_max_w, out_upshift_v,
                                   &tr_tire_k);
    if (!ok || !ptr_ok((uintptr_t)truck)) return ok;

    t = (const unsigned char *)truck;
    if (t[OFF_TRUCK_IS_REMOTE] != 0u) return ok;

    if (g_on[G_LOW_GEAR_TORQUE] && out_torque && gear_idx == 1) {
        uintptr_t ta = twk_truck_action((uintptr_t)truck);
        if (ptr_ok(ta)) {
            int32_t cur_gear = twk_act_gear(ta);
            unsigned char is_auto = sr_rd_u8(ta, OFF_ACT_IS_AUTO);
            float low_mult = sr_rd_f32(ta, OFF_ACT_LOW_MULT);
            if (cur_gear == gear_idx && is_auto == 0 && isfinite(low_mult) && low_mult > 0.0f && low_mult < 0.999f) {
                float lmult;
                if (low_mult < 0.05f) low_mult = 0.05f;
                lmult = (g_low_gear_exp == 1.0f) ? (1.0f / low_mult) : powf(1.0f / low_mult, g_low_gear_exp);
                if (lmult > g_low_gear_max) lmult = g_low_gear_max;
                if (lmult < 1.0f) lmult = 1.0f;
                *out_torque *= lmult;
                tr_low_mult = lmult;
            }
        }
    }

    if (g_on[G_TORQUE_CONV] && (sr_rd_u32((uintptr_t)truck, OFF_TRUCK_FLAGS) & 1u) != 0u && out_torque && out_max_w &&
        *out_max_w > 0.5f) {
        uintptr_t ta = twk_truck_action((uintptr_t)truck);
        if (ptr_ok(ta)) {
            int32_t cur_gear = twk_act_gear(ta);
            unsigned char is_auto = sr_rd_u8(ta, OFF_ACT_IS_AUTO);
            unsigned char awd = sr_rd_u8(ta, OFF_ACT_AWD);
            if (cur_gear == gear_idx && ((is_auto != 0 && gear_idx >= 1) || gear_idx < 0)) {
                uintptr_t beg_addr = sr_rd_ptr((uintptr_t)truck, OFF_TRUCK_WHEELS_BEG);
                uintptr_t end_addr = sr_rd_ptr((uintptr_t)truck, OFF_TRUCK_WHEELS_END);
                if (ptr_ok(beg_addr) && ptr_ok(end_addr) && end_addr > beg_addr && ((end_addr - beg_addr) & 7u) == 0u) {
                    size_t n_total = (size_t)((end_addr - beg_addr) >> 3);
                    if (n_total >= 1 && n_total <= 32) {
                        float sum_w = 0.0f, sum_vrim = 0.0f, v_h = 0.0f;
                        int have_vh = 0;
                        size_t n_drv = 0, i;
                        float dir = (gear_idx < 0) ? -1.0f : 1.0f;
                        for (i = 0; i < n_total; i++) {
                            uintptr_t ent = *(const uintptr_t *)(beg_addr + i * 8u);
                            uintptr_t w, body;
                            int32_t tq_type;
                            const float *axle, *angvel;
                            float omega_i, radius;
                            if (!ptr_ok(ent)) continue;
                            w = sr_rd_ptr(ent, OFF_WMODEL_WHEEL);
                            if (!ptr_ok(w)) continue;
                            if (!have_vh) {
                                uintptr_t cbody = sr_rd_ptr(w, OFF_WHEEL_CHASSIS_BODY);
                                if (ptr_ok(cbody)) {
                                    const float *lv = twk_body_linvel(cbody);
                                    if (isfinite(lv[0]) && isfinite(lv[1]) && isfinite(lv[2])) {
                                        float vh = sqrtf(lv[0] * lv[0] + lv[1] * lv[1] + lv[2] * lv[2]);
                                        if (isfinite(vh) && vh < 100.0f) {
                                            v_h = vh;
                                            have_vh = 1;
                                        }
                                    }
                                }
                            }
                            tq_type = sr_rd_i32(w, OFF_WHEEL_TQ_TYPE);
                            if (tq_type == 0 || (tq_type == 2 && awd == 0)) continue;
                            body = sr_rd_ptr(w, OFF_WHEEL_WHEEL_BODY);
                            if (!ptr_ok(body)) continue;
                            axle = (const float *)(w + OFF_WHEEL_AXLE);
                            angvel = twk_body_angvel(body);
                            if (!isfinite(axle[0]) || !isfinite(axle[1]) || !isfinite(axle[2])) continue;
                            if (!isfinite(angvel[0]) || !isfinite(angvel[1]) || !isfinite(angvel[2])) continue;
                            omega_i = (angvel[0] * axle[0] + angvel[1] * axle[1] + angvel[2] * axle[2]) * dir;
                            if (isfinite(omega_i)) {
                                if (omega_i < 0.0f) omega_i = 0.0f;
                                radius = sr_rd_f32(w, OFF_WHEEL_RADIUS);
                                if (!isfinite(radius) || radius < 0.15f || radius > 3.0f) radius = 0.55f;
                                sum_w += omega_i;
                                sum_vrim += omega_i * radius;
                                n_drv++;
                            }
                        }
                        if (n_drv > 0) {
                            float w_mean = sum_w / (float)n_drv;
                            float lock_w = (*out_max_w) * g_tc_lock_speed;
                            float sr = (lock_w > 0.1f) ? (w_mean / lock_w) : 1.0f;
                            if (sr < 0.0f) sr = 0.0f;
                            if (sr > 1.0f) sr = 1.0f;
                            if (sr < g_tc_coupling) {
                                ULONGLONG now_ms = phys_now_ms();
                                float thr = fabsf(twk_tctx_get_throttle((uintptr_t)truck, now_ms));
                                float thr_s = thr / 0.7f;
                                float load_t = twk_tctx_get_tc_load((uintptr_t)truck, now_ms);
                                float buildup = twk_smoothstep(0.08f, 0.65f, load_t);
                                float stall_eff =
                                    (gear_idx < 0) ? (1.0f + (g_tc_stall_ratio - 1.0f) * 0.35f) : g_tc_stall_ratio;
                                float v_rim_mean = sum_vrim / (float)n_drv;
                                float slip_v = v_rim_mean - v_h;
                                float spin_fade = 1.0f - twk_smoothstep(0.5f, 2.0f, slip_v);
                                float tc_ratio = twk_math_tc_ratio(sr, stall_eff, g_tc_coupling, g_tc_lock_speed);
                                float eff_ratio;
                                if (thr_s < 0.0f) thr_s = 0.0f;
                                if (thr_s > 1.0f) thr_s = 1.0f;
                                eff_ratio = 1.0f + (tc_ratio - 1.0f) * thr_s * buildup * spin_fade;
                                if (eff_ratio > 1.001f) {
                                    *out_torque *= eff_ratio;
                                    tr_tc_ratio = eff_ratio;
                                    tr_tc_sr = sr;
                                }
                                if ((gear_idx == 1 || gear_idx < 0) && thr > 0.05f && out_min_w && *out_min_w > 0.0f)
                                    *out_min_w *= (sr / g_tc_coupling);
                            }
                        }
                    }
                }
            }
        }
    }
    if (trace_active() && out_max_w && isfinite(*out_max_w)) {
        uintptr_t ta_tr = twk_truck_action((uintptr_t)truck);
        if (!ptr_ok(ta_tr) || twk_act_gear(ta_tr) == gear_idx) {
            trace_record_gear_params((uintptr_t)truck, gear_idx, tr_tire_k, tr_low_mult, tr_tc_ratio, tr_tc_sr,
                                     *out_max_w);
        }
    }

    if (g_on[G_LOW_RANGE_CAP] && (sr_rd_u32((uintptr_t)truck, OFF_TRUCK_FLAGS) & 1u) != 0u && out_max_w &&
        isfinite(*out_max_w) && *out_max_w > 0.5f) {
        uintptr_t ta = twk_truck_action((uintptr_t)truck);
        if (ptr_ok(ta)) {
            int32_t cur_gear = twk_act_gear(ta);
            unsigned char is_auto = sr_rd_u8(ta, OFF_ACT_IS_AUTO);
            unsigned char handbrake = sr_rd_u8(ta, OFF_ACT_HANDBRAKE);
            if (cur_gear == gear_idx && ((gear_idx == 1 && is_auto == 0) || gear_idx < 0) && handbrake == 0) {
                float thr_raw = 0.0f, brk = 0.0f;
                twk_tctx_get_throttle_brake((uintptr_t)truck, phys_now_ms(), &thr_raw, &brk);
                if (fabsf(thr_raw) > 0.05f && brk < 0.05f) {
                    float low_mult = 1.0f;
                    float raw_max_w = *out_max_w;
                    float gear_max_w, w_cap_base, w_lplus, w_cap_hi, need_game_max, new_out_max;
                    if (gear_idx == 1 && is_auto == 0) {
                        float lm = sr_rd_f32(ta, OFF_ACT_LOW_MULT);
                        if (isfinite(lm) && lm > 0.0f && lm <= 1.0f) low_mult = (lm < 0.05f) ? 0.05f : lm;
                    }
                    gear_max_w = (gear_idx == 1 && is_auto == 0) ? (raw_max_w * low_mult) : raw_max_w;
                    if (gear_max_w < 0.5f) gear_max_w = 0.5f;
                    w_cap_base = g_wheel_cap * gear_max_w;
                    if (gear_idx == 1 && is_auto == 0 && low_mult < 0.999f)
                        w_lplus = raw_max_w * g_wheel_cap;
                    else if (gear_idx < 0)
                        w_lplus = gear_max_w * g_wheel_cap * 1.4f;
                    else
                        w_lplus = w_cap_base;
                    w_cap_hi = w_cap_base + g_low_range_slip * ((w_lplus > w_cap_base) ? (w_lplus - w_cap_base) : 0.0f);
                    need_game_max = w_cap_hi + 2.5f;
                    new_out_max = need_game_max / low_mult;
                    if (isfinite(new_out_max) && new_out_max > *out_max_w) {
                        if (new_out_max > 200.0f) new_out_max = 200.0f;
                        *out_max_w = new_out_max;
                    }
                }
            }
        }
    }
    return ok;
}

TWK_HOOK_WRAP(unsigned char, gear_params_hook,
              (void *truck, int gear_idx, float *out_torque, float *out_min_w, float *out_opt_w, float *out_max_w,
               float *out_upshift_v),
              (truck, gear_idx, out_torque, out_min_w, out_opt_w, out_max_w, out_upshift_v))

void tc_load_step(TruckContext *ctx, const TruckFrameSnapshot *snap)
{
    int under_load = 0;
    ULONGLONG now_ms;

    if (!ctx || !snap) return;
    now_ms = snap->now_ms ? snap->now_ms : phys_now_ms();

    if (((snap->flags & 1u) != 0u) && ((snap->is_auto != 0 && snap->gear >= 1) || snap->gear < 0) &&
        snap->handbrake == 0 && snap->brake < 0.05f && fabsf(snap->throttle) > 0.15f && snap->n_wheels >= 1u) {
        float sum_w = 0.0f;
        size_t n_drv = 0, idx;
        float dir = (snap->gear < 0) ? -1.0f : 1.0f;
        for (idx = 0; idx < snap->n_wheels; idx++) {
            uintptr_t ent = *(const uintptr_t *)(snap->wheels_beg + idx * 8u);
            uintptr_t w, body;
            int32_t tq_type;
            const float *axle, *angvel;
            float omega_i;
            if (!ptr_ok(ent)) continue;
            w = sr_rd_ptr(ent, OFF_WMODEL_WHEEL);
            if (!ptr_ok(w)) continue;
            tq_type = sr_rd_i32(w, OFF_WHEEL_TQ_TYPE);
            if (tq_type == 0 || (tq_type == 2 && snap->awd == 0)) continue;
            body = sr_rd_ptr(w, OFF_WHEEL_WHEEL_BODY);
            if (!ptr_ok(body)) continue;
            axle = (const float *)(w + OFF_WHEEL_AXLE);
            angvel = twk_body_angvel(body);
            if (!isfinite(axle[0]) || !isfinite(axle[1]) || !isfinite(axle[2])) continue;
            if (!isfinite(angvel[0]) || !isfinite(angvel[1]) || !isfinite(angvel[2])) continue;
            omega_i = (angvel[0] * axle[0] + angvel[1] * axle[1] + angvel[2] * axle[2]) * dir;
            if (isfinite(omega_i)) {
                if (omega_i < 0.0f) omega_i = 0.0f;
                sum_w += omega_i;
                n_drv++;
            }
        }
        if (n_drv > 0) {
            float eff_max_w = 0.0f;
            float tmp_tq = 0.0f, tmp_min = 0.0f, tmp_opt = 0.0f, tmp_max = 0.0f, tmp_up = 0.0f;
            if (get_tire_comp_gear_params((void *)snap->truck, snap->gear, &tmp_tq, &tmp_min, &tmp_opt, &tmp_max,
                                          &tmp_up, NULL) &&
                isfinite(tmp_max) && tmp_max > 0.5f) {
                eff_max_w = tmp_max;
            }
            if (eff_max_w > 0.5f) {
                float w_mean = sum_w / (float)n_drv;
                float lock_w = eff_max_w * g_tc_lock_speed;
                float sr = (lock_w > 0.1f) ? (w_mean / lock_w) : 1.0f;
                if (sr < g_tc_coupling) under_load = 1;
            }
        }
    }

    spin_lock_acquire(&ctx->lock);
    if (ctx->tc_load.last_ms == 0ULL) {
        if (!under_load) {
            spin_lock_release(&ctx->lock);
            return;
        }
        ctx->tc_load.load_t = 0.0f;
    } else if (now_ms < ctx->tc_load.last_ms || (now_ms - ctx->tc_load.last_ms) > 5000ULL) {
        ctx->tc_load.load_t = 0.0f;
    }
    ctx->tc_load.last_ms = now_ms;
    if (under_load) {
        ctx->tc_load.load_t += snap->dt;
        if (ctx->tc_load.load_t > 1.2f) ctx->tc_load.load_t = 1.2f;
    } else {
        ctx->tc_load.load_t -= snap->dt * 3.0f;
        if (ctx->tc_load.load_t < 0.0f) ctx->tc_load.load_t = 0.0f;
    }
    spin_lock_release(&ctx->lock);
}
