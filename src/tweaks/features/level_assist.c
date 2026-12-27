/*
 * level_assist.c — Terrain-following chassis leveling & skyhook roll/pitch damping
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Licensed under the GNU General Public License v3.0 (see LICENSE).
 * Attribution & Modification Notice (GPL-3.0 §5(a)):
 *   Part of SR_Engine's suspension & ride-control suite inspired by Next Gen Gameplay
 *   by andizla (https://github.com/andizla/snowrunner-dashboard, GPL-3.0-only); extended
 *   in SR_Engine with multi-point raycast terrain leveling and rate-invariant skyhook control.
 */
#include "../tweaks_internal.h"

static int norm3_safe(float v[3])
{
    float l2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    float inv;
    if (!(isfinite(l2) && l2 > 1e-6f)) return 0;
    inv = 1.0f / sqrtf(l2);
    v[0] *= inv;
    v[1] *= inv;
    v[2] *= inv;
    return 1;
}

void susp_level_skyhook_step(TruckContext *ctx, const TruckFrameSnapshot *snap, const uintptr_t *bodies,
                             const unsigned char *body_grounded, const float *front_u_max, const float *front_v_max,
                             int body_cnt, int veh_grounded, int level_on, int sky_on, int tflow_on, int diag_on,
                             int is_trailer, int is_player, int32_t gear, float dt, float throttle, float brake,
                             ULONGLONG now_ms, SuspTraceInfo *tr, SuspAvWrite av_writes[8], int *out_av_write_cnt,
                             float *io_roll_w, float *io_pitch_w, float *io_yaw_w)
{
    int bi;
    float lvl_n_target[3] = { 0.0f, 1.0f, 0.0f };
    float lvl_w_flat = 0.0f, lvl_trans_w = 0.0f;
    int lvl_has_target = 0;
    int av_write_cnt = 0;

    if (level_on && ctx && body_cnt > 0 && veh_grounded) {
        uintptr_t first_b = bodies[0];
        uintptr_t last_b = bodies[body_cnt - 1];
        if (ptr_ok(first_b) && ptr_ok(last_b)) {
            int any_tilted = 0;
            int need_ray = 0;
            TwkLevelState *ls = &ctx->level;
            float p_mid[3], p_fwd[3], p_rear[3];

            for (bi = 0; bi < body_cnt; bi++) {
                uintptr_t b = bodies[bi];
                const float *c0, *c1;
                if (!ptr_ok(b)) continue;
                c0 = (const float *)(b + OFF_BODY_XFORM_C0);
                c1 = (const float *)(b + OFF_BODY_XFORM_C1);
                if (!isfinite(c0[0]) || !isfinite(c0[1]) || !isfinite(c0[2]) || !isfinite(c1[0]) || !isfinite(c1[1]) ||
                    !isfinite(c1[2]))
                    continue;
                {
                    float lat_s = c0[2] * c1[0] - c0[0] * c1[2];
                    if (absf_s(lat_s) > 0.05f || absf_s(c0[1]) > 0.08f) {
                        any_tilted = 1;
                        break;
                    }
                }
            }

            if (ls->last_step_ms == 0 || now_ms < ls->last_step_ms || (now_ms - ls->last_step_ms) > 500ULL) {
                ls->slope_mem = 0.0f;
                ls->has_mid = 0;
                ls->has_fwd = 0;
                ls->has_rear = 0;
                ls->has_smooth = 0;
            }
            ls->last_step_ms = now_ms;
            need_ray = (!ls->has_smooth) || ((now_ms >= ls->last_ray_ms) && ((now_ms - ls->last_ray_ms) >= 16ULL) &&
                                             (any_tilted || ls->slope_mem > 0.02f || ls->n_smooth[1] < 0.996f));

            if (need_ray) {
                const float *pos0 = (const float *)(first_b + OFF_BODY_POS);
                const float *c0_0 = (const float *)(first_b + OFF_BODY_XFORM_C0);
                if (isfinite(pos0[0]) && isfinite(pos0[1]) && isfinite(pos0[2]) && isfinite(c0_0[0]) &&
                    isfinite(c0_0[2])) {
                    float hx0 = c0_0[0], hz0 = c0_0[2];
                    float hlen0 = sqrtf(hx0 * hx0 + hz0 * hz0);
                    float rn_mid[3] = { 0.0f, 1.0f, 0.0f };
                    float rn_fwd[3] = { 0.0f, 1.0f, 0.0f };
                    float rn_rear[3] = { 0.0f, 1.0f, 0.0f };
                    int rh_mid = 0, rh_fwd = 0, rh_rear = 0;
                    void **pm;
                    void *world = NULL;

                    if (hlen0 > 1e-4f) {
                        hx0 /= hlen0;
                        hz0 /= hlen0;
                    } else {
                        hx0 = 1.0f;
                        hz0 = 0.0f;
                    }
                    {
                        float pitch0 = isfinite(c0_0[1]) ? clampf_s(c0_0[1], -0.6f, 0.6f) : 0.0f;
                        if (body_cnt >= 2) {
                            const float *posL = (const float *)(last_b + OFF_BODY_POS);
                            const float *c0_L = (const float *)(last_b + OFF_BODY_XFORM_C0);
                            float hxL = isfinite(c0_L[0]) ? c0_L[0] : hx0;
                            float hzL = isfinite(c0_L[2]) ? c0_L[2] : hz0;
                            float hlenL = sqrtf(hxL * hxL + hzL * hzL);
                            float pitchL = isfinite(c0_L[1]) ? clampf_s(c0_L[1], -0.6f, 0.6f) : pitch0;
                            if (hlenL > 1e-4f) {
                                hxL /= hlenL;
                                hzL /= hlenL;
                            } else {
                                hxL = hx0;
                                hzL = hz0;
                            }
                            if (isfinite(posL[0]) && isfinite(posL[1]) && isfinite(posL[2])) {
                                p_mid[0] = 0.5f * (pos0[0] + posL[0]);
                                p_mid[1] = 0.5f * (pos0[1] + posL[1]);
                                p_mid[2] = 0.5f * (pos0[2] + posL[2]);
                                p_fwd[0] = pos0[0] + 1.5f * hx0;
                                p_fwd[1] = pos0[1] + 1.5f * pitch0;
                                p_fwd[2] = pos0[2] + 1.5f * hz0;
                                p_rear[0] = posL[0] - 1.5f * hxL;
                                p_rear[1] = posL[1] - 1.5f * pitchL;
                                p_rear[2] = posL[2] - 1.5f * hzL;
                            } else {
                                p_mid[0] = pos0[0];
                                p_mid[1] = pos0[1];
                                p_mid[2] = pos0[2];
                                p_fwd[0] = pos0[0] + 2.6f * hx0;
                                p_fwd[1] = pos0[1] + 2.6f * pitch0;
                                p_fwd[2] = pos0[2] + 2.6f * hz0;
                                p_rear[0] = pos0[0] - 2.6f * hx0;
                                p_rear[1] = pos0[1] - 2.6f * pitch0;
                                p_rear[2] = pos0[2] - 2.6f * hz0;
                            }
                        } else {
                            p_mid[0] = pos0[0];
                            p_mid[1] = pos0[1];
                            p_mid[2] = pos0[2];
                            p_fwd[0] = pos0[0] + 2.6f * hx0;
                            p_fwd[1] = pos0[1] + 2.6f * pitch0;
                            p_fwd[2] = pos0[2] + 2.6f * hz0;
                            p_rear[0] = pos0[0] - 2.6f * hx0;
                            p_rear[1] = pos0[1] - 2.6f * pitch0;
                            p_rear[2] = pos0[2] - 2.6f * hz0;
                        }
                    }

                    pm = g_get_phys_mgr_fn();
                    if (ptr_ok((uintptr_t)pm) && ptr_ok((uintptr_t)*pm)) {
                        world = *(void **)((unsigned char *)(*pm) + 0x20);
                    }
                    if (ptr_ok((uintptr_t)world)) {
                        rh_mid = cast_static_ground_down(world, p_mid, 0.8f, 3.5f, rn_mid);
                        rh_fwd = cast_static_ground_down(world, p_fwd, 0.8f, 3.5f, rn_fwd);
                        rh_rear = cast_static_ground_down(world, p_rear, 0.8f, 3.5f, rn_rear);
                    }
                    ls->last_step_ms = now_ms;
                    ls->last_ray_ms = now_ms;
                    if (rh_mid) {
                        ls->n_mid[0] = rn_mid[0];
                        ls->n_mid[1] = rn_mid[1];
                        ls->n_mid[2] = rn_mid[2];
                        ls->has_mid = 1;
                    } else {
                        ls->has_mid = 0;
                    }
                    if (rh_fwd) {
                        ls->n_fwd[0] = rn_fwd[0];
                        ls->n_fwd[1] = rn_fwd[1];
                        ls->n_fwd[2] = rn_fwd[2];
                        ls->has_fwd = 1;
                    } else {
                        ls->has_fwd = 0;
                    }
                    if (rh_rear) {
                        ls->n_rear[0] = rn_rear[0];
                        ls->n_rear[1] = rn_rear[1];
                        ls->n_rear[2] = rn_rear[2];
                        ls->has_rear = 1;
                    } else {
                        ls->has_rear = 0;
                    }
                }
            }

            if (ls->has_mid || ls->has_fwd || ls->has_rear) {
                const float *lv0 = (const float *)(first_b + OFF_BODY_LINVEL);
                const float *c0_0 = (const float *)(first_b + OFF_BODY_XFORM_C0);
                float v_fwd = (isfinite(lv0[0]) && isfinite(lv0[1]) && isfinite(lv0[2]) && isfinite(c0_0[0]) &&
                               isfinite(c0_0[1]) && isfinite(c0_0[2]))
                                  ? (lv0[0] * c0_0[0] + lv0[1] * c0_0[1] + lv0[2] * c0_0[2])
                                  : 0.0f;
                int forward = (v_fwd >= -0.3f);
                const float *n_local = ls->has_mid ? ls->n_mid : (ls->has_fwd ? ls->n_fwd : ls->n_rear);
                const float *n_ahead =
                    forward ? (ls->has_fwd ? ls->n_fwd : n_local) : (ls->has_rear ? ls->n_rear : n_local);
                const float *n_trail =
                    forward ? (ls->has_rear ? ls->n_rear : n_local) : (ls->has_fwd ? ls->n_fwd : n_local);
                float raw_n[3];
                float ny_local = n_local[1];
                float ny_ahead = n_ahead[1];
                float ny_trail = n_trail[1];
                float ny_eff, slope_ny, sig1, sig2, slope_sig, grad;
                float fwd_move_w = level_smoothstep(absf_s(v_fwd), .08f, .8f);

                if (ny_ahead > ny_local + 0.04f && fwd_move_w > 0.001f) {
                    float w_ah = 0.70f * fwd_move_w;
                    float w_lo = 1.0f - w_ah;
                    raw_n[0] = w_ah * n_ahead[0] + w_lo * n_local[0];
                    raw_n[1] = w_ah * n_ahead[1] + w_lo * n_local[1];
                    raw_n[2] = w_ah * n_ahead[2] + w_lo * n_local[2];
                } else {
                    raw_n[0] = n_local[0];
                    raw_n[1] = n_local[1];
                    raw_n[2] = n_local[2];
                }
                if (norm3_safe(raw_n)) {
                    if (!ls->has_smooth) {
                        ls->n_smooth[0] = raw_n[0];
                        ls->n_smooth[1] = raw_n[1];
                        ls->n_smooth[2] = raw_n[2];
                        ls->has_smooth = 1;
                    } else {
                        float an = clampf_s(dt / (0.06f + dt), 0.001f, 1.0f);
                        ls->n_smooth[0] += an * (raw_n[0] - ls->n_smooth[0]);
                        ls->n_smooth[1] += an * (raw_n[1] - ls->n_smooth[1]);
                        ls->n_smooth[2] += an * (raw_n[2] - ls->n_smooth[2]);
                        if (!norm3_safe(ls->n_smooth)) {
                            ls->n_smooth[0] = raw_n[0];
                            ls->n_smooth[1] = raw_n[1];
                            ls->n_smooth[2] = raw_n[2];
                        }
                    }
                    lvl_n_target[0] = ls->n_smooth[0];
                    lvl_n_target[1] = ls->n_smooth[1];
                    lvl_n_target[2] = ls->n_smooth[2];
                    lvl_has_target = 1;
                }

                {
                    float w_mix = 0.75f * fwd_move_w;
                    float ny_mix = w_mix * ny_ahead + (1.0f - w_mix) * ny_local;
                    ny_eff = (ny_local > ny_mix) ? ny_local : ny_mix;
                }
                lvl_w_flat = level_smoothstep(ny_eff, .70f, .94f);

                ls->slope_mem *= expf(-dt / 2.5f);
                slope_ny = (ny_local < ny_trail) ? ny_local : ny_trail;
                sig1 = level_smoothstep(0.955f - slope_ny, 0.015f, 0.085f);
                sig2 = isfinite(c0_0[1]) ? level_smoothstep(absf_s(c0_0[1]), 0.18f, 0.34f) : 0.0f;
                slope_sig = (sig1 > sig2) ? sig1 : sig2;
                if (slope_sig > ls->slope_mem) {
                    ls->slope_mem += (slope_sig - ls->slope_mem) * clampf_s(dt / (0.12f + dt), 0.001f, 1.0f);
                }
                grad = level_smoothstep(ny_ahead - ny_trail, 0.015f, 0.08f);
                {
                    float local_flat_w = level_smoothstep(ny_local, 0.95f, 0.985f);
                    float grad_g = grad * fwd_move_w;
                    float mem_g = ls->slope_mem * local_flat_w;
                    lvl_trans_w = ((grad_g > mem_g) ? grad_g : mem_g) * lvl_w_flat;
                }
            }
        }
    }

    if ((sky_on || level_on || (tflow_on && g_tflow_nose_lift > 0.0f && !is_trailer && is_player && gear > 0)) &&
        body_cnt > 0) {
        int handbrake_on = snap->handbrake != 0u;
        for (bi = 0; bi < body_cnt; bi++) {
            uintptr_t b = bodies[bi];
            const float *c0, *c1, *c2, *av;
            float wr, w_pitch, wy, ar, ap, dw_r, dw_p, add_w_lvl, lvl_dir, delta_r, delta_p;
            float wr_after_sky;
            float add_w_dive = 0.0f, px_d = 0.0f, py_d = 0.0f, pz_d = 0.0f;
            int do_sky = (sky_on && body_grounded[bi]);
            int do_air_sky = (sky_on && !body_grounded[bi]);
            int do_lvl = (level_on && !handbrake_on && body_grounded[bi] && lvl_has_target && lvl_w_flat > 0.001f);
            int rally = tr && (tr->rally_mask & (1u << bi));
            float land = rally ? 1 - snap->float_righting : 1;
            if (tr && land < 1) tr->rally.water_shared++;
            float reserve_roll = 0;
            int do_dive =
                (bi == 0 && gear > 0 && !is_trailer && is_player && tflow_on && g_tflow_nose_lift > 0.0f &&
                 !handbrake_on && body_grounded[bi] && throttle > .02f && brake < 0.05f && front_u_max[bi] > 0.34f);
            if (!ptr_ok(b) || (!do_sky && !do_air_sky && !do_lvl && !do_dive)) continue;
            if ((do_lvl || do_dive) && !(*(const float *)(b + OFF_BODY_INV_MASS) > 0.0f)) {
                do_lvl = 0;
                do_dive = 0;
                if (!do_sky) continue;
            }
            c0 = (const float *)(b + OFF_BODY_XFORM_C0);
            c1 = (const float *)(b + OFF_BODY_XFORM_C1);
            c2 = (const float *)(b + OFF_BODY_XFORM_C2);
            av = (const float *)(b + OFF_BODY_ANGVEL);
            if (!isfinite(av[0]) || !isfinite(av[1]) || !isfinite(av[2]) || !isfinite(c0[0]) || !isfinite(c0[1]) ||
                !isfinite(c0[2]) || !isfinite(c1[0]) || !isfinite(c1[1]) || !isfinite(c1[2]) || !isfinite(c2[0]) ||
                !isfinite(c2[1]) || !isfinite(c2[2]))
                continue;

            wr = av[0] * c0[0] + av[1] * c0[1] + av[2] * c0[2];
            w_pitch = av[0] * c2[0] + av[1] * c2[1] + av[2] * c2[2];
            wy = av[0] * c1[0] + av[1] * c1[1] + av[2] * c1[2];
            ar = absf_s(wr);
            ap = absf_s(w_pitch);
            dw_r = 0.0f;
            dw_p = 0.0f;
            add_w_lvl = 0.0f;
            lvl_dir = 1.0f;

            if (do_sky) {
                float w_spd = 1.0f;
                float lat_tilt_sin, abs_tilt, roll_dc1y, t_tw, tilt_w, asym_r;
                float w_tip_low, w_roll_eff, w_pitch_eff;
                if (g_skyhook_min_kmh > 0.01f) {
                    const float *lv = (const float *)(b + OFF_BODY_LINVEL);
                    float v2 = lv[0] * lv[0] + lv[1] * lv[1] + lv[2] * lv[2];
                    float b_spd = (isfinite(v2) && v2 >= 0.0f && v2 < 10000.0f) ? sqrtf(v2) : 0.0f;
                    float v_lo = g_skyhook_min_kmh / 3.6f;
                    float v_hi = (g_skyhook_min_kmh + 20.0f) / 3.6f;
                    float t_spd = clampf_s((b_spd - v_lo) / (v_hi - v_lo), 0.0f, 1.0f);
                    w_spd = t_spd * t_spd * (3.0f - 2.0f * t_spd);
                }

                lat_tilt_sin = c0[2] * c1[0] - c0[0] * c1[2];
                abs_tilt = absf_s(lat_tilt_sin);
                roll_dc1y = wr * lat_tilt_sin;
                t_tw = clampf_s((abs_tilt - 0.04f) / 0.14f, 0.0f, 1.0f);
                tilt_w = t_tw * t_tw * (3.0f - 2.0f * t_tw);
                if (roll_dc1y < 0.0f) {
                    asym_r = 1.0f + 0.50f * tilt_w;
                } else if (roll_dc1y > 0.0f) {
                    asym_r = 1.0f - level_smoothstep(abs_tilt, 0.08f, 0.35f);
                } else {
                    asym_r = 1.0f;
                }
                w_tip_low = 0.0f;
                if (roll_dc1y < 0.0f && abs_tilt > 0.17f) {
                    float t_tip = clampf_s((abs_tilt - 0.17f) / 0.25f, 0.0f, 1.0f);
                    w_tip_low = t_tip * t_tip * (3.0f - 2.0f * t_tip);
                }
                w_roll_eff = ((w_spd > w_tip_low) ? w_spd : w_tip_low) * level_smoothstep(c1[1], 0.20f, 0.70f);
                w_pitch_eff = w_spd;
                if (rally) {
                    /* On the ground leave normal motion to the suspension. A flat-road
                     * target gives LevelAssist sole control of the rescue roll. */
                    w_roll_eff *= level_smoothstep(ar, .65f, 1.5f);
                    w_pitch_eff *= level_smoothstep(ap, .85f, 1.65f);
                }

                if (w_roll_eff > 0.001f && g_skyhook_roll > 0.0f && ar > 0.06f) {
                    float t_r = clampf_s((ar - 0.06f) / 0.14f, 0.0f, 1.0f);
                    float sr = t_r * t_r * (3.0f - 2.0f * t_r) * w_roll_eff;
                    dw_r = wr * (1.0f - expf(-g_skyhook_roll * asym_r * sr * dt));
                }
                if (w_pitch_eff > 0.001f && g_skyhook_pitch > 0.0f && ap > 0.06f) {
                    float tp = clampf_s((ap - 0.06f) / 0.14f, 0.0f, 1.0f);
                    float sp = tp * tp * (3.0f - 2.0f * tp) * w_pitch_eff;
                    dw_p = w_pitch * (1.0f - expf(-g_skyhook_pitch * sp * dt));
                }
            } else if (do_air_sky && c1[1] >= 0.15f) {
                if (g_skyhook_roll > 0.0f && ar > 1.50f) {
                    float sr_air = level_smoothstep(ar, 1.50f, 2.80f);
                    dw_r = wr * (1.0f - expf(-g_skyhook_roll * 0.45f * sr_air * dt));
                }
                if (g_skyhook_pitch > 0.0f && ap > 1.50f) {
                    float sp_air = level_smoothstep(ap, 1.50f, 2.80f);
                    dw_p = w_pitch * (1.0f - expf(-g_skyhook_pitch * 0.45f * sp_air * dt));
                }
            }

            if (rally) {
                dw_r = -rally_remaining(-dw_r * land, tr->rally_roll[bi]);
                dw_p = -rally_remaining(-dw_p * land, tr->rally_pitch[bi]);
                if (do_lvl) {
                    reserve_roll = dw_r;
                    dw_r = 0;
                }
            }
            wr_after_sky = wr - dw_r;
            {
                int sky_had_dw_r = (dw_r != 0.0f);
                float sky_orig_dw_r = dw_r;

                if (do_lvl) {
                    const float *lv_lvl = (const float *)(b + OFF_BODY_LINVEL);
                    float lv2 = lv_lvl[0] * lv_lvl[0] + lv_lvl[2] * lv_lvl[2];
                    float b_spd_lvl = (isfinite(lv2) && lv2 >= 0.0f && lv2 < 10000.0f) ? sqrtf(lv2) : 0.0f;
                    float rx = c0[1] * c1[2] - c0[2] * c1[1];
                    float ry = c0[2] * c1[0] - c0[0] * c1[2];
                    float rz = c0[0] * c1[1] - c0[1] * c1[0];
                    float s_roll = rx * lvl_n_target[0] + ry * lvl_n_target[1] + rz * lvl_n_target[2];
                    float c_roll = c1[0] * lvl_n_target[0] + c1[1] * lvl_n_target[1] + c1[2] * lvl_n_target[2];
                    float theta = atan2f(s_roll, c_roll);
                    float abs_th = absf_s(theta);
                    float dead_rad = g_level_deadzone_deg * 0.0174532925f;
                    float w_in = level_smoothstep(abs_th, dead_rad, dead_rad + 0.14f);
                    float w_out = 1.0f - level_smoothstep(abs_th, 0.87266f, 1.18682f);
                    float err_eff = (abs_th > dead_rad) ? (abs_th - dead_rad) * w_in * w_out : 0.0f;
                    float w_act = level_smoothstep(b_spd_lvl, .03f, .55f);
                    lvl_dir = (theta >= 0.0f) ? 1.0f : -1.0f;
                    if (rally) {
                        float outward = fmaxf(0, -wr * lvl_dir);
                        w_act *=
                            land * (.65f + .35f * level_smoothstep(abs_th + .18f * outward, dead_rad, dead_rad + .14f));
                        /* At crawling speed or past the LevelAssist angle limit there is no
                         * rescue request. Retain fast outward roll damping, never fight recovery. */
                        if ((err_eff <= .0005f || w_act <= .001f) && wr * lvl_dir < 0) dw_r = reserve_roll;
                    }
                    if (err_eff > 0.0005f && w_act > 0.001f) {
                        float eff_gain =
                            g_level_strength * lvl_w_flat * w_act * (1.0f + g_level_slope_boost * lvl_trans_w);
                        float w_toward = wr_after_sky * lvl_dir;
                        float max_rate = 1.15f + 0.45f * lvl_trans_w;
                        float target_w = clampf_s(eff_gain * err_eff, 0.0f, max_rate);
                        if (w_toward < target_w) {
                            float need = target_w - w_toward;
                            float raw_accel = eff_gain * (1.5f * err_eff + (w_toward < 0.0f ? -w_toward * 1.2f : 0.0f));
                            float max_a = g_level_max_accel * (1.0f + 0.5f * lvl_trans_w);
                            if (raw_accel > max_a) raw_accel = max_a;
                            add_w_lvl = (raw_accel * dt < need) ? (raw_accel * dt) : need;
                            if (add_w_lvl > 0.0f && wr * lvl_dir > 0.0f && dw_r != 0.0f) {
                                dw_r = 0.0f;
                                w_toward = wr * lvl_dir;
                                if (w_toward < target_w) {
                                    need = target_w - w_toward;
                                    raw_accel = eff_gain * (1.5f * err_eff);
                                    if (raw_accel > max_a) raw_accel = max_a;
                                    add_w_lvl = (raw_accel * dt < need) ? (raw_accel * dt) : need;
                                } else {
                                    add_w_lvl = 0.0f;
                                }
                            }
                            if (rally) {
                                float request = add_w_lvl;
                                add_w_lvl = rally_remaining(request, tr->rally_roll[bi] * lvl_dir);
                                if (add_w_lvl < request) tr->rally.level_shared++;
                            }
                            if (tr && bi == 0 && sky_had_dw_r && add_w_lvl > 1e-6f &&
                                ((sky_orig_dw_r * lvl_dir > 0.0f) || (-sky_orig_dw_r * lvl_dir < 0.0f))) {
                                tr->sky_lvl_conflict = 1;
                            }
                            if (tr && (g_trace_log || g_offroad_prof) && add_w_lvl > 1e-6f) {
                                float th_deg = abs_th * 57.2957795f;
                                if (raw_accel > tr->lvl_a) tr->lvl_a = raw_accel;
                                if (th_deg > tr->lvl_th) tr->lvl_th = th_deg;
                                if (lvl_trans_w > tr->lvl_tr) tr->lvl_tr = lvl_trans_w;
                                if (bi == 0) tr->lvl_dw += absf_s(add_w_lvl);
                                tr->lvl_hit = 1;
                            }
                        }
                    }
                }

                if (do_dive && c1[1] >= 0.70f && c0[1] < 0.26f) {
                    const float *lv_d = (const float *)(b + OFF_BODY_LINVEL);
                    float v_fwd_b = (isfinite(lv_d[0]) && isfinite(lv_d[1]) && isfinite(lv_d[2]))
                                        ? (lv_d[0] * c0[0] + lv_d[1] * c0[1] + lv_d[2] * c0[2])
                                        : 0.0f;
                    if (isfinite(v_fwd_b) && v_fwd_b > .15f) {
                        px_d = c0[1] * c1[2] - c0[2] * c1[1];
                        py_d = c0[2] * c1[0] - c0[0] * c1[2];
                        pz_d = c0[0] * c1[1] - c0[1] * c1[0];
                        {
                            float w_nose = av[0] * px_d + av[1] * py_d + av[2] * pz_d;
                            if (isfinite(w_nose) && w_nose < 0.35f) {
                                float w_u = level_smoothstep(front_u_max[bi], .34f, .70f);
                                float w_spd = level_smoothstep(v_fwd_b, .15f, 1.2f);
                                float w_v = level_smoothstep(front_v_max[bi], 0.15f, 1.20f);
                                float w_hi_fade = 1.0f - level_smoothstep(v_fwd_b, 5.5f, 8.5f);
                                float w_dive = w_u * w_spd * (0.45f + 0.55f * w_v) * w_hi_fade;
                                add_w_dive = g_tflow_nose_lift * w_dive * dt;
                                if (rally) add_w_dive = rally_remaining(add_w_dive * land, tr->rally_pitch[bi] - dw_p);
                                if (w_nose + add_w_dive > 0.35f) add_w_dive = 0.35f - w_nose;
                                if (add_w_dive < 0.0f) add_w_dive = 0.0f;
                            }
                        }
                    }
                }

                delta_r = -dw_r + add_w_lvl * lvl_dir;
                delta_p = -dw_p;
            }
            if (delta_r != 0.0f || delta_p != 0.0f || add_w_dive > 1e-6f) {
                if (tr && (g_trace_log || g_offroad_prof) && (dw_r != 0.0f || dw_p != 0.0f)) {
                    float sr_r = absf_s(dw_r) / dt;
                    float sr_p = absf_s(dw_p) / dt;
                    if (sr_r > tr->sky_r) tr->sky_r = sr_r;
                    if (sr_p > tr->sky_p) tr->sky_p = sr_p;
                    if (bi == 0) tr->sky_dw += absf_s(dw_r) + absf_s(dw_p);
                    if (sr_r > 0.05f || sr_p > 0.05f) tr->sky_hit = 1;
                }
                if (av_write_cnt < 8) {
                    av_writes[av_write_cnt].b = b;
                    av_writes[av_write_cnt].dive = add_w_dive;
                    av_writes[av_write_cnt].av[0] = av[0] + delta_r * c0[0] + delta_p * c2[0] + add_w_dive * px_d;
                    av_writes[av_write_cnt].av[1] = av[1] + delta_r * c0[1] + delta_p * c2[1] + add_w_dive * py_d;
                    av_writes[av_write_cnt].av[2] = av[2] + delta_r * c0[2] + delta_p * c2[2] + add_w_dive * pz_d;
                    av_writes[av_write_cnt].av[3] = 0.0f;
                    av_write_cnt++;
                }
            }
            if (diag_on && bi == 0) {
                *io_roll_w = wr + delta_r;
                *io_pitch_w = w_pitch + delta_p;
                *io_yaw_w = wy;
            }
        }
    }
    *out_av_write_cnt = av_write_cnt;
}
