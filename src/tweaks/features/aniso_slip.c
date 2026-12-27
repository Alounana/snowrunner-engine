#include "../tweaks_internal.h"

#define ANISO_WHEEL_CAP 64u
typedef struct __attribute__((aligned(64))) {
    volatile LONG seq;     /* even = stable, odd = writer updating */
    uintptr_t wbody_xform; /* wbody + 0x170 (matches queryIn+0x40 / +0x48) */
    uintptr_t truck;       /* owning TRUCK* */
    ULONGLONG last_ms;     /* staleness guard */
    float fwd[3];          /* unit wheel forward vector (world) */
    TireGrip grip;
    float air_s;
    unsigned char active; /* 1 = apply anisotropic override */
} AnisoWheelSlot;

typedef struct __attribute__((aligned(64))) {
    volatile LONG seq;
    unsigned int count;
    unsigned char idx[ANISO_WHEEL_CAP];
} AnisoActiveList;

static AnisoWheelSlot g_aniso_slots[ANISO_WHEEL_CAP];
static volatile LONG g_aniso_last_s_bits[ANISO_WHEEL_CAP] __attribute__((aligned(64)));
static AnisoActiveList g_aniso_active_list;
static volatile LONG g_aniso_write_lock __attribute__((aligned(64))) = 0;

float aniso_get_drift_steer_relief(uintptr_t cbody)
{
    if (!g_on[G_CORNER_SLIP] || !g_scout_drift_on || !cbody) return 0.0f;
    return twk_tctx_get_drift_relief(cbody, GetTickCount64());
}

static AnisoWheelSlot *aniso_find_or_alloc_slot(uintptr_t xform_key, uintptr_t truck, ULONGLONG now_ms)
{
    AnisoWheelSlot *slot = NULL;
    int hit = 0;
    LRU_FIND_OR_ALLOC(g_aniso_slots, ANISO_WHEEL_CAP, wbody_xform, last_ms, xform_key, slot, hit);
    (void)hit;
    (void)truck;
    (void)now_ms;
    return slot;
}

static void aniso_write_slot(AnisoWheelSlot *slot, uintptr_t xform_key, uintptr_t truck, ULONGLONG now_ms,
                             const float *fwd, TireGrip grip, float air_s)
{
    LONG s = slot->seq;
    __atomic_store_n(&slot->seq, s + 1, __ATOMIC_RELEASE);
    __asm__ volatile("" ::: "memory");
    slot->wbody_xform = xform_key;
    slot->truck = truck;
    slot->last_ms = now_ms;
    slot->fwd[0] = fwd[0];
    slot->fwd[1] = fwd[1];
    slot->fwd[2] = fwd[2];
    slot->grip = grip;
    slot->air_s = air_s;
    slot->active = air_s == 0 && grip.speed_weight * grip.blend > .0001f;
    __asm__ volatile("" ::: "memory");
    __atomic_store_n(&slot->seq, s + 2, __ATOMIC_RELEASE);
}

void corner_slip_aniso_step(TruckContext *ctx, const TruckFrameSnapshot *snap, GripReport *report)
{
    uintptr_t truck, action, chassis, cbody, beg_addr, end_addr;
    size_t n_total, i;
    const float *c0, *c1, *lv, *av;
    float c2[3], c2_len2;
    float v_fwd, v_lat_ch, spd_h, yaw_rate, slip_beta;
    float lat_tilt_sin, wr, roll_dc1y, raw_steer;
    int handbrake, bypass_truck;
    int32_t gear;
    unsigned char awd_on;
    float x_proj[32], x_min = 1e9f, x_max = -1e9f, x_mid = 0.0f;
    ULONGLONG now_ms;
    float min_mu_lat = 10.0f, min_s_seen = 1.0f;
    int any_active = 0;
    int step_aniso_skipped = 0;
    float throttle;
    const float *orig_bf_beg, *orig_bf_end;
    size_t n_orig_bf = 0;

    if (!g_on[G_CORNER_SLIP] || !g_orig_contact_build_jac || !ctx || !snap || !report || snap->is_trailer ||
        !snap->is_player || twk_offroad_baseline_active())
        return;
    truck = snap->truck;
    action = snap->action;
    if (!ptr_ok(truck) || !ptr_ok(action) || !snap->has_body) return;
    if ((snap->flags & 0x200u) == 0u || snap->is_remote != 0u) return;

    chassis = snap->chassis;
    cbody = snap->main_body;
    if (!ptr_ok(chassis) || !ptr_ok(cbody)) return;

    c0 = (const float *)(cbody + OFF_BODY_XFORM_C0);
    c1 = (const float *)(cbody + OFF_BODY_XFORM_C1);
    lv = (const float *)(cbody + OFF_BODY_LINVEL);
    av = (const float *)(cbody + OFF_BODY_ANGVEL);
    if (!isfinite(c0[0]) || !isfinite(c0[1]) || !isfinite(c0[2]) || !isfinite(c1[0]) || !isfinite(c1[1]) ||
        !isfinite(c1[2]) || !isfinite(lv[0]) || !isfinite(lv[1]) || !isfinite(lv[2]) || !isfinite(av[0]) ||
        !isfinite(av[1]) || !isfinite(av[2]))
        return;

    c2[0] = c0[1] * c1[2] - c0[2] * c1[1];
    c2[1] = c0[2] * c1[0] - c0[0] * c1[2];
    c2[2] = c0[0] * c1[1] - c0[1] * c1[0];
    c2_len2 = c2[0] * c2[0] + c2[1] * c2[1] + c2[2] * c2[2];
    if (c2_len2 < 0.04f) return;
    {
        float inv_c2 = 1.0f / sqrtf(c2_len2);
        c2[0] *= inv_c2;
        c2[1] *= inv_c2;
        c2[2] *= inv_c2;
    }

    v_fwd = lv[0] * c0[0] + lv[1] * c0[1] + lv[2] * c0[2];
    v_lat_ch = lv[0] * c2[0] + lv[1] * c2[1] + lv[2] * c2[2];
    spd_h = sqrtf(v_fwd * v_fwd + v_lat_ch * v_lat_ch);
    if (!isfinite(spd_h) || spd_h >= 100.0f) return;

    yaw_rate = av[0] * c1[0] + av[1] * c1[1] + av[2] * c1[2];
    slip_beta = atan2f(absf_s(v_lat_ch), (absf_s(v_fwd) > 1.0f) ? absf_s(v_fwd) : 1.0f);
    lat_tilt_sin = c0[2] * c1[0] - c0[0] * c1[2];
    wr = av[0] * c0[0] + av[1] * c0[1] + av[2] * c0[2];
    roll_dc1y = wr * lat_tilt_sin;

    raw_steer = *(const float *)((const unsigned char *)action + OFF_ACT_STEER_IN);
    if (!isfinite(raw_steer)) raw_steer = 0.0f;
    raw_steer = clampf_s(raw_steer, -1.0f, 1.0f);
    handbrake = (snap->handbrake != 0u);
    awd_on = snap->awd;
    gear = snap->gear;
    throttle = snap->throttle;
    bypass_truck = gear <= 0 || v_fwd <= 0 || c1[1] <= .60f || !isfinite(throttle) || !isfinite(snap->brake);

    orig_bf_beg = *(const float *const *)((const unsigned char *)action + 0x98);
    orig_bf_end = *(const float *const *)((const unsigned char *)action + 0xA0);
    if (ptr_ok((uintptr_t)orig_bf_beg) && ptr_ok((uintptr_t)orig_bf_end) && orig_bf_end > orig_bf_beg &&
        (((uintptr_t)orig_bf_end - (uintptr_t)orig_bf_beg) & 3u) == 0u) {
        n_orig_bf = (size_t)(orig_bf_end - orig_bf_beg);
    }

    beg_addr = snap->wheels_beg;
    end_addr = snap->wheels_end;
    if (!ptr_ok(beg_addr) || !ptr_ok(end_addr) || end_addr <= beg_addr || ((end_addr - beg_addr) & 7u) != 0u) return;
    n_total = (size_t)((end_addr - beg_addr) >> 3);
    if (n_total == 0 || n_total > 32u) return;

    now_ms = phys_now_ms();

    /* Collect axle longitudinal projection. */
    {
        const float *cpos = (const float *)(cbody + OFF_BODY_POS);
        for (i = 0; i < n_total; i++) {
            uintptr_t ent = *(const uintptr_t *)(beg_addr + i * 8u);
            uintptr_t w, wb;
            x_proj[i] = 0.0f;
            if (!ptr_ok(ent)) continue;
            w = *(const uintptr_t *)(ent + OFF_WMODEL_WHEEL);
            if (!ptr_ok(w)) continue;
            wb = *(const uintptr_t *)((const unsigned char *)w + OFF_WHEEL_WHEEL_BODY);
            if (ptr_ok(wb)) {
                const float *wp = (const float *)(wb + OFF_BODY_POS);
                float dx = wp[0] - cpos[0], dy = wp[1] - cpos[1], dz = wp[2] - cpos[2];
                float xp = dx * c0[0] + dy * c0[1] + dz * c0[2];
                x_proj[i] = xp;
                if (xp < x_min) x_min = xp;
                if (xp > x_max) x_max = xp;
            }
        }
        x_mid = 0.5f * (x_min + x_max);
    }

    TireMotion motion = { .speed = spd_h,
                          .forward = v_fwd,
                          .beta = slip_beta,
                          .yaw = yaw_rate,
                          .steer = raw_steer,
                          .throttle = throttle,
                          .brake = snap->brake,
                          .upright = c1[1],
                          .outward = -roll_dc1y,
                          .handbrake = handbrake,
                          .scout = g_scout_drift_on && twk_resolve_is_scout(ctx, chassis, now_ms) == 1 };
    float relief = 0;
    uint64_t seen = 0;
    spin_lock_acquire(&g_aniso_write_lock);
    for (i = 0; i < n_total; i++) {
        uintptr_t ent = sr_rd_ptr(beg_addr, i * 8u);
        if (!ptr_ok(ent)) continue;
        uintptr_t wheel = sr_rd_ptr(ent, OFF_WMODEL_WHEEL);
        if (!ptr_ok(wheel)) continue;
        uintptr_t wb = sr_rd_ptr(wheel, OFF_WHEEL_WHEEL_BODY);
        if (!ptr_ok(wb)) continue;
        uintptr_t key = wb + OFF_BODY_XFORM_C0;
        AnisoWheelSlot *slot = aniso_find_or_alloc_slot(key, truck, now_ms);
        int continuous = slot->wbody_xform == key && slot->truck == truck && now_ms >= slot->last_ms &&
                         now_ms - slot->last_ms <= 150;
        unsigned idx = (unsigned)(slot - g_aniso_slots);
        seen |= 1ULL << idx;
        if (trace_active()) {
            LONG bits = __atomic_exchange_n(&g_aniso_last_s_bits[idx], 0x3F800000, __ATOMIC_RELAXED);
            float last_ratio;
            memcpy(&last_ratio, &bits, sizeof(last_ratio));
            if (continuous && last_ratio > .01f && last_ratio < min_s_seen) min_s_seen = last_ratio;
        }
        float fwd[3] = { 1, 0, 0 };
        if (bypass_truck || sr_rd_u8(wheel, OFF_WHEEL_STEER_DIS) || sr_rd_u8(wheel, OFF_WHEEL_ON_ICE)) {
            aniso_write_slot(slot, key, truck, now_ms, fwd, (TireGrip){ 0 }, 0);
            continue;
        }
        if (!sr_rd_u8(wheel, OFF_WHEEL_GROUNDED)) {
            /* A washboard can unload a tire for a few ticks. Don't restart at
             * full grip on each ripple, and never publish an airborne override. */
            float air = (continuous ? slot->air_s : 0) + snap->dt;
            TireGrip saved = continuous && air > 0 && air < .10f ? slot->grip : (TireGrip){ 0 };
            aniso_write_slot(slot, key, truck, now_ms, fwd, saved, air);
            continue;
        }
        if (!tire_motion_sample(&motion, wheel, wb, fwd)) {
            step_aniso_skipped = 1;
            aniso_write_slot(slot, key, truck, now_ms, fwd, (TireGrip){ 0 }, 0);
            continue;
        }
        motion.front = x_proj[i] >= x_mid;
        uint8_t tq = sr_rd_u8(wheel, OFF_WHEEL_TQ_TYPE);
        motion.driven = tq == 1 || (tq == 2 && awd_on);
        motion.xml = motion.asphalt ? sr_rd_f32(wheel, 0xA4) : (i < n_orig_bf ? orig_bf_beg[i] : 2);
        TireGrip target = tire_grip_target(&motion);
        TireGrip grip = tire_grip_step(continuous ? slot->grip : (TireGrip){ 0 }, target, snap->dt);
        aniso_write_slot(slot, key, truck, now_ms, fwd, grip, 0);
        if (motion.asphalt)
            report->road++;
        else
            report->dirt++;
        report->angle = fmaxf(report->angle, motion.angle);
        report->spin = fmaxf(report->spin, motion.spin);
        float drift = grip.speed_weight * grip.drift;
        report->drift = fmaxf(report->drift, drift);
        if (!slot->active) continue;
        if (motion.scout) relief = fmaxf(relief, drift);
        any_active = 1;
        min_mu_lat = minf_s(min_mu_lat, grip.mu);
    }

    /* Update fast-skip active list & retire stale slots from deleted trucks. */
    {
        unsigned char tmp_idx[ANISO_WHEEL_CAP];
        unsigned int cnt = 0, list_changed = 0;
        for (i = 0; i < ANISO_WHEEL_CAP; i++) {
            if (g_aniso_slots[i].active || g_aniso_slots[i].grip.mu > 0) {
                if (seen & (1ULL << i)) {
                    if (!g_aniso_slots[i].active) continue;
                    tmp_idx[cnt++] = (unsigned char)i;
                } else {
                    LONG s = g_aniso_slots[i].seq;
                    __atomic_store_n(&g_aniso_slots[i].seq, s + 1, __ATOMIC_RELEASE);
                    __asm__ volatile("" ::: "memory");
                    g_aniso_slots[i].active = 0u;
                    g_aniso_slots[i].grip = (TireGrip){ 0 };
                    __asm__ volatile("" ::: "memory");
                    __atomic_store_n(&g_aniso_slots[i].seq, s + 2, __ATOMIC_RELEASE);
                }
            }
        }
        if (cnt != g_aniso_active_list.count) {
            list_changed = 1;
        } else {
            for (i = 0; i < cnt; i++) {
                if (g_aniso_active_list.idx[i] != tmp_idx[i]) {
                    list_changed = 1;
                    break;
                }
            }
        }
        if (list_changed) {
            LONG ls = g_aniso_active_list.seq;
            __atomic_store_n(&g_aniso_active_list.seq, ls + 1, __ATOMIC_RELEASE);
            __asm__ volatile("" ::: "memory");
            g_aniso_active_list.count = cnt;
            for (i = 0; i < cnt; i++)
                g_aniso_active_list.idx[i] = tmp_idx[i];
            __asm__ volatile("" ::: "memory");
            __atomic_store_n(&g_aniso_active_list.seq, ls + 2, __ATOMIC_RELEASE);
        }
        __atomic_store_n(&g_aniso_active_cnt, (LONG)cnt, __ATOMIC_RELEASE);
    }
    spin_lock_release(&g_aniso_write_lock);
    spin_lock_acquire(&ctx->lock);
    ctx->aniso.drift_relief = relief;
    ctx->aniso.last_ms = now_ms;
    spin_lock_release(&ctx->lock);

    if (step_aniso_skipped && g_offroad_prof && snap->is_player && !snap->is_remote && !snap->is_trailer) {
        offroad_prof_note_aniso_skip();
    }

    if (trace_active() && any_active && min_s_seen < 0.995f) {
        trace_record_slip(truck, min_mu_lat, min_s_seen);
    }
}

static int aniso_lookup_wheel(uintptr_t xform_a, uintptr_t xform_b, ULONGLONG now_ms, float *out_fwd,
                              TireGrip *out_grip, AnisoWheelSlot **out_slot)
{
    unsigned char local_idx[ANISO_WHEEL_CAP];
    unsigned int cnt = ANISO_WHEEL_CAP, k;
    int got_list = 0, tries;

    for (tries = 0; tries < 3; tries++) {
        LONG ls1 = __atomic_load_n(&g_aniso_active_list.seq, __ATOMIC_ACQUIRE);
        unsigned int lc;
        if ((ls1 & 1) != 0) continue;
        __asm__ volatile("" ::: "memory");
        lc = g_aniso_active_list.count;
        if (lc > ANISO_WHEEL_CAP) lc = ANISO_WHEEL_CAP;
        for (k = 0; k < lc; k++)
            local_idx[k] = g_aniso_active_list.idx[k];
        __asm__ volatile("" ::: "memory");
        if (ls1 == __atomic_load_n(&g_aniso_active_list.seq, __ATOMIC_RELAXED)) {
            cnt = lc;
            got_list = 1;
            break;
        }
    }

    for (k = 0; k < cnt; k++) {
        unsigned int idx = got_list ? (unsigned int)local_idx[k] : k;
        AnisoWheelSlot *sl = &g_aniso_slots[idx];
        LONG s1, s2;
        uintptr_t key;
        ULONGLONG lm;
        float f0, f1, f2;
        TireGrip grip;
        unsigned char act;

        s1 = __atomic_load_n(&sl->seq, __ATOMIC_ACQUIRE);
        if ((s1 & 1) != 0) continue;
        __asm__ volatile("" ::: "memory");
        key = sl->wbody_xform;
        if (key == 0 || (key != xform_a && key != xform_b)) continue;
        act = sl->active;
        lm = sl->last_ms;
        f0 = sl->fwd[0];
        f1 = sl->fwd[1];
        f2 = sl->fwd[2];
        grip = sl->grip;
        __asm__ volatile("" ::: "memory");
        s2 = __atomic_load_n(&sl->seq, __ATOMIC_RELAXED);
        if (s1 != s2 || !act) continue;
        if (now_ms < lm || (now_ms - lm) > 200ULL) continue;

        out_fwd[0] = f0;
        out_fwd[1] = f1;
        out_fwd[2] = f2;
        *out_grip = grip;
        *out_slot = sl;
        return (key == xform_a) ? 1 : 2;
    }
    return 0;
}

static void *contact_aniso_build_hook_impl(void *atom_p, void *query_in_p, unsigned char write_header, void **out_ptr)
{
    void *orig_out = out_ptr ? *out_ptr : NULL;
    uint64_t epoch = g_offroad_prof ? ride_frame_epoch() : UINT64_MAX;
    void *ret = g_orig_contact_build_jac(atom_p, query_in_p, write_header, out_ptr);
    const unsigned char *atom = (const unsigned char *)atom_p;
    const unsigned char *qin = (const unsigned char *)query_in_p;
    unsigned char *end, *blk = NULL;
    uintptr_t emitted, xform_a, xform_b;
    uint16_t num_pts, max_pts;
    uint8_t prop_stride;
    float fwd[3];
    TireGrip grip;
    AnisoWheelSlot *matched_slot = NULL;
    const float *accA, *accB, *other_acc;
    float eff_damping = 0.0f;
    int is_3d = 0, wheel_side = 0;

    if (!atom || !qin || !out_ptr || !*out_ptr || !orig_out) return ret;
    if (epoch != UINT64_MAX)
        ride_frame_build(epoch, (uintptr_t)atom, (uintptr_t)qin, write_header, (uintptr_t)orig_out,
                         (uintptr_t)*out_ptr);
    if (twk_offroad_baseline_active()) return ret;

    end = (unsigned char *)(*out_ptr);
    if ((uintptr_t)end <= (uintptr_t)orig_out) return ret;
    emitted = (uintptr_t)end - (uintptr_t)orig_out;
    if (emitted < 112u) return ret;

    mud_soft_fric_apply(atom, qin, (unsigned char *)orig_out, end, &eff_damping);

    if (!g_on[G_CORNER_SLIP] || __atomic_load_n(&g_aniso_active_cnt, __ATOMIC_ACQUIRE) <= 0) return ret;

    num_pts = *(const uint16_t *)(atom + 4);
    if (num_pts == 0 || num_pts > 64u) return ret;
    max_pts = *(const uint16_t *)(atom + 6);
    prop_stride = *(const uint8_t *)(atom + 10);
    if (max_pts < num_pts || prop_stride < 4u) return ret;

    xform_a = *(const uintptr_t *)(qin + 0x40);
    xform_b = *(const uintptr_t *)(qin + 0x48);
    {
        ULONGLONG now_ms = __atomic_load_n(&g_phys_tick_ms, __ATOMIC_RELAXED);
        if (now_ms == 0) now_ms = GetTickCount64();
        wheel_side = aniso_lookup_wheel(xform_a, xform_b, now_ms, fwd, &grip, &matched_slot);
    }
    if (wheel_side == 0) return ret;

    accA = *(const float *const *)(qin + 0x30);
    accB = *(const float *const *)(qin + 0x38);
    if (!accA || !accB) return ret;
    other_acc = (wheel_side == 1) ? accB : accA;
    if (!isfinite(other_acc[15]) || other_acc[15] > 1e-7f) return ret;

    if (emitted >= 160u) {
        unsigned char *blk27 = end - 160;
        if (blk27[0] == 27u && *(const uintptr_t *)(blk27 + 144) == (uintptr_t)(atom + 16)) {
            blk = blk27;
            is_3d = 1;
        }
    }
    if (!blk) {
        unsigned char *blk26 = end - 112;
        if (blk26[0] == 26u && *(const uintptr_t *)(blk26 + 104) == (uintptr_t)(atom + 16)) {
            blk = blk26;
            is_3d = 0;
        }
    }
    if (!blk) return ret;

    /* Preserve moving-surface / conveyor contacts untouched. */
    {
        const float *info = (const float *)(atom + 16);
        if (!(absf_s(info[6]) <= .005f && absf_s(info[7]) <= .005f)) return ret;
    }

    /* Reconstruct average contact position, normal, and total normal impulse N_sum. */
    {
        const float *pts = (const float *)(atom + 48);
        const unsigned char *props = atom + 48 + (size_t)max_pts * 32u;
        float px = 0.0f, py = 0.0f, pz = 0.0f;
        float nx = 0.0f, ny = 0.0f, nz = 0.0f;
        float N_sum = 0.0f, inv_npts, n2, inv_n;
        uint16_t i;
        float F_lon, inv_substeps, s;
        float t1[3], t2u[3], t2s[3], dot_fn, t1_len2, inv_t1;
        float rA[3], rB[3], invMassSum, damping;
        float wA1[3], wB1[3], angA1[3], angB1[3], K11;
        float wA2u[3], wB2u[3], angA2u[3], angB2u[3], angA2[3], angB2[3], K22u, K22, K12;
        float det, invDet_d, invK11_d, invK22_d, invK12_d;
        float *bf;

        for (i = 0; i < num_pts; i++) {
            const float *pt = pts + (size_t)i * 8u;
            px += pt[0];
            py += pt[1];
            pz += pt[2];
            nx += pt[4];
            ny += pt[5];
            nz += pt[6];
            N_sum += *(const float *)(props + (size_t)i * prop_stride);
        }
        if (!(N_sum > 1e-5f) || !isfinite(N_sum)) return ret;

        inv_npts = 1.0f / (float)num_pts;
        px *= inv_npts;
        py *= inv_npts;
        pz *= inv_npts;
        n2 = nx * nx + ny * ny + nz * nz;
        if (n2 < 1e-6f || !isfinite(n2)) return ret;
        inv_n = 1.0f / sqrtf(n2);
        nx *= inv_n;
        ny *= inv_n;
        nz *= inv_n;
        if (absf_s(ny) < 0.65f) return ret;

        bf = (float *)blk;
        F_lon = bf[is_3d ? 33 : 25];
        if (!(F_lon > 1e-6f) || !isfinite(F_lon)) return ret;

        inv_substeps = *(const float *)(qin + 0x18);
        if (!(inv_substeps > 0.005f && inv_substeps <= 1.0f) || !isfinite(inv_substeps)) return ret;

        s = tire_ellipse_ratio(grip, N_sum * inv_substeps, F_lon);
        if (!(s >= .20f && s < .9999f)) return ret;

        dot_fn = fwd[0] * nx + fwd[1] * ny + fwd[2] * nz;
        t1[0] = fwd[0] - dot_fn * nx;
        t1[1] = fwd[1] - dot_fn * ny;
        t1[2] = fwd[2] - dot_fn * nz;
        t1_len2 = t1[0] * t1[0] + t1[1] * t1[1] + t1[2] * t1[2];
        if (t1_len2 < 0.04f) return ret;
        inv_t1 = 1.0f / sqrtf(t1_len2);
        t1[0] *= inv_t1;
        t1[1] *= inv_t1;
        t1[2] *= inv_t1;

        t2u[0] = ny * t1[2] - nz * t1[1];
        t2u[1] = nz * t1[0] - nx * t1[2];
        t2u[2] = nx * t1[1] - ny * t1[0];
        t2s[0] = s * t2u[0];
        t2s[1] = s * t2u[1];
        t2s[2] = s * t2u[2];

        damping = (eff_damping > 0.0f) ? eff_damping : *(const float *)(qin + 0x24);
        if (!(damping > 0.0f) || !isfinite(damping)) return ret;

        rA[0] = px - accA[28];
        rA[1] = py - accA[29];
        rA[2] = pz - accA[30];
        rB[0] = px - accB[28];
        rB[1] = py - accB[29];
        rB[2] = pz - accB[30];
        invMassSum = accA[15] + accB[15];
        if (invMassSum < 1e-12f) invMassSum = 1e-12f;

        /* Row 1: t1 (unit longitudinal) */
        wA1[0] = rA[1] * t1[2] - rA[2] * t1[1];
        wA1[1] = rA[2] * t1[0] - rA[0] * t1[2];
        wA1[2] = rA[0] * t1[1] - rA[1] * t1[0];
        angA1[0] = wA1[0] * accA[16] + wA1[1] * accA[20] + wA1[2] * accA[24];
        angA1[1] = wA1[0] * accA[17] + wA1[1] * accA[21] + wA1[2] * accA[25];
        angA1[2] = wA1[0] * accA[18] + wA1[1] * accA[22] + wA1[2] * accA[26];

        wB1[0] = t1[1] * rB[2] - t1[2] * rB[1];
        wB1[1] = t1[2] * rB[0] - t1[0] * rB[2];
        wB1[2] = t1[0] * rB[1] - t1[1] * rB[0];
        angB1[0] = wB1[0] * accB[16] + wB1[1] * accB[20] + wB1[2] * accB[24];
        angB1[1] = wB1[0] * accB[17] + wB1[1] * accB[21] + wB1[2] * accB[25];
        angB1[2] = wB1[0] * accB[18] + wB1[1] * accB[22] + wB1[2] * accB[26];

        K11 = invMassSum + angA1[0] * angA1[0] * accA[12] + angA1[1] * angA1[1] * accA[13] +
              angA1[2] * angA1[2] * accA[14] + angB1[0] * angB1[0] * accB[12] + angB1[1] * angB1[1] * accB[13] +
              angB1[2] * angB1[2] * accB[14];

        /* Row 2: t2s = s * t2u (scaled lateral) */
        wA2u[0] = rA[1] * t2u[2] - rA[2] * t2u[1];
        wA2u[1] = rA[2] * t2u[0] - rA[0] * t2u[2];
        wA2u[2] = rA[0] * t2u[1] - rA[1] * t2u[0];
        angA2u[0] = wA2u[0] * accA[16] + wA2u[1] * accA[20] + wA2u[2] * accA[24];
        angA2u[1] = wA2u[0] * accA[17] + wA2u[1] * accA[21] + wA2u[2] * accA[25];
        angA2u[2] = wA2u[0] * accA[18] + wA2u[1] * accA[22] + wA2u[2] * accA[26];

        wB2u[0] = t2u[1] * rB[2] - t2u[2] * rB[1];
        wB2u[1] = t2u[2] * rB[0] - t2u[0] * rB[2];
        wB2u[2] = t2u[0] * rB[1] - t2u[1] * rB[0];
        angB2u[0] = wB2u[0] * accB[16] + wB2u[1] * accB[20] + wB2u[2] * accB[24];
        angB2u[1] = wB2u[0] * accB[17] + wB2u[1] * accB[21] + wB2u[2] * accB[25];
        angB2u[2] = wB2u[0] * accB[18] + wB2u[1] * accB[22] + wB2u[2] * accB[26];

        angA2[0] = s * angA2u[0];
        angA2[1] = s * angA2u[1];
        angA2[2] = s * angA2u[2];
        angB2[0] = s * angB2u[0];
        angB2[1] = s * angB2u[1];
        angB2[2] = s * angB2u[2];

        K22u = invMassSum + angA2u[0] * angA2u[0] * accA[12] + angA2u[1] * angA2u[1] * accA[13] +
               angA2u[2] * angA2u[2] * accA[14] + angB2u[0] * angB2u[0] * accB[12] + angB2u[1] * angB2u[1] * accB[13] +
               angB2u[2] * angB2u[2] * accB[14];
        K22 = (s * s) * K22u;
        K12 = s * (angA1[0] * angA2u[0] * accA[12] + angA1[1] * angA2u[1] * accA[13] + angA1[2] * angA2u[2] * accA[14] +
                   angB1[0] * angB2u[0] * accB[12] + angB1[1] * angB2u[1] * accB[13] + angB1[2] * angB2u[2] * accB[14]);

        det = K11 * K22 - K12 * K12;
        if (!(det > 1e-12f) || !isfinite(det)) return ret;

        invDet_d = damping / det;
        invK11_d = K22 * invDet_d;
        invK22_d = K11 * invDet_d;
        invK12_d = -K12 * invDet_d;

        /* Carry the bounded tangential correction into the new basis.
         * Clearing the old RHS on engagement caused a second grip step. */
        float rhs1 = 0, rhs2 = 0;
        for (int k = 0; k < 3; ++k) {
            float correction = bf[3] * bf[k] + bf[15] * bf[12 + k];
            rhs1 += correction * t1[k];
            rhs2 += correction * t2s[k];
        }
        if (!isfinite(rhs1) || !isfinite(rhs2) || !isfinite(invK11_d) || !isfinite(invK22_d) || !isfinite(invK12_d))
            return ret;
        bf[0] = t1[0];
        bf[1] = t1[1];
        bf[2] = t1[2];
        bf[3] = rhs1;
        bf[4] = angA1[0];
        bf[5] = angA1[1];
        bf[6] = angA1[2];
        bf[7] = damping / K11;
        bf[8] = angB1[0];
        bf[9] = angB1[1];
        bf[10] = angB1[2];
        bf[11] = invK11_d;

        bf[12] = t2s[0];
        bf[13] = t2s[1];
        bf[14] = t2s[2];
        bf[15] = rhs2;
        bf[16] = angA2[0];
        bf[17] = angA2[1];
        bf[18] = angA2[2];
        bf[19] = damping / K22;
        bf[20] = angB2[0];
        bf[21] = angB2[1];
        bf[22] = angB2[2];
        bf[23] = invK22_d;

        if (!is_3d) {
            bf[24] = invK12_d;
        } else {
            float spin_s = clampf_s(s, 0.25f, 1.0f);
            float inv_spin_s2 = 1.0f / (spin_s * spin_s);
            bf[24] *= spin_s;
            bf[25] *= spin_s;
            bf[26] *= spin_s;
            bf[27] *= inv_spin_s2;
            bf[28] *= spin_s;
            bf[29] *= spin_s;
            bf[30] *= spin_s;
            bf[32] = invK12_d;
        }

        /* Re-apply Havok's inline opcode tag in low byte of bf[0]. */
        bf[0] = bf[0] + 1.1920929e-7f;
        blk[0] = is_3d ? 27u : 26u;
        if (g_offroad_prof) tire_note_contact(0, 1 - s);

        if (trace_active()) {
            union {
                float f;
                LONG i;
            } su;
            unsigned int s_idx = (unsigned int)(matched_slot - g_aniso_slots);
            su.f = s;
            __atomic_store_n(&g_aniso_last_s_bits[s_idx], su.i, __ATOMIC_RELAXED);
        }
    }
    return ret;
}

TWK_HOOK_WRAP_FASTCALL(void *, contact_aniso_build_hook,
                       (void *atom_p, void *query_in_p, unsigned char write_header, void **out_ptr),
                       (atom_p, query_in_p, write_header, out_ptr))

void aniso_slip_reset(void)
{
    tire_drain_contacts(NULL);
    memset(g_aniso_slots, 0, sizeof(g_aniso_slots));
    memset((void *)g_aniso_last_s_bits, 0, sizeof(g_aniso_last_s_bits));
    memset(&g_aniso_active_list, 0, sizeof(g_aniso_active_list));
    g_aniso_write_lock = 0;
    g_aniso_active_cnt = 0;
}
