#include "../tweaks_internal.h"
#include "fallen_tree.h"
#include "../../sr_core/sr_ice_frame.h"

volatile uintptr_t g_ice_load;

static void wheel_contact_hook_impl(void *listener_p, void *event_p)
{
    uintptr_t listener = (uintptr_t)listener_p;
    uintptr_t event = (uintptr_t)event_p;
    uintptr_t wheel, wbody, bodyA, bodyB, other;
    float *cp;
    float R, dx, dy, dz, lx, ly, r_xy, pen_cur, eff_pen = 0.0f;
    const float *c0, *c1, *wpos;
    float orig_acc, base_tau, other_invmass;
    uint32_t other_layer;
    int other_is_static_soil = 0, allow_mesh = 0, other_has_prop_103 = 0;
    float max_pen = 0.0f, prog_s = 0.0f;
    float welded_align = 1.0f, stub_back = 0.0f;
    int welded = 0, anti_stubbed = 0, asphalt_boosted = 0, hard_eject = 0;
    int prof_on = g_offroad_prof;
    int baseline = twk_offroad_baseline_active();
    int is_pw = 0, stub_miss_sw = 0, hf_contact = 0;
    float raw_cp_pen = 0.0f;

    if (!g_orig_soft_contact_cb) return;
    if (!ptr_ok(listener) || !ptr_ok(event)) {
        g_orig_soft_contact_cb(listener_p, event_p);
        return;
    }

    wheel = *(const uintptr_t *)(listener + 0x98);
    if (!ptr_ok(wheel) || *(const uint8_t *)(wheel + OFF_WHEEL_STEER_DIS) != 0) {
        g_orig_soft_contact_cb(listener_p, event_p);
        return;
    }

    wbody = *(const uintptr_t *)(wheel + OFF_WHEEL_WHEEL_BODY);
    R = *(const float *)(wheel + 0x94);
    bodyA = *(const uintptr_t *)(event + 0x08);
    bodyB = *(const uintptr_t *)(event + 0x10);
    cp = *(float **)(event + 0x28);
    other = (bodyA == wbody) ? bodyB : ((bodyB == wbody) ? bodyA : 0);

    if (!ptr_ok(wbody) || !(R > 0.05f && R < 5.0f) || !ptr_ok((uintptr_t)cp) || !ptr_ok(other)) {
        g_orig_soft_contact_cb(listener_p, event_p);
        return;
    }

    if (!baseline && g_on[G_FALLEN_TREE] && sr_rd_i32(event, 0x20) != 3) {
        unsigned char *props = (unsigned char *)sr_rd_ptr(event, 0x30);
        if (fallen_tree_disable(other, props)) {
            g_orig_soft_contact_cb(listener_p, event_p);
            props[0x13] |= 0x08u;
            return;
        }
    }

    c0 = (const float *)(wbody + OFF_BODY_XFORM_C0);
    c1 = (const float *)(wbody + OFF_BODY_XFORM_C1);
    wpos = (const float *)(wbody + OFF_BODY_POS);

    dx = cp[0] - wpos[0];
    dy = cp[1] - wpos[1];
    dz = cp[2] - wpos[2];
    lx = dx * c0[0] + dy * c0[1] + dz * c0[2];
    ly = dx * c1[0] + dy * c1[1] + dz * c1[2];
    r_xy = sqrtf(lx * lx + ly * ly);
    pen_cur = R - r_xy;
    eff_pen = (cp[7] < 0.0f && -cp[7] > pen_cur) ? -cp[7] : pen_cur;
    if (eff_pen < 0.0f) eff_pen = 0.0f;
    if (prof_on) {
        is_pw = offroad_prof_is_player_wheel(wbody);
        if (is_pw) {
            impact_trace_touch(wbody, other, cp, 1);
            ride_event(wbody, ride_contact_flags(event, other));
            raw_cp_pen = (cp[7] < 0.0f && isfinite(cp[7])) ? -cp[7] : 0.0f;
            if (raw_cp_pen > 0.0f && raw_cp_pen < 0.15f * R && pen_cur >= 0.15f * R && r_xy > 0.25f * R) {
                stub_miss_sw = 1;
            }
        }
    }
    if (baseline) {
        if (is_pw && terrain_is_heightfield(other)) ride_contact(wbody, cp + 4, cp + 4);
        if (is_pw) offroad_prof_note_wheel_contact(0, stub_miss_sw, raw_cp_pen / R);
        g_orig_soft_contact_cb(listener_p, event_p);
        return;
    }

    other_invmass = *(const float *)(other + OFF_BODY_INV_MASS);
    other_layer = *(const uint32_t *)(other + OFF_BODY_COLL_LAYER) & 0x1Fu;
    if (other_invmass <= 0.0f) {
        int nprops = *(const int *)(other + OFF_BODY_PROPS_CNT);
        uintptr_t props = *(const uintptr_t *)(other + OFF_BODY_PROPS_PTR);
        if (other_layer != 1u) {
            allow_mesh = 1;
        }
        if (nprops > 0 && ptr_ok(props)) {
            int pi, lim = (nprops > 32) ? 32 : nprops;
            for (pi = 0; pi < lim; pi++) {
                uint32_t prop_id = *(const uint32_t *)(props + (uintptr_t)pi * 16u);
                if (prop_id == 103u) {
                    other_has_prop_103 = 1;
                } else if (prop_id == 119u && other_layer == 1u) {
                    other_is_static_soil = 1;
                    allow_mesh = 1;
                }
            }
        }
        if (other_has_prop_103 && !other_is_static_soil) {
            allow_mesh = 0;
        }
    }

    if (g_enabled && g_on[G_TERRAIN_SMOOTH] && other_invmass == 0.0f &&
        (is_pw || (!prof_on && offroad_prof_is_player_wheel(wbody)))) {
        float before[3] = { cp[4], cp[5], cp[6] };
        hf_contact =
            terrain_contact_smooth_normal(other, wbody, cp, *(float **)(event + 0x40), R, bodyA == wbody ? 1.0f : -1.0f,
                                          other_is_static_soil ? 0 : wheel, sr_rd_u32(event, 0x20) == 2);
        if (hf_contact) {
            if (is_pw) ride_contact(wbody, before, cp + 4);
            allow_mesh = 0;
            eff_pen = (isfinite(cp[7]) && cp[7] < 0.0f) ? -cp[7] : 0.0f;
            /* This path uses only signed distance, so a short radial projection cannot veto it. */
            stub_miss_sw = 0;
            if (is_pw && hf_contact == 2) offroad_prof_note_terrain(0, 1);
        }
    } else if (is_pw && terrain_is_heightfield(other)) {
        ride_contact(wbody, cp + 4, cp + 4);
    }

    if (g_on[G_SEAM_WELD] && g_seam_weld_strength > 0.0f && allow_mesh && r_xy > 0.25f * R && eff_pen < 0.12f * R) {
        float inv_r = 1.0f / r_xy;
        float nrx = -(lx * c0[0] + ly * c1[0]) * inv_r;
        float nry = -(lx * c0[1] + ly * c1[1]) * inv_r;
        float nrz = -(lx * c0[2] + ly * c1[2]) * inv_r;
        const float *wup = (const float *)(wheel + 0x160);
        float ux = wup[0], uy = wup[1], uz = wup[2];
        float u2 = ux * ux + uy * uy + uz * uz;
        float nr_up;
        if (u2 >= 0.25f) {
            float inv_u = 1.0f / sqrtf(u2);
            ux *= inv_u;
            uy *= inv_u;
            uz *= inv_u;
        } else {
            ux = 0.0f;
            uy = 1.0f;
            uz = 0.0f;
        }
        nr_up = nrx * ux + nry * uy + nrz * uz;
        if (nr_up >= 0.90f) {
            const float *wlv = (const float *)(wbody + OFF_BODY_LINVEL);
            if (wlv[0] * wlv[0] + wlv[2] * wlv[2] >= 2.25f) {
                float sign = (bodyA == wbody) ? 1.0f : -1.0f;
                float nx = cp[4] * sign, ny = cp[5] * sign, nz = cp[6] * sign;
                float vn = wlv[0] * nx + wlv[1] * ny + wlv[2] * nz;
                float vn_rad = wlv[0] * nrx + wlv[1] * nry + wlv[2] * nrz;
                float n_up = nx * ux + ny * uy + nz * uz;
                float align = nx * nrx + ny * nry + nz * nrz;
                if (vn < -0.5f && align > 0.05f && align < g_seam_weld_cos && nr_up > n_up + 0.05f &&
                    vn_rad > vn + 0.35f) {
                    float denom = (g_seam_weld_cos > 0.60f) ? (g_seam_weld_cos - 0.55f) : 0.05f;
                    float t = (g_seam_weld_cos - align) / denom;
                    float w, bx, by, bz, blen;
                    if (t < 0.0f) t = 0.0f;
                    if (t > 1.0f) t = 1.0f;
                    w = (t * t * (3.0f - 2.0f * t)) * g_seam_weld_strength;
                    bx = nx + (nrx - nx) * w;
                    by = ny + (nry - ny) * w;
                    bz = nz + (nrz - nz) * w;
                    blen = sqrtf(bx * bx + by * by + bz * bz);
                    if (blen > 1e-4f) {
                        float *sep_vel_ptr = *(float **)(event + 0x40);
                        bx /= blen;
                        by /= blen;
                        bz /= blen;
                        cp[4] = bx * sign;
                        cp[5] = by * sign;
                        cp[6] = bz * sign;
                        if (ptr_ok((uintptr_t)sep_vel_ptr)) {
                            const float *wav = (const float *)(wbody + OFF_BODY_ANGVEL);
                            float vpx = wlv[0] + (wav[1] * dz - wav[2] * dy);
                            float vpy = wlv[1] + (wav[2] * dx - wav[0] * dz);
                            float vpz = wlv[2] + (wav[0] * dy - wav[1] * dx);
                            float old_sep = *sep_vel_ptr;
                            float new_sep = vpx * bx + vpy * by + vpz * bz;
                            if (isfinite(new_sep) && (!isfinite(old_sep) || new_sep > old_sep)) {
                                *sep_vel_ptr = new_sep;
                            }
                        }
                        welded = 1;
                        welded_align = align;
                    }
                }
            }
        }
    }

    if (!hf_contact && !welded && g_tflow_on && g_tflow_anti_stub > 0.001f && other_invmass <= 0.0f &&
        (other_layer == 1u || other_has_prop_103) && r_xy > 0.25f * R && eff_pen < 0.15f * R) {
        float pen_frac = eff_pen / R;
        float w_pen = 1.0f - level_smoothstep(pen_frac, 0.06f, 0.15f);
        if (w_pen > 0.005f) {
            float inv_r = 1.0f / r_xy;
            float nrx = -(lx * c0[0] + ly * c1[0]) * inv_r;
            float nry = -(lx * c0[1] + ly * c1[1]) * inv_r;
            float nrz = -(lx * c0[2] + ly * c1[2]) * inv_r;
            const float *wup = (const float *)(wheel + 0x160);
            float ux = wup[0], uy = wup[1], uz = wup[2];
            float u2 = ux * ux + uy * uy + uz * uz;
            float nr_up, nr_min, vh2_min, nup_min, vn_max, nd_max;
            if (u2 >= 0.25f) {
                float inv_u = 1.0f / sqrtf(u2);
                ux *= inv_u;
                uy *= inv_u;
                uz *= inv_u;
            } else {
                ux = 0.0f;
                uy = 1.0f;
                uz = 0.0f;
            }
            nr_min = other_has_prop_103 ? 0.20f : 0.50f;
            vh2_min = other_has_prop_103 ? 0.50f : 3.00f;
            nup_min = other_has_prop_103 ? 0.25f : 0.28f;
            vn_max = other_has_prop_103 ? -0.25f : -0.65f;
            nd_max = other_has_prop_103 ? -0.20f : -0.38f;
            nr_up = nrx * ux + nry * uy + nrz * uz;
            if (nr_up >= nr_min) {
                const float *wlv = (const float *)(wbody + OFF_BODY_LINVEL);
                float vh2 = wlv[0] * wlv[0] + wlv[2] * wlv[2];
                if (vh2 >= vh2_min) {
                    float sign = (bodyA == wbody) ? 1.0f : -1.0f;
                    float nx = cp[4] * sign, ny = cp[5] * sign, nz = cp[6] * sign;
                    float n_up = nx * ux + ny * uy + nz * uz;
                    if (n_up >= nup_min && n_up < 0.96f) {
                        float vn = wlv[0] * nx + wlv[1] * ny + wlv[2] * nz;
                        float v_h = sqrtf(vh2);
                        float inv_vh = 1.0f / v_h;
                        float vhx = wlv[0] * inv_vh, vhz = wlv[2] * inv_vh;
                        float n_dot_vh = nx * vhx + nz * vhz;
                        if (vn < vn_max && n_dot_vh < nd_max) {
                            float w_spd = other_has_prop_103 ? level_smoothstep(v_h, 0.70f, 3.5f)
                                                             : level_smoothstep(v_h, 2.0f, 5.5f);
                            float w_back = other_has_prop_103 ? level_smoothstep(-n_dot_vh, 0.20f, 0.60f)
                                                              : level_smoothstep(-n_dot_vh, 0.38f, 0.72f);
                            float w_vert = other_has_prop_103 ? level_smoothstep(n_up, 0.25f, 0.50f)
                                                              : level_smoothstep(n_up, 0.28f, 0.58f);
                            float w_ang = other_has_prop_103 ? level_smoothstep(nr_up, 0.20f, 0.65f)
                                                             : level_smoothstep(nr_up, 0.50f, 0.78f);
                            float w = g_tflow_anti_stub * w_spd * w_back * w_vert * w_ang * w_pen;
                            if (w > 0.01f) {
                                float snx = nx, sny = ny, snz = nz;
                                float boost_cap = other_has_prop_103 ? 0.35f : 0.22f;
                                float bx, by, bz, blen;
                                if (other_has_prop_103) {
                                    float rwx = vhz, rwz = -vhx;
                                    float n_wlat = snx * rwx + snz * rwz;
                                    float lat_strip = 0.65f * w_spd * w_back * w_pen;
                                    float slen;
                                    snx -= n_wlat * lat_strip * rwx;
                                    snz -= n_wlat * lat_strip * rwz;
                                    slen = sqrtf(snx * snx + sny * sny + snz * snz);
                                    if (slen > 1e-4f) {
                                        snx /= slen;
                                        sny /= slen;
                                        snz /= slen;
                                    }
                                }
                                bx = snx + (ux - snx) * w;
                                by = sny + (uy - sny) * w;
                                bz = snz + (uz - snz) * w;
                                blen = sqrtf(bx * bx + by * by + bz * bz);
                                if (blen > 1e-4f) {
                                    float b_up, vn_new, b_dot_vh;
                                    bx /= blen;
                                    by /= blen;
                                    bz /= blen;
                                    b_up = bx * ux + by * uy + bz * uz;
                                    if (b_up > n_up + boost_cap && (b_up - n_up) > 1e-4f) {
                                        float w2 = w * (boost_cap / (b_up - n_up));
                                        bx = snx + (ux - snx) * w2;
                                        by = sny + (uy - sny) * w2;
                                        bz = snz + (uz - snz) * w2;
                                        blen = sqrtf(bx * bx + by * by + bz * bz);
                                        if (blen > 1e-4f) {
                                            bx /= blen;
                                            by /= blen;
                                            bz /= blen;
                                            b_up = bx * ux + by * uy + bz * uz;
                                        }
                                    }
                                    vn_new = wlv[0] * bx + wlv[1] * by + wlv[2] * bz;
                                    b_dot_vh = bx * vhx + bz * vhz;
                                    if (b_up > n_up + 0.01f && vn_new > vn + 0.05f && b_dot_vh > n_dot_vh) {
                                        float *sep_vel_ptr = *(float **)(event + 0x40);
                                        cp[4] = bx * sign;
                                        cp[5] = by * sign;
                                        cp[6] = bz * sign;
                                        if (ptr_ok((uintptr_t)sep_vel_ptr)) {
                                            const float *wav = (const float *)(wbody + OFF_BODY_ANGVEL);
                                            float vpx = wlv[0] + (wav[1] * dz - wav[2] * dy);
                                            float vpy = wlv[1] + (wav[2] * dx - wav[0] * dz);
                                            float vpz = wlv[2] + (wav[0] * dy - wav[1] * dx);
                                            float old_sep = *sep_vel_ptr;
                                            float new_sep = vpx * bx + vpy * by + vpz * bz;
                                            if (isfinite(new_sep) && (!isfinite(old_sep) || new_sep > old_sep)) {
                                                *sep_vel_ptr = new_sep;
                                            }
                                        }
                                        anti_stubbed = 1;
                                        stub_back = -n_dot_vh;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    if ((g_tflow_on || g_chassis_skid_on) && other_invmass <= 0.0f && (other_layer == 1u || other_has_prop_103) &&
        eff_pen >= 0.16f * R && isfinite(cp[5])) {
        float sign_p = (bodyA == wbody) ? 1.0f : -1.0f;
        float ny_p = cp[5] * sign_p;
        uintptr_t cbody = *(const uintptr_t *)(wheel + OFF_WHEEL_CHASSIS_BODY);
        if (ptr_ok(cbody) && is_local_truck_chassis_body(cbody) && isfinite(ny_p)) {
            wheel_pit_record_hint(cbody, eff_pen / R, ny_p);
        }
    }

    orig_acc = *(float *)(listener + 0x24);
    base_tau = *(float *)(listener + 0x20);

    if (g_on[G_ASPHALT_SUPPORT] && other_layer == 1u && other_is_static_soil && base_tau > 0.0f &&
        base_tau < g_asphalt_soft_cap) {
        float boosted = base_tau * g_asphalt_soft_mult;
        if (boosted > g_asphalt_soft_cap) boosted = g_asphalt_soft_cap;
        base_tau = boosted;
        *(float *)(listener + 0x20) = base_tau;
        asphalt_boosted = 1;
    }

    max_pen = 0.0f;
    if (hf_contact && base_tau > 0.0f && base_tau <= 1.0f) {
        max_pen = eff_pen;
        prog_s = level_smoothstep(eff_pen / R, 0.10f, 0.25f);
        float rolling = base_tau;
        if (g_on[G_CORNER_SLIP] && !other_is_static_soil) {
            rolling = tire_soil_tau(wheel, wbody, base_tau, eff_pen / R, cp[5] * (bodyA == wbody ? 1.f : -1.f));
            if (is_pw && rolling < base_tau) tire_note_contact(1, 0);
        }
        *(float *)(listener + 0x20) = rolling + (1.0f - rolling) * prog_s;
    } else if (g_on[G_TIRE_PROG] && allow_mesh && base_tau > 0.0f && base_tau <= 1.0f) {
        const float *c2 = (const float *)(wbody + OFF_BODY_XFORM_C2);
        uintptr_t cmgr = *(const uintptr_t *)(event + 0x18);
        if (cp[7] < 0.0f) {
            float c_ax = fabsf(cp[4] * c2[0] + cp[5] * c2[1] + cp[6] * c2[2]);
            if (c_ax < 0.70f && -cp[7] > max_pen) max_pen = -cp[7];
        }
        if (ptr_ok(cmgr)) {
            uintptr_t vt = *(const uintptr_t *)cmgr;
            if (ptr_ok(vt)) {
                void *(__fastcall * get_cinst)(void *) = *(void *(__fastcall **)(void *))(vt + 0x88);
                if (ptr_ok((uintptr_t)get_cinst)) {
                    uintptr_t cinst = (uintptr_t)get_cinst((void *)cmgr);
                    if (ptr_ok(cinst)) {
                        uintptr_t atom = *(const uintptr_t *)(cinst + 0x20);
                        int hops = 0;
                        while (ptr_ok(atom) && hops < 8 && *(const uint16_t *)atom >= 0x1Fu) {
                            atom = *(const uintptr_t *)(atom + 0x18);
                            hops++;
                        }
                        if (ptr_ok(atom) && *(const uint16_t *)atom == 0x1Eu) {
                            uint16_t ncp = *(const uint16_t *)(atom + 4);
                            uint16_t pi;
                            if (ncp > 16u) ncp = 16u;
                            for (pi = 0; pi < ncp; pi++) {
                                const float *cpp = (const float *)(atom + 0x30 + (uintptr_t)pi * 32u);
                                if (cpp[7] < 0.0f) {
                                    float p_ax = fabsf(cpp[4] * c2[0] + cpp[5] * c2[1] + cpp[6] * c2[2]);
                                    if (p_ax < 0.70f && -cpp[7] > max_pen) max_pen = -cpp[7];
                                }
                            }
                        }
                    }
                }
            }
        }
        {
            float frac = max_pen / R;
            if (frac > g_tire_prog_start) {
                float span = g_tire_prog_full - g_tire_prog_start;
                float t, s;
                if (span < 0.02f) span = 0.02f;
                t = (frac - g_tire_prog_start) / span;
                if (t < 0.0f) t = 0.0f;
                if (t > 1.0f) t = 1.0f;
                s = t * t * (3.0f - 2.0f * t);
                prog_s = s;
                if (base_tau < 0.999f) {
                    float new_tau = base_tau + (1.0f - base_tau) * s * g_tire_prog_strength;
                    if (new_tau > 1.0f) new_tau = 1.0f;
                    *(float *)(listener + 0x20) = new_tau;
                }
                if (s > 0.5f) {
                    *(float *)(listener + 0x24) = ((s - 0.5f) * 2.0f) * g_tire_rim_stop_accel;
                }
            }
        }
    }

    uintptr_t probe = other_layer == 5 ? __atomic_load_n(&g_ice_probe, __ATOMIC_ACQUIRE) : 0;
    uintptr_t original = 0;
    unsigned input = 256;
    if (probe && sr_rd_i32(event, 0x20) == 0 && ((SrIceProbe)probe)(0, 0, NULL, 0, 0) &&
        offroad_prof_is_player_wheel(wbody)) {
        original = sr_rd_ptr(event, 0x30);
        if (ptr_ok(original)) input = sr_rd_u8(original, 18);
    }
    g_orig_soft_contact_cb(listener_p, event_p);
    if (g_enabled && (other_layer == 5 || other_layer == 6)) {
        uintptr_t fn = __atomic_load_n(&g_ice_load, __ATOMIC_ACQUIRE);
        if (fn && sr_rd_ptr(event, 0x28) == (uintptr_t)cp && offroad_prof_is_player_wheel(wbody))
            ((SrIceLoad)fn)(listener, other, sr_rd_ptr(event, 0x30), cp[1], bodyA == wbody ? cp[5] : -cp[5],
                            sr_rd_u32(event, 0x20));
    }
    unsigned native = input < 256 && original == sr_rd_ptr(event, 0x30) ? sr_rd_u8(original, 18) : 256;
    /* Havok finite impulse codes are logarithmic. Raise a shallow tread
     * contact by at most six codes (~1.49x), never convert to unlimited. */
    if (other_layer == 5 && sr_rd_i32(event, 0x20) == 0 && cp[7] <= 0 && cp[7] > -.20f * R &&
        cp[5] * (bodyA == wbody ? 1.f : -1.f) >= .7f) {
        uintptr_t fn = __atomic_load_n(&g_ice_support, __ATOMIC_ACQUIRE);
        unsigned char *props = (unsigned char *)sr_rd_ptr(event, 0x30);
        if (fn && ptr_ok((uintptr_t)props) && !(props[19] & 8) && props[18] && props[18] < 170 &&
            offroad_prof_is_player_wheel(wbody) && ((SrIceSupport)fn)(other)) {
            props[18] = (unsigned char)(props[18] > 164 ? 170 : props[18] + 6);
        }
    }
    if (native < 256) ((SrIceProbe)probe)(wbody, other, cp, (input << 8) | native, sr_rd_u8(original, 18));
    if (hf_contact) *(float *)(listener + 0x20) = base_tau;
    *(float *)(listener + 0x24) = orig_acc;

    if (other_invmass <= 0.0f) {
        unsigned char *wprops = *(unsigned char **)(event + 0x30);
        if (ptr_ok((uintptr_t)wprops)) {
            int is_terrain = (other_layer == 1u || other_has_prop_103);
            if (g_on[G_STATIC_SURF] && other_layer != 1u && !other_has_prop_103 && !other_is_static_soil) {
                uint32_t fric_bits = *(const uint32_t *)(other + 0xCC);
                uint32_t rest_bits = *(const uint32_t *)(other + 0xD0);
                if (g_static_surf_restitution_fix && rest_bits == 0x3ECCCCCDu && wprops[0x11] > 0u) {
                    float r_scaled = (float)wprops[0x11] * (g_static_surf_restitution / 0.40f);
                    wprops[0x11] = (unsigned char)clampf_s(r_scaled + 0.5f, 0.0f, 255.0f);
                }
                if (g_static_surf_friction_fix && fric_bits == 0x3F000000u && fabsf(cp[5]) >= 0.70f &&
                    g_ufloat8_from_float) {
                    float w_mu = *(const float *)(wbody + 0xCC);
                    if (isfinite(w_mu) && w_mu > 0.01f && w_mu < 20.0f) {
                        float mu_van = sqrtf(w_mu * 0.50f);
                        float mu_tgt = sqrtf(w_mu * g_static_surf_friction);
                        unsigned char f_u8 = 0u;
                        g_ufloat8_from_float(&f_u8, &mu_tgt);
                        if (f_u8 > 0u &&
                            ((mu_tgt > mu_van && f_u8 > wprops[0x10]) || (mu_tgt < mu_van && f_u8 < wprops[0x10]))) {
                            wprops[0x10] = f_u8;
                        }
                    }
                }
            }
            if (g_on[G_IMPACT_RESHAPE]) {
                wprops[0x11] = 0u;
            }
            {
                const float *c2 = (const float *)(wbody + OFF_BODY_XFORM_C2);
                float tread_pen = (cp[7] < 0.0f && isfinite(cp[7])) ? -cp[7] : 0.0f;
                int axial_ok = (isfinite(cp[4]) && isfinite(cp[5]) && isfinite(cp[6]) && isfinite(c2[0]) &&
                                isfinite(c2[1]) && isfinite(c2[2]));
                float n_axial = axial_ok ? fabsf(cp[4] * c2[0] + cp[5] * c2[1] + cp[6] * c2[2]) : 1.0f;
                if (is_terrain) {
                    if (g_on[G_IMPACT_RESHAPE]) {
                        if (n_axial < 0.70f && tread_pen >= 0.50f * R) {
                            wprops[0x12] = 0u;
                            hard_eject = 1;
                        }
                    }
                } else if (g_on[G_WHEEL_SOFT_CLAMP]) {
                    if (n_axial < 0.70f && tread_pen >= 0.40f * R) {
                        wprops[0x12] = 0u;
                        hard_eject = 1;
                    }
                }
            }
        }
    }

    if (g_event_log && (welded || anti_stubbed || hard_eject || prog_s > 0.30f) && g_tire_contact_log_count < 60) {
        LONGLONG now = (LONGLONG)GetTickCount64();
        LONGLONG prev = g_tire_contact_last_ms;
        if (now >= prev && (now - prev) >= 2000LL &&
            InterlockedCompareExchange64(&g_tire_contact_last_ms, now, prev) == prev) {
            LONG idx = InterlockedIncrement(&g_tire_contact_log_count) - 1;
            if (idx < 60) {
                float log_pen = (max_pen > 0.0f) ? max_pen : eff_pen;
                char line[224], *p = line;
                p = ps(p, "[TireContact] #");
                p = pu(p, (unsigned int)(idx + 1));
                p = ps(p, ": comp=");
                p = pf2(p, (log_pen / R) * 100.0f);
                p = ps(p, "%");
                if (asphalt_boosted) {
                    p = ps(p, " asph_tau=");
                    p = pf2(p, base_tau);
                }
                if (prog_s > 0.0f) {
                    p = ps(p, " prog=");
                    p = pf2(p, prog_s);
                }
                if (welded) {
                    p = ps(p, " seam_align=");
                    p = pf2(p, welded_align);
                }
                if (anti_stubbed) {
                    p = ps(p, " anti_stub=");
                    p = pf2(p, stub_back);
                }
                if (hard_eject) {
                    p = ps(p, " eject=1");
                }
                *p = 0;
                log_line(line);
            }
        }
    }
    if (is_pw) {
        offroad_prof_note_wheel_contact(anti_stubbed, stub_miss_sw, raw_cp_pen / R);
    }
}

TWK_HOOK_WRAP_VOID_FASTCALL(wheel_contact_hook, (void *listener_p, void *event_p), (listener_p, event_p))

static void wheel_toi_added_hook_impl(void *listener_p, void *event_p)
{
    uintptr_t listener = (uintptr_t)listener_p;
    uintptr_t event = (uintptr_t)event_p;
    int prof_on = g_offroad_prof;
    int baseline = twk_offroad_baseline_active();
    if (g_orig_wheel_added_cb) g_orig_wheel_added_cb(listener_p, event_p);
    if ((!g_on[G_IMPACT_RESHAPE] && !prof_on && !g_on[G_FALLEN_TREE]) || !ptr_ok(listener) || !ptr_ok(event)) return;
    {
        int ev_type = *(const int *)(event + 0x10);
        uintptr_t wheel, wbody, mgr, bodyA, bodyB, other;
        unsigned char *props;
        if (ev_type != 0 && !(prof_on && ev_type == 1)) return;
        wheel = *(const uintptr_t *)(listener + 0x98);
        if (!ptr_ok(wheel) || *(const uint8_t *)(wheel + OFF_WHEEL_STEER_DIS) != 0) return;
        wbody = *(const uintptr_t *)(wheel + OFF_WHEEL_WHEEL_BODY);
        props = *(unsigned char **)(event + 0x30);
        mgr = *(const uintptr_t *)(event + 0x40);
        if (!ptr_ok(wbody) || !ptr_ok(mgr)) return;
        if (!ev_type && !baseline && g_on[G_FALLEN_TREE] && fallen_tree_toi(wbody, event)) return;
        if (prof_on && offroad_prof_is_player_wheel(wbody)) {
            if (!ev_type) ride_event(wbody, RIDE_TOI_ADDED);
            if (ev_type == 1) {
                offroad_prof_note_wheel_toi(1, 0, 0.0f);
            } else {
                bodyA = *(const uintptr_t *)(mgr + 0xA0);
                bodyB = *(const uintptr_t *)(mgr + 0xA8);
                other = (bodyA == wbody) ? bodyB : ((bodyB == wbody) ? bodyA : 0);
                if (ptr_ok(other)) {
                    float other_im = *(const float *)(other + OFF_BODY_INV_MASS);
                    const float *wlv = (const float *)(wbody + OFF_BODY_LINVEL);
                    float wv2 = (isfinite(wlv[0]) && isfinite(wlv[1]) && isfinite(wlv[2]))
                                    ? (wlv[0] * wlv[0] + wlv[1] * wlv[1] + wlv[2] * wlv[2])
                                    : 0.0f;
                    float vn_spd = (wv2 > 0.0f && wv2 < 10000.0f) ? sqrtf(wv2) : 0.0f;
                    /* Only addToi can verify a forwarded heightfield. A layer-1
                     * callback alone also matches static meshes and seams. */
                    int bucket = (!isfinite(other_im) || other_im <= 0.0f) ? 1 : 2;
                    if (!g_orig_add_toi || !terrain_is_heightfield(other))
                        offroad_prof_note_wheel_toi(0, bucket, vn_spd);
                }
            }
        }
        if (baseline || !g_on[G_IMPACT_RESHAPE] || ev_type != 0 || !ptr_ok((uintptr_t)props)) return;
        bodyA = *(const uintptr_t *)(mgr + 0xA0);
        bodyB = *(const uintptr_t *)(mgr + 0xA8);
        other = (bodyA == wbody) ? bodyB : ((bodyB == wbody) ? bodyA : 0);
        if (!ptr_ok(other)) return;
        {
            float other_invmass = *(const float *)(other + OFF_BODY_INV_MASS);
            if (isfinite(other_invmass) && other_invmass <= 0.0f) {
                props[0x11] = 0u;
            }
        }
    }
}

TWK_HOOK_WRAP_VOID_FASTCALL(wheel_toi_added_hook, (void *listener_p, void *event_p), (listener_p, event_p))

static float highway_friction_hook_impl(void *wheel_p, float blend, float align_3d)
{
    uintptr_t wheel = (uintptr_t)wheel_p;
    float base_mu, align_2d;
    uintptr_t wbody;

    if (!ptr_ok(wheel)) return 1.0f;
    base_mu = *(const float *)(wheel + 0xA4);

    if (!(blend >= 0.0f))
        blend = 0.0f;
    else if (blend > 1.0f)
        blend = 1.0f;
    if (!(align_3d >= 0.0f))
        align_3d = 0.0f;
    else if (align_3d > 1.0f)
        align_3d = 1.0f;

    if (*(const uint8_t *)(wheel + OFF_WHEEL_STEER_DIS) != 0 || !(base_mu > 0.0f && base_mu < 100.0f)) {
        float t = align_3d * blend;
        if (!isfinite(base_mu)) return 1.0f;
        return (1.0f - t) * base_mu + t * 6.0f;
    }

    align_2d = align_3d;
    wbody = *(const uintptr_t *)(wheel + OFF_WHEEL_WHEEL_BODY);
    if (ptr_ok(wbody)) {
        const float *wlv = (const float *)(wbody + OFF_BODY_LINVEL);
        const float *wfwd = (const float *)(wheel + 0x148);
        const float *wup = (const float *)(wheel + 0x160);
        align_2d = twk_math_align_2d(wlv, wfwd, wup, align_3d);
    }

    return twk_math_highway_friction(base_mu, blend, align_2d, g_hwy_fric_peak_mult, g_hwy_fric_peak_cap,
                                     g_hwy_fric_slip_floor);
}

TWK_HOOK_WRAP_FASTCALL(float, highway_friction_hook, (void *wheel_p, float blend, float align_3d),
                       (wheel_p, blend, align_3d))
