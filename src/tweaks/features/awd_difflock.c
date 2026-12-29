#include "../tweaks_internal.h"

void real_awd_step(const TruckFrameSnapshot *snap, float *out_dw, int *out_mode)
{
    float abs_thr, steer_in, max_abs_w = 0.0f;
    size_t i, n_driven = 0, cnt_type1 = 0, cnt_type2 = 0, total_type2 = 0;
    int is_parttime = 0, have_all_x = 0;
    float all_min_x = 0.0f, all_max_x = 0.0f;
    float tr_max_dw = 0.0f;
    int32_t diff_type;

    void *w_motion[32];
    hk_apply_imp_fn w_apply[32];
    float w_u[32][3];
    float w_I[32];
    float w_omega[32];
    float w_mud[32];
    float w_proj_x[32];
    int32_t w_tq[32];
    unsigned char grp[32];
    float ref_pos[3] = { 0.0f, 0.0f, 0.0f }, ref_fwd[3] = { 0.0f, 0.0f, 0.0f };
    int have_ref = 0;

    float I_F = 0.0f, Iw_F = 0.0f, mud_F = 0.0f;
    float I_R = 0.0f, Iw_R = 0.0f, mud_R = 0.0f;
    size_t n_F = 0, n_R = 0;
    float w_F, w_R, J_F = 0.0f, dw_F, dw_R;
    float pt_w_hi = 0.0f;

    if (out_dw) *out_dw = 0.0f;
    if (out_mode) *out_mode = 0;
    if (!snap || snap->n_wheels < 2u) return;

    abs_thr = fabsf(snap->throttle);
    steer_in = sr_rd_f32(snap->action, OFF_ACT_STEER_IN);
    if (!isfinite(steer_in)) steer_in = 0.0f;

    if (snap->handbrake != 0 || (snap->flags & 1u) == 0u) return;

    diff_type = sr_rd_i32(snap->truck, OFF_TRUCK_DIFF_TYPE);
    if (g_on[G_DIFFLOCK] && snap->difflock != 0 &&
        ((diff_type == 0 && g_difflock_hard_stiff > 0.001f) ||
         (diff_type == 2 && g_difflock_auto_stiff > 0.001f && abs_thr >= 0.02f && snap->gear != 0 &&
          snap->brake <= 0.05f)))
        return;

    if (snap->awd == 0 && (abs_thr < 0.02f || snap->gear == 0 || snap->brake > 0.05f)) return;

    for (i = 0; i < snap->n_wheels; i++) {
        uintptr_t ent, w, body, motion, vtable, fn_inertia, fn_impulse, con;
        int32_t tq_type;
        const float *axle, *angvel;
        float mud, att_x, I_i, omega_i, u0, u1, u2, proj_x;
        __attribute__((aligned(16))) float mat[12];
        hk_get_inertia_fn get_inertia;

        ent = *(const uintptr_t *)(snap->wheels_beg + i * 8u);
        if (!ptr_ok(ent)) continue;
        w = sr_rd_ptr(ent, OFF_WMODEL_WHEEL);
        if (!ptr_ok(w)) continue;

        if (!have_ref) {
            uintptr_t cbody = sr_rd_ptr(w, OFF_WHEEL_CHASSIS_BODY);
            if (ptr_ok(cbody)) {
                const float *cp = twk_body_pos(cbody);
                const float *cf = (const float *)(cbody + OFF_BODY_XFORM_C0);
                if (isfinite(cp[0]) && isfinite(cp[1]) && isfinite(cp[2]) && isfinite(cf[0]) && isfinite(cf[1]) &&
                    isfinite(cf[2])) {
                    float flen2 = cf[0] * cf[0] + cf[1] * cf[1] + cf[2] * cf[2];
                    if (flen2 > 0.5f && flen2 < 1.5f) {
                        float inv_fl = 1.0f / sqrtf(flen2);
                        ref_pos[0] = cp[0];
                        ref_pos[1] = cp[1];
                        ref_pos[2] = cp[2];
                        ref_fwd[0] = cf[0] * inv_fl;
                        ref_fwd[1] = cf[1] * inv_fl;
                        ref_fwd[2] = cf[2] * inv_fl;
                        have_ref = 1;
                    }
                }
            }
        }

        tq_type = sr_rd_i32(w, OFF_WHEEL_TQ_TYPE);
        if (tq_type == 2) total_type2++;

        body = sr_rd_ptr(w, OFF_WHEEL_WHEEL_BODY);
        con = sr_rd_ptr(w, OFF_WHEEL_CONSTRAINT);
        if (!ptr_ok(body) || !ptr_ok(con)) continue;

        att_x = sr_rd_f32(con, OFF_CON_ATT);
        if (!isfinite(att_x)) att_x = 0.0f;

        proj_x = att_x;
        if (have_ref) {
            const float *wp = twk_body_pos(body);
            if (isfinite(wp[0]) && isfinite(wp[1]) && isfinite(wp[2])) {
                proj_x = (wp[0] - ref_pos[0]) * ref_fwd[0] + (wp[1] - ref_pos[1]) * ref_fwd[1] +
                         (wp[2] - ref_pos[2]) * ref_fwd[2];
            }
        }
        if (!have_all_x) {
            all_min_x = all_max_x = proj_x;
            have_all_x = 1;
        } else {
            if (proj_x < all_min_x) all_min_x = proj_x;
            if (proj_x > all_max_x) all_max_x = proj_x;
        }

        if (tq_type == 0 || (tq_type == 2 && snap->awd == 0)) continue;

        motion = body + OFF_BODY_MOTION;
        vtable = *(const uintptr_t *)motion;
        if (!ptr_ok(vtable)) continue;

        fn_inertia = sr_rd_ptr(vtable, OFF_MOTION_VT_INERTIA);
        fn_impulse = sr_rd_ptr(vtable, OFF_MOTION_VT_APPLY_ANG);
        if (!ptr_ok(fn_inertia) || !ptr_ok(fn_impulse)) continue;

        axle = (const float *)(w + OFF_WHEEL_AXLE);
        angvel = twk_body_angvel(body);
        mud = sr_rd_f32(w, OFF_WHEEL_MUD_DEPTH);
        if (!isfinite(axle[0]) || !isfinite(axle[1]) || !isfinite(axle[2])) continue;
        if (!isfinite(angvel[0]) || !isfinite(angvel[1]) || !isfinite(angvel[2])) continue;
        if (!isfinite(mud)) mud = 0.0f;

        get_inertia = (hk_get_inertia_fn)fn_inertia;
        get_inertia((void *)motion, mat);

        u0 = axle[0] * mat[0] + axle[1] * mat[4] + axle[2] * mat[8];
        u1 = axle[0] * mat[1] + axle[1] * mat[5] + axle[2] * mat[9];
        u2 = axle[0] * mat[2] + axle[1] * mat[6] + axle[2] * mat[10];
        I_i = axle[0] * u0 + axle[1] * u1 + axle[2] * u2;
        omega_i = angvel[0] * axle[0] + angvel[1] * axle[1] + angvel[2] * axle[2];

        if (!isfinite(I_i) || I_i <= 1e-3f || I_i >= 1e7f || !isfinite(omega_i)) continue;

        w_motion[n_driven] = (void *)motion;
        w_apply[n_driven] = (hk_apply_imp_fn)fn_impulse;
        w_u[n_driven][0] = u0;
        w_u[n_driven][1] = u1;
        w_u[n_driven][2] = u2;
        w_I[n_driven] = I_i;
        w_omega[n_driven] = omega_i;
        w_mud[n_driven] = mud;
        w_proj_x[n_driven] = proj_x;
        w_tq[n_driven] = tq_type;
        if (tq_type == 1)
            cnt_type1++;
        else if (tq_type == 2)
            cnt_type2++;
        if (fabsf(omega_i) > max_abs_w) max_abs_w = fabsf(omega_i);
        n_driven++;
    }

    if (n_driven < 2 || max_abs_w < 0.01f) return;

    is_parttime = (cnt_type2 > 0 && snap->awd != 0 && cnt_type1 > 0);
    if (is_parttime) {
        if (g_awd_parttime_stiff <= 0.001f) return;
        for (i = 0; i < n_driven; i++)
            grp[i] = (w_tq[i] == 2) ? 0 : 1;
    } else if (total_type2 == 0 && cnt_type1 >= 2 && have_all_x) {
        float min_x = w_proj_x[0], max_x = w_proj_x[0], mid_x;
        for (i = 1; i < n_driven; i++) {
            if (w_proj_x[i] < min_x) min_x = w_proj_x[i];
            if (w_proj_x[i] > max_x) max_x = w_proj_x[i];
        }
        if ((max_x - min_x) <= 0.5f) return;
        if (min_x > all_min_x + 0.5f || max_x < all_max_x - 0.5f) return;
        mid_x = 0.5f * (min_x + max_x);
        for (i = 0; i < n_driven; i++)
            grp[i] = (w_proj_x[i] > mid_x) ? 0 : 1;
    } else {
        return;
    }

    for (i = 0; i < n_driven; i++) {
        if (grp[i] == 0) {
            I_F += w_I[i];
            Iw_F += w_I[i] * w_omega[i];
            mud_F += w_mud[i];
            n_F++;
        } else {
            I_R += w_I[i];
            Iw_R += w_I[i] * w_omega[i];
            mud_R += w_mud[i];
            n_R++;
        }
    }
    if (n_F < 1 || n_R < 1 || I_F <= 1e-3f || I_R <= 1e-3f) return;

    w_F = Iw_F / I_F;
    w_R = Iw_R / I_R;

    if (is_parttime) {
        float avg_w = 0.5f * (fabsf(w_F) + fabsf(w_R));
        float avg_mud = (mud_F + mud_R) / (float)(n_F + n_R);
        float s_spd = twk_smoothstep(6.0f, 14.0f, avg_w);
        float w_dry = 1.0f - twk_smoothstep(0.04f, 0.14f, avg_mud);
        float k_rate, alpha, w_target;
        pt_w_hi = s_spd * w_dry;
        w_target = (Iw_F + Iw_R) / (I_F + I_R);
        k_rate = (90.0f - 60.0f * pt_w_hi) * g_awd_parttime_stiff;
        alpha = 1.0f - expf(-k_rate * snap->dt);
        if (alpha < 0.0f) alpha = 0.0f;
        if (alpha > 0.90f) alpha = 0.90f;
        J_F = alpha * I_F * (w_target - w_F);
    } else {
        float dir, I_eff, thr_c, ramp, avg_mud, abs_steer;
        int skip_torsen;
        if (abs_thr < 0.02f || snap->gear == 0 || snap->brake > 0.05f) return;
        dir = (snap->gear < 0) ? -1.0f : 1.0f;
        I_eff = (I_F * I_R) / (I_F + I_R);
        thr_c = (abs_thr > 1.0f) ? 1.0f : abs_thr;
        ramp = 0.35f + 0.65f * thr_c;
        avg_mud = (mud_F + mud_R) / (float)(n_F + n_R);
        abs_steer = fabsf(steer_in);

        skip_torsen = (avg_mud < 0.05f && abs_steer > 0.05f && (dir * (w_F - w_R)) > 0.0f &&
                       (dir * (w_F - w_R)) <= (fmaxf(dir * w_R, 0.0f) * 0.14f * abs_steer + 0.15f * abs_steer));

        if (g_awd_torsen_strength > 0.001f && !skip_torsen) {
            float alpha = 1.0f - expf(-55.0f * g_awd_torsen_strength * ramp * snap->dt);
            float j_t, j_lim;
            if (alpha < 0.0f) alpha = 0.0f;
            if (alpha > 0.75f) alpha = 0.75f;
            j_t = alpha * I_eff * (w_R - w_F);
            j_lim = I_eff * 18.0f * g_awd_torsen_bias * ramp * snap->dt;
            if (fabsf(j_t) > j_lim && j_lim > 1e-6f) {
                float rate_dem = 55.0f * g_awd_torsen_strength * fabsf(w_R - w_F);
                float rate_lim = 18.0f * g_awd_torsen_bias;
                float r = (rate_lim > 1e-6f && rate_dem > rate_lim) ? ((rate_dem - rate_lim) / rate_lim) : 0.0f;
                float fade = 0.35f + 0.65f / (1.0f + 0.5f * r);
                j_t = (j_t > 0.0f) ? (j_lim * fade) : (-j_lim * fade);
            }
            J_F += j_t;
        }
        if (fabsf(g_awd_fulltime_rear_bias - 0.50f) > 0.01f) {
            float diff_b = g_awd_fulltime_rear_bias - 0.50f;
            float w_donor = (diff_b > 0.0f) ? (dir * w_F) : (dir * w_R);
            float I_donor = (diff_b > 0.0f) ? I_F : I_R;
            if (w_donor > 0.5f) {
                float j_bias = -dir * I_eff * 2.5f * diff_b * 2.0f * thr_c * snap->dt;
                float j_max = 0.5f * I_donor * w_donor;
                if (j_bias > j_max) j_bias = j_max;
                if (j_bias < -j_max) j_bias = -j_max;
                J_F += j_bias;
            }
        }
    }

    dw_F = J_F / I_F;
    dw_R = -J_F / I_R;
    {
        float max_dw = fmaxf(fabsf(dw_F), fabsf(dw_R));
        float step_cap = is_parttime ? ((140.0f - 105.0f * pt_w_hi) * snap->dt) : 30.0f;
        if (step_cap < 0.08f) step_cap = 0.08f;
        if (step_cap > 30.0f) step_cap = 30.0f;
        if (max_dw > step_cap && max_dw > 1e-6f) {
            float sc = step_cap / max_dw;
            dw_F *= sc;
            dw_R *= sc;
        }
    }

    for (i = 0; i < n_driven; i++) {
        float dw = (grp[i] == 0) ? dw_F : dw_R;
        if (fabsf(dw) > 1e-4f) {
            __attribute__((aligned(16))) float imp[4];
            if (fabsf(dw) > tr_max_dw) tr_max_dw = fabsf(dw);
            imp[0] = dw * w_u[i][0];
            imp[1] = dw * w_u[i][1];
            imp[2] = dw * w_u[i][2];
            imp[3] = 0.0f;
            w_apply[i](w_motion[i], imp);
        }
    }
    if (out_dw) *out_dw = tr_max_dw;
    if (out_mode && tr_max_dw > 1e-4f) *out_mode = is_parttime ? 1 : 2;
}

void difflock_only_step(const TruckFrameSnapshot *snap, int32_t *out_diff_type, float *out_max_dw)
{
    float abs_thr, steer_in, max_abs_w = 0.0f, k_rate = 0.0f, max_alpha = 0.95f, dw_cap = 30.0f;
    float sum_I = 0.0f, sum_Iw = 0.0f, w_target, alpha;
    float tr_max_dw = 0.0f;
    size_t i, n_driven = 0, n_eng = 0;
    int32_t diff_type;

    void *w_motion[32];
    hk_apply_imp_fn w_apply[32];
    float w_u[32][3];
    float w_I[32];
    float w_omega[32];
    float w_mud[32];
    unsigned char eng[32];

    if (out_diff_type) *out_diff_type = -1;
    if (out_max_dw) *out_max_dw = 0.0f;
    if (!snap || snap->n_wheels < 2u) return;

    abs_thr = fabsf(snap->throttle);
    steer_in = sr_rd_f32(snap->action, OFF_ACT_STEER_IN);
    if (!isfinite(steer_in)) steer_in = 0.0f;

    if (snap->handbrake != 0 || (snap->flags & 1u) == 0u) return;

    diff_type = sr_rd_i32(snap->truck, OFF_TRUCK_DIFF_TYPE);
    if (diff_type == 0) {
        if (snap->difflock == 0 || g_difflock_hard_stiff <= 0.001f) return;
    } else if (diff_type == 2) {
        if (snap->difflock == 0 || abs_thr < 0.02f || snap->gear == 0 || snap->brake > 0.05f ||
            g_difflock_auto_stiff <= 0.001f)
            return;
    } else if (diff_type == 1) {
        if (g_difflock_lsd_strength <= 0.001f || abs_thr < 0.02f || snap->gear == 0 || snap->brake > 0.05f) return;
    } else {
        return;
    }

    for (i = 0; i < snap->n_wheels; i++) {
        uintptr_t ent, w, body, motion, vtable, fn_inertia, fn_impulse;
        int32_t tq_type;
        const float *axle, *angvel;
        float mud, I_i, omega_i, u0, u1, u2;
        __attribute__((aligned(16))) float mat[12];
        hk_get_inertia_fn get_inertia;

        ent = *(const uintptr_t *)(snap->wheels_beg + i * 8u);
        if (!ptr_ok(ent)) continue;
        w = sr_rd_ptr(ent, OFF_WMODEL_WHEEL);
        if (!ptr_ok(w)) continue;

        tq_type = sr_rd_i32(w, OFF_WHEEL_TQ_TYPE);
        if (tq_type == 0 || (tq_type == 2 && snap->awd == 0)) continue;

        body = sr_rd_ptr(w, OFF_WHEEL_WHEEL_BODY);
        if (!ptr_ok(body)) continue;

        motion = body + OFF_BODY_MOTION;
        vtable = *(const uintptr_t *)motion;
        if (!ptr_ok(vtable)) continue;

        fn_inertia = sr_rd_ptr(vtable, OFF_MOTION_VT_INERTIA);
        fn_impulse = sr_rd_ptr(vtable, OFF_MOTION_VT_APPLY_ANG);
        if (!ptr_ok(fn_inertia) || !ptr_ok(fn_impulse)) continue;

        axle = (const float *)(w + OFF_WHEEL_AXLE);
        angvel = twk_body_angvel(body);
        mud = sr_rd_f32(w, OFF_WHEEL_MUD_DEPTH);
        if (!isfinite(axle[0]) || !isfinite(axle[1]) || !isfinite(axle[2])) continue;
        if (!isfinite(angvel[0]) || !isfinite(angvel[1]) || !isfinite(angvel[2])) continue;
        if (!isfinite(mud)) mud = 0.0f;

        get_inertia = (hk_get_inertia_fn)fn_inertia;
        get_inertia((void *)motion, mat);

        u0 = axle[0] * mat[0] + axle[1] * mat[4] + axle[2] * mat[8];
        u1 = axle[0] * mat[1] + axle[1] * mat[5] + axle[2] * mat[9];
        u2 = axle[0] * mat[2] + axle[1] * mat[6] + axle[2] * mat[10];
        I_i = axle[0] * u0 + axle[1] * u1 + axle[2] * u2;
        omega_i = angvel[0] * axle[0] + angvel[1] * axle[1] + angvel[2] * axle[2];

        if (!isfinite(I_i) || I_i <= 1e-3f || I_i >= 1e7f || !isfinite(omega_i)) continue;

        w_motion[n_driven] = (void *)motion;
        w_apply[n_driven] = (hk_apply_imp_fn)fn_impulse;
        w_u[n_driven][0] = u0;
        w_u[n_driven][1] = u1;
        w_u[n_driven][2] = u2;
        w_I[n_driven] = I_i;
        w_omega[n_driven] = omega_i;
        w_mud[n_driven] = mud;
        if (fabsf(omega_i) > max_abs_w) max_abs_w = fabsf(omega_i);
        n_driven++;
    }

    if (n_driven < 2 || max_abs_w < 0.01f) return;

    if (diff_type == 0) {
        for (i = 0; i < n_driven; i++)
            eng[i] = 1;
        k_rate = 120.0f * g_difflock_hard_stiff;
    } else if (diff_type == 2) {
        float dir = (snap->gear < 0) ? -1.0f : 1.0f;
        float s_min = 1e30f, all_I = 0.0f, all_Is = 0.0f, s_avg, abs_steer, overrun_cap;
        for (i = 0; i < n_driven; i++) {
            float s_i = dir * w_omega[i];
            if (s_i < s_min) s_min = s_i;
            all_I += w_I[i];
            all_Is += w_I[i] * s_i;
        }
        s_avg = (all_I > 1e-3f) ? (all_Is / all_I) : 0.0f;
        abs_steer = fabsf(steer_in);
        overrun_cap = fmaxf(s_min, 0.0f) * (1.0f + g_difflock_auto_overrun * abs_steer) + 0.25f * abs_steer;
        for (i = 0; i < n_driven; i++) {
            float s_i = dir * w_omega[i];
            if (w_mud[i] < 0.05f && abs_steer > 0.05f && s_i > 0.0f && s_i > s_avg && s_i <= overrun_cap)
                eng[i] = 0;
            else
                eng[i] = 1;
        }
        k_rate = 100.0f * g_difflock_auto_stiff;
    } else {
        float thr_c = (abs_thr > 1.0f) ? 1.0f : abs_thr;
        float ramp = 0.35f + 0.65f * thr_c;
        for (i = 0; i < n_driven; i++)
            eng[i] = 1;
        k_rate = 35.0f * g_difflock_lsd_strength * ramp;
        max_alpha = 0.65f;
        dw_cap = 24.0f * g_difflock_lsd_slip_cap * ramp * snap->dt;
        if (dw_cap > 30.0f) dw_cap = 30.0f;
    }

    for (i = 0; i < n_driven; i++) {
        if (eng[i]) {
            sum_I += w_I[i];
            sum_Iw += w_I[i] * w_omega[i];
            n_eng++;
        }
    }
    if (n_eng < 2 || sum_I <= 1e-3f) return;

    w_target = sum_Iw / sum_I;
    alpha = 1.0f - expf(-k_rate * snap->dt);
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > max_alpha) alpha = max_alpha;

    if (diff_type == 1) {
        float J[32], pos_sum = 0.0f, neg_sum = 0.0f, lim, pos_scale, neg_scale;
        for (i = 0; i < n_driven; i++) {
            float j_val = w_I[i] * alpha * (w_target - w_omega[i]);
            float j_lim = w_I[i] * dw_cap;
            float abs_j = fabsf(j_val);
            if (abs_j > j_lim && j_lim > 1e-6f) {
                float rate_dem = 35.0f * g_difflock_lsd_strength * fabsf(w_target - w_omega[i]);
                float rate_lim = 24.0f * g_difflock_lsd_slip_cap;
                float r = (rate_lim > 1e-6f && rate_dem > rate_lim) ? ((rate_dem - rate_lim) / rate_lim) : 0.0f;
                float fade = g_difflock_lsd_slip_floor + (1.0f - g_difflock_lsd_slip_floor) / (1.0f + 0.5f * r);
                j_val = (j_val > 0.0f) ? (j_lim * fade) : (-j_lim * fade);
            }
            J[i] = j_val;
            if (j_val > 0.0f)
                pos_sum += j_val;
            else if (j_val < 0.0f)
                neg_sum += -j_val;
        }
        lim = (pos_sum < neg_sum) ? pos_sum : neg_sum;
        if (lim <= 1e-4f) return;
        pos_scale = lim / pos_sum;
        neg_scale = lim / neg_sum;
        for (i = 0; i < n_driven; i++) {
            float j_scaled = (J[i] > 0.0f) ? (J[i] * pos_scale) : (J[i] * neg_scale);
            float dw = j_scaled / w_I[i];
            if (dw < -30.0f) dw = -30.0f;
            if (dw > 30.0f) dw = 30.0f;
            if (fabsf(dw) > 1e-4f) {
                __attribute__((aligned(16))) float imp[4];
                if (fabsf(dw) > tr_max_dw) tr_max_dw = fabsf(dw);
                imp[0] = dw * w_u[i][0];
                imp[1] = dw * w_u[i][1];
                imp[2] = dw * w_u[i][2];
                imp[3] = 0.0f;
                w_apply[i](w_motion[i], imp);
            }
        }
    } else {
        float dw_arr[32];
        float max_dw = 0.0f;
        for (i = 0; i < n_driven; i++) {
            if (!eng[i]) {
                dw_arr[i] = 0.0f;
                continue;
            }
            dw_arr[i] = alpha * (w_target - w_omega[i]);
            if (fabsf(dw_arr[i]) > max_dw) max_dw = fabsf(dw_arr[i]);
        }
        if (max_dw > 30.0f) {
            float sc = 30.0f / max_dw;
            for (i = 0; i < n_driven; i++)
                dw_arr[i] *= sc;
        }
        for (i = 0; i < n_driven; i++) {
            float dw = dw_arr[i];
            if (!eng[i]) continue;
            if (fabsf(dw) > 1e-4f) {
                __attribute__((aligned(16))) float imp[4];
                if (fabsf(dw) > tr_max_dw) tr_max_dw = fabsf(dw);
                imp[0] = dw * w_u[i][0];
                imp[1] = dw * w_u[i][1];
                imp[2] = dw * w_u[i][2];
                imp[3] = 0.0f;
                w_apply[i](w_motion[i], imp);
            }
        }
    }
    if (out_diff_type && tr_max_dw > 1e-4f) *out_diff_type = diff_type;
    if (out_max_dw) *out_max_dw = tr_max_dw;
}
