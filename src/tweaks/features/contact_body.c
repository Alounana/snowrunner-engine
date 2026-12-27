#include "../tweaks_internal.h"
#include "fallen_tree.h"

static uint64_t truck_body_contact_hook_impl(void *listener_p, void *event_p)
{
    uintptr_t listener = (uintptr_t)listener_p;
    uintptr_t event = (uintptr_t)event_p;
    int skid_on = g_chassis_skid_on;
    int reshape_on = g_on[G_IMPACT_RESHAPE];
    int prof_on = g_offroad_prof;
    int baseline = twk_offroad_baseline_active();
    int valid_base = 0;
    uintptr_t self_body = 0, bodyA = 0, bodyB = 0, other = 0;
    float *cp = NULL;
    unsigned char *props = NULL;
    float other_invmass = 0.0f, self_invmass = 0.0f;
    int self_is_chassis = -1;
    int has_prop_103 = -1;
    unsigned observed = 0, entry = 0, pre = 0, game = 0;
    uint64_t epoch = 0;
    uint64_t ret;

    if (!g_orig_addon_contact_cb) return 0;

    if ((skid_on || reshape_on || prof_on || g_on[G_FALLEN_TREE]) && ptr_ok(listener) && ptr_ok(event)) {
        int ev_type = *(const int *)(event + 0x20);
        if (ev_type != 3) {
            self_body = *(const uintptr_t *)(listener + 8);
            bodyA = *(const uintptr_t *)(event + 8);
            bodyB = *(const uintptr_t *)(event + 0x10);
            other = (bodyA == self_body) ? bodyB : ((bodyB == self_body) ? bodyA : 0);
            cp = *(float **)(event + 0x28);
            props = *(unsigned char **)(event + 0x30);
            if (ptr_ok(self_body) && ptr_ok(other) && ptr_ok((uintptr_t)cp) && ptr_ok((uintptr_t)props)) {
                if (!baseline && fallen_tree_disable(other, props)) {
                    ret = g_orig_addon_contact_cb(listener_p, event_p);
                    props[0x13] |= 0x08u;
                    return ret;
                }
                other_invmass = *(const float *)(other + OFF_BODY_INV_MASS);
                if (prof_on && offroad_prof_is_player_body(self_body)) {
                    impact_trace_touch(self_body, other, cp, 0);
                    epoch = ride_frame_epoch();
                    observed = ride_contact_flags(event, other);
                    ride_event(0, observed);
                    entry = props[18] | (props[19] << 8);
                    uint32_t ol = *(const uint32_t *)(other + OFF_BODY_COLL_LAYER) & 0x1Fu;
                    float b_pen = (cp[7] < 0.0f && isfinite(cp[7])) ? -cp[7] : 0.0f;
                    int is_dig = (ol == 1u && b_pen > 0.05f) ? 1 : 0;
                    offroad_prof_note_body_contact(0, is_dig, b_pen);
                }
                if (!baseline && isfinite(other_invmass) && other_invmass <= 0.0f) {
                    self_is_chassis = is_local_truck_chassis_body(self_body);
                    if (self_is_chassis) {
                        self_invmass = *(const float *)(self_body + OFF_BODY_INV_MASS);
                        valid_base = 1;
                    }
                }
            }
        }
    }

    if (baseline) {
        return g_orig_addon_contact_cb(listener_p, event_p);
    }

    if (skid_on && valid_base && isfinite(self_invmass) && self_invmass > 1e-7f) {
        int self_disabled = ((props[0x13] & 0x08u) != 0u);
        int our_disabled = self_disabled ? chassis_dis_check((uintptr_t)props) : 0;
        if (!self_disabled || our_disabled) {
            if (our_disabled) {
                props[0x13] &= (unsigned char)~0x08u;
            }
            if (has_prop_103 < 0) {
                int hp = 0;
                int nprops = *(const int *)(other + OFF_BODY_PROPS_CNT);
                uintptr_t p_arr = *(const uintptr_t *)(other + OFF_BODY_PROPS_PTR);
                if (nprops > 0 && ptr_ok(p_arr)) {
                    int pi, lim = (nprops > 32) ? 32 : nprops;
                    for (pi = 0; pi < lim; pi++) {
                        if (*(const uint32_t *)(p_arr + (uintptr_t)pi * 16u) == 103u) {
                            hp = 1;
                            break;
                        }
                    }
                }
                has_prop_103 = hp;
            }
            if (!has_prop_103) {
                uint32_t other_layer = *(const uint32_t *)(other + OFF_BODY_COLL_LAYER) & 0x1Fu;
                if (other_layer == 1u) {
                    const float *c1 = (const float *)(self_body + OFF_BODY_XFORM_C1);
                    const float *com = (const float *)(self_body + OFF_BODY_COM);
                    const float *lv = (const float *)(self_body + OFF_BODY_LINVEL);
                    if (isfinite(c1[0]) && isfinite(c1[1]) && isfinite(c1[2]) && isfinite(com[0]) && isfinite(com[1]) &&
                        isfinite(com[2]) && isfinite(lv[0]) && isfinite(lv[1]) && isfinite(lv[2]) && isfinite(cp[0]) &&
                        isfinite(cp[1]) && isfinite(cp[2]) && isfinite(cp[4]) && isfinite(cp[5]) && isfinite(cp[6]) &&
                        isfinite(cp[7])) {
                        float sign = (bodyA == self_body) ? 1.0f : -1.0f;
                        float nx = cp[4] * sign;
                        float ny = cp[5] * sign;
                        float nz = cp[6] * sign;
                        int is_floor_hit = (ny >= 0.92f);
                        (void)com;
                        if (c1[1] >= 0.45f && is_floor_hit) {
                            float vh2 = lv[0] * lv[0] + lv[2] * lv[2];
                            float v_h = (isfinite(vh2) && vh2 > 0.0f && vh2 < 10000.0f) ? sqrtf(vh2) : 0.0f;
                            float w_move = level_smoothstep(v_h, 0.15f, 0.60f);
                            if (w_move > 0.001f) {
                                float w_ground = 0.75f + 0.25f * level_smoothstep(ny, 0.92f, 0.98f);
                                float eff_allow = clampf_s(g_chassis_floor_allow * w_move * w_ground, 0.0f, 0.04f);
                                float old_d = cp[7];
                                float vn = lv[0] * nx + lv[1] * ny + lv[2] * nz;
                                int did_pass = 0, did_allow = 0, did_lift = 0, did_imp = 0;
                                float log_old_d = 0.0f, log_new_d = 0.0f, log_back = 0.0f;

                                if (eff_allow > 0.002f && old_d > -eff_allow && vn >= -2.50f) {
                                    props[0x13] |= 0x08u;
                                    chassis_dis_record((uintptr_t)props);
                                    did_pass = 1;
                                    log_old_d = old_d;
                                } else {
                                    if (eff_allow > 0.002f && old_d < 0.0f) {
                                        float new_d = old_d + eff_allow;
                                        if (new_d > 0.0f) new_d = 0.0f;
                                        cp[7] = new_d;
                                        did_allow = 1;
                                        log_old_d = old_d;
                                        log_new_d = new_d;
                                    }

                                    if (props[0x10] > g_chassis_skid_fric_u8) {
                                        props[0x10] = g_chassis_skid_fric_u8;
                                    }

                                    if (v_h >= 0.45f) {
                                        float n_dot_vh = (nx * lv[0] + nz * lv[2]) / v_h;
                                        if (vn < -0.25f && n_dot_vh < -0.20f) {
                                            if (g_chassis_skid_lift > 0.001f) {
                                                float w_back = level_smoothstep(-n_dot_vh, 0.20f, 0.62f);
                                                float w_lift = g_chassis_skid_lift * w_move * w_back;
                                                float bx = nx * (1.0f - w_lift);
                                                float by = ny + (1.0f - ny) * w_lift;
                                                float bz = nz * (1.0f - w_lift);
                                                float blen = sqrtf(bx * bx + by * by + bz * bz);
                                                if (blen > 1e-4f) {
                                                    bx /= blen;
                                                    by /= blen;
                                                    bz /= blen;
                                                    if (by > ny + 0.18f) {
                                                        float w2 = w_lift * (0.18f / (by - ny));
                                                        bx = nx * (1.0f - w2);
                                                        by = ny + (1.0f - ny) * w2;
                                                        bz = nz * (1.0f - w2);
                                                        blen = sqrtf(bx * bx + by * by + bz * bz);
                                                        if (blen > 1e-4f) {
                                                            bx /= blen;
                                                            by /= blen;
                                                            bz /= blen;
                                                        }
                                                    }
                                                    if (by > ny + 0.005f) {
                                                        float *sep_vel_ptr = *(float **)(event + 0x40);
                                                        cp[4] = bx * sign;
                                                        cp[5] = by * sign;
                                                        cp[6] = bz * sign;
                                                        if (ptr_ok((uintptr_t)sep_vel_ptr)) {
                                                            const float *av =
                                                                (const float *)(self_body + OFF_BODY_ANGVEL);
                                                            if (isfinite(av[0]) && isfinite(av[1]) && isfinite(av[2])) {
                                                                float dx = cp[0] - com[0], dy = cp[1] - com[1],
                                                                      dz = cp[2] - com[2];
                                                                float vpx = lv[0] + (av[1] * dz - av[2] * dy);
                                                                float vpy = lv[1] + (av[2] * dx - av[0] * dz);
                                                                float vpz = lv[2] + (av[0] * dy - av[1] * dx);
                                                                float old_sep = *sep_vel_ptr;
                                                                float new_sep = vpx * bx + vpy * by + vpz * bz;
                                                                if (isfinite(new_sep) &&
                                                                    (!isfinite(old_sep) || new_sep > old_sep)) {
                                                                    *sep_vel_ptr = new_sep;
                                                                }
                                                            }
                                                        }
                                                        did_lift = 1;
                                                        log_back = -n_dot_vh;
                                                    }
                                                }
                                            }
                                            if (ny < 0.85f && n_dot_vh < -0.22f && g_ufloat8_from_float) {
                                                float self_m = clampf_s(1.0f / self_invmass, 200.0f, 30000.0f);
                                                float imp_lim =
                                                    clampf_s(self_m * 0.06f * twk_contact_step_scale(), 25.0f, 900.0f);
                                                unsigned char imp_u8 = 0;
                                                g_ufloat8_from_float(&imp_u8, &imp_lim);
                                                if (imp_u8 != 0u && (props[0x12] == 0u || imp_u8 < props[0x12])) {
                                                    props[0x12] = imp_u8;
                                                    props[0x13] &= (unsigned char)~2u;
                                                    did_imp = 1;
                                                }
                                            }
                                        }
                                    }
                                }

                                if (g_event_log && (did_pass || did_allow || did_lift || did_imp) &&
                                    g_chassis_skid_log_count < 60) {
                                    LONGLONG now = (LONGLONG)phys_now_ms();
                                    LONGLONG prev = g_chassis_skid_last_ms;
                                    if (now >= prev && (now - prev) >= 2000LL &&
                                        InterlockedCompareExchange64(&g_chassis_skid_last_ms, now, prev) == prev) {
                                        LONG idx = InterlockedIncrement(&g_chassis_skid_log_count) - 1;
                                        if (idx < 60) {
                                            char line[224], *p = line;
                                            p = ps(p, "[ChassisSkid] #");
                                            p = pu(p, (unsigned int)(idx + 1));
                                            p = ps(p, ": L=");
                                            p = pu(p, (unsigned int)other_layer);
                                            p = ps(p, " v=");
                                            p = pf2(p, v_h * 3.6f);
                                            p = ps(p, " ny=");
                                            p = pf2(p, ny);
                                            if (did_pass) {
                                                p = ps(p, " pass=1 d=");
                                                p = pf2(p, log_old_d);
                                            } else if (did_allow) {
                                                p = ps(p, " pen=");
                                                p = pf2(p, -log_old_d);
                                                p = ps(p, "->");
                                                p = pf2(p, log_new_d);
                                            }
                                            if (did_lift) {
                                                p = ps(p, " lift=");
                                                p = pf2(p, log_back);
                                            }
                                            if (did_imp) {
                                                p = ps(p, " imp=1");
                                            }
                                            *p = 0;
                                            log_line(line);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    if (observed) pre = props[18] | (props[19] << 8);
    ret = g_orig_addon_contact_cb(listener_p, event_p);
    if (observed) game = props[18] | (props[19] << 8);

    if (skid_on && valid_base && isfinite(self_invmass) && self_invmass > 1e-7f && (props[0x13] & 0x08u) == 0u) {
        if (has_prop_103 < 0) {
            int hp = 0;
            int nprops = *(const int *)(other + OFF_BODY_PROPS_CNT);
            uintptr_t p_arr = *(const uintptr_t *)(other + OFF_BODY_PROPS_PTR);
            if (nprops > 0 && ptr_ok(p_arr)) {
                int pi, lim = (nprops > 32) ? 32 : nprops;
                for (pi = 0; pi < lim; pi++) {
                    if (*(const uint32_t *)(p_arr + (uintptr_t)pi * 16u) == 103u) {
                        hp = 1;
                        break;
                    }
                }
            }
            has_prop_103 = hp;
        }
        {
            uint32_t post_layer = *(const uint32_t *)(other + OFF_BODY_COLL_LAYER) & 0x1Fu;
            int is_l1_slope = (!has_prop_103 && post_layer == 1u);
            if (has_prop_103 || is_l1_slope) {
                const float *c0 = (const float *)(self_body + OFF_BODY_XFORM_C0);
                const float *c1 = (const float *)(self_body + OFF_BODY_XFORM_C1);
                const float *com = (const float *)(self_body + OFF_BODY_COM);
                const float *lv = (const float *)(self_body + OFF_BODY_LINVEL);
                const float *av = (const float *)(self_body + OFF_BODY_ANGVEL);
                if (isfinite(c0[0]) && isfinite(c0[2]) && isfinite(c1[1]) && c1[1] >= 0.45f && isfinite(com[0]) &&
                    isfinite(com[1]) && isfinite(com[2]) && isfinite(lv[0]) && isfinite(lv[1]) && isfinite(lv[2]) &&
                    isfinite(av[0]) && isfinite(av[1]) && isfinite(av[2]) && isfinite(cp[0]) && isfinite(cp[1]) &&
                    isfinite(cp[2]) && isfinite(cp[4]) && isfinite(cp[5]) && isfinite(cp[6]) && isfinite(cp[7])) {
                    float sign = (bodyA == self_body) ? 1.0f : -1.0f;
                    float nx = cp[4] * sign;
                    float ny = cp[5] * sign;
                    float nz = cp[6] * sign;
                    float vh2 = lv[0] * lv[0] + lv[2] * lv[2];
                    float v_h = (isfinite(vh2) && vh2 > 0.0f && vh2 < 10000.0f) ? sqrtf(vh2) : 0.0f;
                    float w_move = level_smoothstep(v_h, 0.15f, 0.60f);
                    float w_creep = is_l1_slope ? level_smoothstep(v_h, 0.05f, 0.25f) : w_move;
                    if (w_creep > 0.001f && v_h > 0.001f) {
                        float fh2 = c0[0] * c0[0] + c0[2] * c0[2];
                        float fx, fz, rx, rz;
                        float n_fwd, n_lat, n_dot_vh, r_fwd, dx, dy, dz, vpx, vpy, vpz, vn;
                        if (fh2 >= 0.04f) {
                            float inv_fh = 1.0f / sqrtf(fh2);
                            fx = c0[0] * inv_fh;
                            fz = c0[2] * inv_fh;
                        } else {
                            fx = lv[0] / v_h;
                            fz = lv[2] / v_h;
                        }
                        rx = fz;
                        rz = -fx;
                        n_fwd = nx * fx + nz * fz;
                        n_lat = nx * rx + nz * rz;
                        n_dot_vh = (nx * lv[0] + nz * lv[2]) / v_h;
                        dx = cp[0] - com[0];
                        dy = cp[1] - com[1];
                        dz = cp[2] - com[2];
                        r_fwd = dx * fx + dz * fz;
                        vpx = lv[0] + (av[1] * dz - av[2] * dy);
                        vpy = lv[1] + (av[2] * dx - av[0] * dz);
                        vpz = lv[2] + (av[0] * dy - av[1] * dx);
                        vn = vpx * nx + vpy * ny + vpz * nz;

                        {
                            float ny_lim = is_l1_slope ? 0.92f : 0.96f;
                            int is_slope_hit = (ny >= -0.10f && ny < ny_lim &&
                                                (n_dot_vh < -0.08f || n_fwd < -0.08f ||
                                                 (fabsf(n_lat) > 0.12f && (r_fwd > 0.25f || vn < -0.08f))));
                            int is_flat_slam = (has_prop_103 && !is_slope_hit && ny >= 0.80f && v_h >= 0.60f);
                            if (is_slope_hit) {
                                int did_lift = 0, did_imp = 0;
                                float back_mag = (-n_fwd > -n_dot_vh) ? -n_fwd : -n_dot_vh;
                                float pen = (cp[7] < 0.0f) ? -cp[7] : 0.0f;

                                if (props[0x10] > g_chassis_skid_fric_u8) {
                                    props[0x10] = g_chassis_skid_fric_u8;
                                }
                                props[0x11] = 0u;

                                if (g_chassis_skid_lift > 0.001f || fabsf(n_lat) > 0.08f) {
                                    float w_pen_body = 1.0f - level_smoothstep(pen, 0.05f, 0.12f);
                                    float w_move_s = w_move * w_pen_body;
                                    if (w_move_s > 0.005f) {
                                        float w_back = level_smoothstep(back_mag, 0.08f, 0.45f);
                                        float w_hi_fade = 1.0f - level_smoothstep(v_h, 5.5f, 8.5f);
                                        float lift_scale = clampf_s(g_chassis_skid_lift / 0.35f, 0.0f, 1.5f);
                                        float target_by = clampf_s(0.42f + 0.14f * lift_scale, 0.35f, 0.62f);
                                        float by_des = ny;
                                        float b_lat = n_lat * (1.0f - 0.85f * w_move_s);
                                        float b_fwd =
                                            (n_fwd < 0.0f) ? (n_fwd * (1.0f - 0.55f * w_move_s * w_back)) : n_fwd;
                                        float bx, by, bz, blen;
                                        if (g_chassis_skid_lift > 0.001f && vn < -0.05f && w_back > 0.001f &&
                                            w_hi_fade > 0.01f && target_by > ny) {
                                            by_des = ny + (target_by - ny) * w_move_s * w_back * w_hi_fade;
                                        }
                                        bx = b_fwd * fx + b_lat * rx;
                                        by = by_des;
                                        bz = b_fwd * fz + b_lat * rz;
                                        blen = sqrtf(bx * bx + by * by + bz * bz);
                                        if (blen > 1e-4f) {
                                            bx /= blen;
                                            by /= blen;
                                            bz /= blen;
                                            if (by > ny + 0.005f || fabsf(b_lat - n_lat) > 0.05f) {
                                                float *sep_vel_ptr = *(float **)(event + 0x40);
                                                cp[4] = bx * sign;
                                                cp[5] = by * sign;
                                                cp[6] = bz * sign;
                                                if (ptr_ok((uintptr_t)sep_vel_ptr)) {
                                                    float old_sep = *sep_vel_ptr;
                                                    float new_sep = vpx * bx + vpy * by + vpz * bz;
                                                    if (isfinite(new_sep) &&
                                                        (!isfinite(old_sep) || new_sep > old_sep)) {
                                                        *sep_vel_ptr = new_sep;
                                                    }
                                                }
                                                did_lift = 1;
                                            }
                                        }
                                    }
                                }

                                if (w_move > 0.001f && back_mag > 0.15f && ny < 0.80f && vn < -0.10f && pen < 0.14f &&
                                    g_ufloat8_from_float) {
                                    float self_m = clampf_s(1.0f / self_invmass, 200.0f, 30000.0f);
                                    float step_scale = twk_contact_step_scale();
                                    float base_lim = clampf_s(self_m * 0.024f, 56.0f, 220.0f) * step_scale;
                                    float full_lim = 420.0f * step_scale;
                                    float t_pen = level_smoothstep(pen, 0.04f, 0.14f);
                                    float imp_lim = base_lim + (full_lim - base_lim) * t_pen;
                                    unsigned char imp_u8 = 0;
                                    g_ufloat8_from_float(&imp_u8, &imp_lim);
                                    if (imp_u8 != 0u && (props[0x12] == 0u || imp_u8 < props[0x12])) {
                                        props[0x12] = imp_u8;
                                        props[0x13] &= (unsigned char)~2u;
                                        did_imp = 1;
                                    }
                                }

                                if (has_prop_103 && v_h >= 0.25f && (lv[0] * fx + lv[2] * fz) > 0.05f &&
                                    (back_mag > 0.10f || fabsf(n_lat) > 0.15f)) {
                                    dirt_slope_record_hint(self_body, ny);
                                }

                                if (g_event_log && (did_lift || did_imp) && g_chassis_skid_log_count < 60) {
                                    LONGLONG now = (LONGLONG)phys_now_ms();
                                    LONGLONG prev = g_chassis_skid_last_ms;
                                    if (now >= prev && (now - prev) >= 2000LL &&
                                        InterlockedCompareExchange64(&g_chassis_skid_last_ms, now, prev) == prev) {
                                        LONG idx = InterlockedIncrement(&g_chassis_skid_log_count) - 1;
                                        if (idx < 60) {
                                            char line[224], *p = line;
                                            p = ps(p, "[ChassisSkid] #");
                                            p = pu(p, (unsigned int)(idx + 1));
                                            p = ps(p, has_prop_103 ? ": p103=1 L=" : ": p103=0 L=");
                                            p = pu(p, (unsigned int)post_layer);
                                            p = ps(p, " v=");
                                            p = pf2(p, v_h * 3.6f);
                                            p = ps(p, " ny=");
                                            p = pf2(p, ny);
                                            p = ps(p, " lat=");
                                            p = pf2(p, fabsf(n_lat));
                                            p = ps(p, " pen=");
                                            p = pf2(p, pen);
                                            if (did_lift) {
                                                p = ps(p, " lift=");
                                                p = pf2(p, back_mag);
                                            }
                                            if (did_imp) {
                                                p = ps(p, " imp=1");
                                            }
                                            *p = 0;
                                            log_line(line);
                                        }
                                    }
                                }
                            } else if (is_flat_slam) {
                                int did_imp = 0;
                                float pen = (cp[7] < 0.0f) ? -cp[7] : 0.0f;

                                if (props[0x10] > g_chassis_skid_fric_u8) {
                                    props[0x10] = g_chassis_skid_fric_u8;
                                }
                                props[0x11] = 0u;

                                if (vn < -0.25f && pen < 0.10f && g_ufloat8_from_float) {
                                    float self_m = clampf_s(1.0f / self_invmass, 200.0f, 30000.0f);
                                    float step_scale = twk_contact_step_scale();
                                    float base_lim = clampf_s(self_m * 0.036f, 96.0f, 260.0f) * step_scale;
                                    float full_lim = 420.0f * step_scale;
                                    float t_pen = level_smoothstep(pen, 0.03f, 0.10f);
                                    float imp_lim = base_lim + (full_lim - base_lim) * t_pen;
                                    unsigned char imp_u8 = 0;
                                    g_ufloat8_from_float(&imp_u8, &imp_lim);
                                    if (imp_u8 != 0u && (props[0x12] == 0u || imp_u8 < props[0x12])) {
                                        props[0x12] = imp_u8;
                                        props[0x13] &= (unsigned char)~2u;
                                        did_imp = 1;
                                    }
                                }

                                if (g_event_log && (vn < -0.35f || did_imp) && g_chassis_skid_log_count < 60) {
                                    LONGLONG now = (LONGLONG)phys_now_ms();
                                    LONGLONG prev = g_chassis_skid_last_ms;
                                    if (now >= prev && (now - prev) >= 2000LL &&
                                        InterlockedCompareExchange64(&g_chassis_skid_last_ms, now, prev) == prev) {
                                        LONG idx = InterlockedIncrement(&g_chassis_skid_log_count) - 1;
                                        if (idx < 60) {
                                            char line[224], *p = line;
                                            p = ps(p, "[ChassisSkid] #");
                                            p = pu(p, (unsigned int)(idx + 1));
                                            p = ps(p, ": p103=1 flat=1 L=");
                                            p = pu(p, (unsigned int)post_layer);
                                            p = ps(p, " v=");
                                            p = pf2(p, v_h * 3.6f);
                                            p = ps(p, " ny=");
                                            p = pf2(p, ny);
                                            p = ps(p, " vn=");
                                            p = pf2(p, vn);
                                            p = ps(p, " pen=");
                                            p = pf2(p, pen);
                                            if (did_imp) {
                                                p = ps(p, " imp=1");
                                            }
                                            *p = 0;
                                            log_line(line);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            } else if (post_layer != 1u) {
                const float *c1 = (const float *)(self_body + OFF_BODY_XFORM_C1);
                const float *lv = (const float *)(self_body + OFF_BODY_LINVEL);
                if (isfinite(c1[1]) && c1[1] >= 0.45f && isfinite(lv[0]) && isfinite(lv[2]) && isfinite(cp[5])) {
                    float sign = (bodyA == self_body) ? 1.0f : -1.0f;
                    float ny = cp[5] * sign;
                    float vh2 = lv[0] * lv[0] + lv[2] * lv[2];
                    if (ny >= 0.35f && isfinite(vh2) && vh2 > (0.15f * 0.15f)) {
                        if (props[0x10] > g_chassis_skid_fric_u8) {
                            props[0x10] = g_chassis_skid_fric_u8;
                        }
                    }
                }
            }
        }
    }

    if (reshape_on && valid_base && (props[0x13] & 0x08u) == 0u) {
        const float *com = (const float *)(self_body + OFF_BODY_COM);
        const float *lv = (const float *)(self_body + OFF_BODY_LINVEL);
        const float *av = (const float *)(self_body + OFF_BODY_ANGVEL);
        props[0x11] = 0u;
        if (isfinite(lv[0]) && isfinite(lv[1]) && isfinite(lv[2]) && isfinite(cp[4]) && isfinite(cp[5]) &&
            isfinite(cp[6])) {
            float sign = (bodyA == self_body) ? 1.0f : -1.0f;
            float nx = cp[4] * sign;
            float ny = cp[5] * sign;
            float nz = cp[6] * sign;
            float vpx = lv[0], vpy = lv[1], vpz = lv[2];
            float vn, vh2, v_h;
            if (isfinite(cp[0]) && isfinite(cp[1]) && isfinite(cp[2]) && isfinite(com[0]) && isfinite(com[1]) &&
                isfinite(com[2]) && isfinite(av[0]) && isfinite(av[1]) && isfinite(av[2])) {
                float dx = cp[0] - com[0], dy = cp[1] - com[1], dz = cp[2] - com[2];
                vpx += av[1] * dz - av[2] * dy;
                vpy += av[2] * dx - av[0] * dz;
                vpz += av[0] * dy - av[1] * dx;
            }
            vn = vpx * nx + vpy * ny + vpz * nz;
            vh2 = lv[0] * lv[0] + lv[2] * lv[2];
            v_h = (isfinite(vh2) && vh2 > 0.0f && vh2 < 10000.0f) ? sqrtf(vh2) : 0.0f;
            if (vn < -2.20f && v_h >= 2.00f) {
                const float *self_c1 = (const float *)(self_body + OFF_BODY_XFORM_C1);
                const float *self_c2 = (const float *)(self_body + OFF_BODY_XFORM_C2);
                float n_dot_vh = (nx * lv[0] + nz * lv[2]) / v_h;
                if (!twk_is_tipped(self_c1, self_c2) && n_dot_vh < -0.25f) {
                    impact_record_body_hint(self_body, lv[0], lv[2]);
                }
            }
            if (g_impact_side_friction && (vn < -0.50f || v_h >= 0.50f)) {
                unsigned char fric_cap = g_impact_chassis_fric_u8;
                if (ny < 0.25f && g_impact_chassis_fric < 0.45f && g_ufloat8_from_float) {
                    float wall_f = 0.45f;
                    unsigned char wall_u8 = 0u;
                    g_ufloat8_from_float(&wall_u8, &wall_f);
                    if (wall_u8 > fric_cap) fric_cap = wall_u8;
                }
                if (props[0x10] > fric_cap) {
                    props[0x10] = fric_cap;
                }
            }
        }
    }

    if (observed) {
        unsigned post = props[18] | (props[19] << 8);
        unsigned changes = ride_frame_changes(entry, pre, game, post);
        if (changes) ride_frame_publish(epoch, changes);
    }
    return ret;
}

TWK_HOOK_WRAP_FASTCALL(uint64_t, truck_body_contact_hook, (void *listener_p, void *event_p), (listener_p, event_p))

static void truck_body_toi_added_hook_impl(void *listener_p, void *event_p)
{
    uintptr_t listener = (uintptr_t)listener_p;
    uintptr_t event = (uintptr_t)event_p;
    int prof_on = g_offroad_prof;
    int baseline = twk_offroad_baseline_active();
    if (g_orig_addon_added_cb) g_orig_addon_added_cb(listener_p, event_p);
    if ((!g_on[G_IMPACT_RESHAPE] && !g_chassis_skid_on && !prof_on && !g_on[G_FALLEN_TREE]) || !ptr_ok(listener) ||
        !ptr_ok(event))
        return;
    if (*(const int *)(event + 0x10) != 0) return;
    {
        uintptr_t self_body = *(const uintptr_t *)(listener + 8);
        if (!baseline && g_on[G_FALLEN_TREE] && fallen_tree_toi(self_body, event)) return;
        if (prof_on && ptr_ok(self_body) && offroad_prof_is_player_body(self_body)) {
            ride_event(0, RIDE_TOI_ADDED);
            offroad_prof_note_body_contact(1, 0, 0.0f);
        }
        if (baseline || (!g_on[G_IMPACT_RESHAPE] && !g_chassis_skid_on)) return;
        unsigned char *props = *(unsigned char **)(event + 0x30);
        uintptr_t mgr = *(const uintptr_t *)(event + 0x40);
        if (!ptr_ok(self_body) || !is_local_truck_chassis_body(self_body) || !ptr_ok((uintptr_t)props) || !ptr_ok(mgr))
            return;
        {
            uintptr_t bodyA = *(const uintptr_t *)(mgr + 0xA0);
            uintptr_t bodyB = *(const uintptr_t *)(mgr + 0xA8);
            uintptr_t other = (bodyA == self_body) ? bodyB : ((bodyB == self_body) ? bodyA : 0);
            if (!ptr_ok(other)) return;
            {
                float other_invmass = *(const float *)(other + OFF_BODY_INV_MASS);
                if (isfinite(other_invmass) && other_invmass <= 0.0f) {
                    const float *lv = (const float *)(self_body + OFF_BODY_LINVEL);
                    if (isfinite(lv[0]) && isfinite(lv[2])) {
                        const float *self_c1 = (const float *)(self_body + OFF_BODY_XFORM_C1);
                        const float *self_c2 = (const float *)(self_body + OFF_BODY_XFORM_C2);
                        float vh2 = lv[0] * lv[0] + lv[2] * lv[2];
                        if (isfinite(vh2) && vh2 >= 1.0f && vh2 < 10000.0f) {
                            int other_has_prop_103 = 0;
                            int nprops = *(const int *)(other + OFF_BODY_PROPS_CNT);
                            uintptr_t p_arr = *(const uintptr_t *)(other + OFF_BODY_PROPS_PTR);
                            uint32_t other_layer = *(const uint32_t *)(other + OFF_BODY_COLL_LAYER) & 0x1Fu;
                            if (g_on[G_IMPACT_RESHAPE]) {
                                props[0x11] = 0u;
                                if (g_impact_side_friction && props[0x10] > g_impact_chassis_fric_u8)
                                    props[0x10] = g_impact_chassis_fric_u8;
                            }
                            if (nprops > 0 && ptr_ok(p_arr)) {
                                int pi, lim = (nprops > 32) ? 32 : nprops;
                                for (pi = 0; pi < lim; pi++) {
                                    if (*(const uint32_t *)(p_arr + (uintptr_t)pi * 16u) == 103u) {
                                        other_has_prop_103 = 1;
                                        break;
                                    }
                                }
                            }
                            if (g_chassis_skid_on && isfinite(self_c1[1]) && self_c1[1] >= 0.45f &&
                                (other_has_prop_103 || other_layer == 1u)) {
                                if (props[0x10] > g_chassis_skid_fric_u8) props[0x10] = g_chassis_skid_fric_u8;
                            }
                            if (g_on[G_IMPACT_RESHAPE] && !other_has_prop_103 && other_layer != 1u &&
                                !twk_is_tipped(self_c1, self_c2) && vh2 >= (2.50f * 2.50f)) {
                                impact_record_body_hint(self_body, lv[0], lv[2]);
                            }
                        }
                    }
                }
            }
        }
    }
}

TWK_HOOK_WRAP_VOID_FASTCALL(truck_body_toi_added_hook, (void *listener_p, void *event_p), (listener_p, event_p))
