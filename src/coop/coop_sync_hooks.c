#include "coop_internal.h"

static float coop_trailer_stiff_hook_impl(const unsigned char *model_state, const uintptr_t *v184_ptr,
                                          float orig_factor)
{
    float v_tgt = 0.0f, v_body = 0.0f, v, fmin, fmax, t;

    if (!g_on[G_COOP_SYNC] || !g_coop_trailer_stiff_fix) return orig_factor;
    fmin = g_coop_trailer_stiff_min;
    fmax = g_coop_trailer_stiff_max;
    if (!isfinite(fmin) || !isfinite(fmax)) return orig_factor;
    if (fmin < 0.05f) fmin = 0.05f;
    if (fmax < fmin) fmax = fmin;

    if (ptr_ok((uintptr_t)model_state)) {
        int32_t vel_cnt = *(const int32_t *)(model_state + 24u);
        uintptr_t vel_arr = *(const uintptr_t *)(model_state + 16u);
        if (vel_cnt > 0 && ptr_ok(vel_arr)) {
            const float *lv = (const float *)vel_arr;
            float vx = lv[0], vy = lv[1], vz = lv[2];
            if (isfinite(vx) && isfinite(vy) && isfinite(vz)) {
                float mag = sqrtf(vx * vx + vy * vy + vz * vz);
                if (isfinite(mag) && mag < 100.0f) v_tgt = mag;
            }
        }
    }
    if (ptr_ok((uintptr_t)v184_ptr)) {
        uintptr_t arr = *v184_ptr;
        if (ptr_ok(arr)) {
            uintptr_t body0 = *(const uintptr_t *)(arr + 8u);
            if (ptr_ok(body0)) {
                const float *bv = (const float *)(body0 + 0x230u);
                float bx = bv[0], by = bv[1], bz = bv[2];
                if (isfinite(bx) && isfinite(by) && isfinite(bz)) {
                    float mag = sqrtf(bx * bx + by * by + bz * bz);
                    if (isfinite(mag) && mag < 100.0f) v_body = mag;
                }
            }
        }
    }

    v = (v_tgt > v_body) ? v_tgt : v_body;
    if (v <= 0.3f) return fmin;
    if (v >= 5.0f) return fmax;
    t = (v - 0.3f) / 4.7f;
    return fmin + t * (fmax - fmin);
}

static int coop_lerp_constr_state(const unsigned char *ca, const unsigned char *cb, unsigned char *co, float t)
{
    int32_t na = *(const int32_t *)(ca + 0x18);
    int32_t nb = *(const int32_t *)(cb + 0x18);
    int32_t no = *(const int32_t *)(co + 0x18);
    uintptr_t pa_u, pb_u, po_u;
    const float *pa, *pb;
    float *po;
    float one_m_t;
    int32_t i;
    int updated = 0;

    if (na <= 0 || na != nb || na != no || na > 256) return 0;
    pa_u = *(const uintptr_t *)(ca + 0x10);
    pb_u = *(const uintptr_t *)(cb + 0x10);
    po_u = *(const uintptr_t *)(co + 0x10);
    if (!ptr_ok(pa_u) || !ptr_ok(pb_u) || !ptr_ok(po_u)) return 0;
    pa = (const float *)pa_u;
    pb = (const float *)pb_u;
    po = (float *)po_u;
    one_m_t = 1.0f - t;
    for (i = 0; i < na; i++) {
        float va = pa[i], vb = pb[i];
        if (isfinite(va) && isfinite(vb) && fabsf(vb - va) < 5.0f) {
            po[i] = one_m_t * va + t * vb;
            updated++;
        }
    }
    return updated;
}

static const unsigned char *coop_find_addon(const unsigned char *arr, int32_t n, int32_t type, int32_t slot,
                                            int32_t target_occ)
{
    int32_t i, occ = 0;
    for (i = 0; i < n; i++) {
        const unsigned char *e = arr + (size_t)i * 0xA8u;
        if (*(const int32_t *)(e + 0x40) == type && *(const int32_t *)(e + 0x44) == slot) {
            if (occ == target_occ) return e;
            occ++;
        }
    }
    return NULL;
}

static void coop_truck_interp_hook_impl(const unsigned char *a, const unsigned char *b, unsigned char *out, float t,
                                        float dt)
{
    int32_t na, nb, no, io;
    uintptr_t pa_u, pb_u, po_u;
    const unsigned char *pa, *pb;
    unsigned char *po;
    int addons_done = 0, constr_done = 0;

    if (!g_on[G_COOP_SYNC] || !g_coop_interp_ms_fn || !g_coop_copy_ms_fn || !g_coop_free_arr_fn) return;
    if (!ptr_ok((uintptr_t)a) || !ptr_ok((uintptr_t)b) || !ptr_ok((uintptr_t)out)) return;
    if (*(const uint32_t *)a == 0u || *(const uint32_t *)b == 0u ||
        *(const uint32_t *)(a + 4) != *(const uint32_t *)(b + 4))
        return;
    if (!isfinite(t) || !isfinite(dt) || dt <= 1e-6f || dt > 1.0f) return;

    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    if (t >= 0.9999f) return;

    constr_done += coop_lerp_constr_state(a + 0x68, b + 0x68, out + 0x68, t);

    na = *(const int32_t *)(a + 0xC0);
    nb = *(const int32_t *)(b + 0xC0);
    no = *(const int32_t *)(out + 0xC0);
    if (na > 0 && nb > 0 && no > 0 && na <= 64 && nb <= 64 && no <= 64) {
        pa_u = *(const uintptr_t *)(a + 0xB8);
        pb_u = *(const uintptr_t *)(b + 0xB8);
        po_u = *(const uintptr_t *)(out + 0xB8);
        if (ptr_ok(pa_u) && ptr_ok(pb_u) && ptr_ok(po_u)) {
            uint32_t cargo_slot_mask = 0u;
            int cargo_bad_slot = 0, cargo_bad_dup = 0;
            int32_t bad_slot_val = 0;
            pa = (const unsigned char *)pa_u;
            pb = (const unsigned char *)pb_u;
            po = (unsigned char *)po_u;
            for (io = 0; io < no; io++) {
                unsigned char *ao = po + (size_t)io * 0xA8u;
                int32_t type = *(const int32_t *)(ao + 0x40);
                int32_t slot = *(const int32_t *)(ao + 0x44);
                int32_t occ = 0, k;
                const unsigned char *aa, *ab;
                int32_t fa, fb, fo, sa, sb, so;

                if (slot < -1 || slot >= 16) {
                    cargo_bad_slot = 1;
                    bad_slot_val = slot;
                } else if (slot >= 0) {
                    uint32_t bit = 1u << (uint32_t)slot;
                    if (cargo_slot_mask & bit) {
                        cargo_bad_dup = 1;
                        bad_slot_val = slot;
                    }
                    cargo_slot_mask |= bit;
                }

                for (k = 0; k < io; k++) {
                    const unsigned char *prev = po + (size_t)k * 0xA8u;
                    if (*(const int32_t *)(prev + 0x40) == type && *(const int32_t *)(prev + 0x44) == slot) occ++;
                }
                aa = coop_find_addon(pa, na, type, slot, occ);
                ab = coop_find_addon(pb, nb, type, slot, occ);
                if (!aa || !ab) continue;

                fa = *(const int32_t *)(aa + 0x08);
                fb = *(const int32_t *)(ab + 0x08);
                fo = *(const int32_t *)(ao + 0x08);
                sa = *(const int32_t *)(aa + 0x18);
                sb = *(const int32_t *)(ab + 0x18);
                so = *(const int32_t *)(ao + 0x18);
                if (fa > 0 && fa == fb && fa == fo && fa <= 256 && sa >= 0 && sa == sb && sa == so && sa <= 256) {
                    __attribute__((aligned(16))) unsigned char tmp_ms[40];
                    memset(tmp_ms, 0, sizeof(tmp_ms));
                    g_coop_interp_ms_fn(tmp_ms, aa, ab, t, dt);
                    g_coop_copy_ms_fn(ao, tmp_ms);
                    *(int32_t *)(tmp_ms + 0x18) = 0;
                    g_coop_free_arr_fn(tmp_ms + 0x10, 8u);
                    *(int32_t *)(tmp_ms + 0x08) = 0;
                    g_coop_free_arr_fn(tmp_ms + 0x00, 8u);
                    addons_done++;
                }
                constr_done += coop_lerp_constr_state(aa + 0x68, ab + 0x68, ao + 0x68, t);
            }
            if ((cargo_bad_slot || cargo_bad_dup) && sr_coop_diag_should_record(COOP_DOM_TXCAP, COOP_SEV_ANOM)) {
                ULONGLONG now_ms = GetTickCount64();
                sr_coop_diag_stat_cargo_bad();
                if (now_ms >= g_dp_cargo_bad_ts + 2000ULL) {
                    char kv[96], *kp = kv;
                    uint32_t pl[6] = { (uint32_t)bad_slot_val,  (uint32_t)no, (uint32_t)cargo_bad_slot,
                                       (uint32_t)cargo_bad_dup, 0u,           0u };
                    g_dp_cargo_bad_ts = now_ms;
                    kp = ps(kp, "slot=");
                    kp = pu(kp, (unsigned int)bad_slot_val);
                    kp = ps(kp, " oob=");
                    kp = pu(kp, (unsigned int)cargo_bad_slot);
                    kp = ps(kp, " dup=");
                    kp = pu(kp, (unsigned int)cargo_bad_dup);
                    *kp = 0;
                    sr_coop_diag_emit(COOP_DOM_TXCAP, E_CARGO_SLOT_BAD, COOP_SEV_ANOM, COOP_EVF_KNOWN_BUG, 0u,
                                      (uint32_t)bad_slot_val, (uint32_t)no, kv, COOP_PFMT_I32, pl);
                }
            }
        }
    }

    if (g_event_log && (addons_done > 0 || constr_done > 0) &&
        InterlockedCompareExchange(&g_coop_interp_logged, 1, 0) == 0) {
        char buf[256], *p = buf;
        uint32_t skips = g_coop_drive_skips;
        p = ps(p, "[CoopSync] remote truck interp active: addons=");
        p = pu(p, (unsigned int)addons_done);
        p = ps(p, " constr=");
        p = pu(p, (unsigned int)constr_done);
        p = ps(p, " drive_skips=");
        p = pu(p, skips);
        p = ps(p, " delay_ms=");
        p = pu(p, (unsigned int)g_coop_interp_delay_ms);
        *p = 0;
        coop_log_line(buf);
    }
}

static void coop_remote_brake_unlock_hook_impl(uintptr_t truck)
{
    uintptr_t begin, end;
    unsigned int i, count, unlocked = 0;
    if (!g_on[G_COOP_SYNC] || !g_coop_pin_is_enabled_fn || !g_coop_pin_disable_fn) return;
    if (!ptr_ok(truck)) return;
    begin = *(const uintptr_t *)(truck + OFF_TRUCK_WHEELS_BEG);
    end = *(const uintptr_t *)(truck + OFF_TRUCK_WHEELS_END);
    if (!ptr_ok(begin) || end <= begin || ((end - begin) & 7u) != 0u || (end - begin) > 64u * 8u) return;
    count = (unsigned int)((end - begin) >> 3);
    for (i = 0; i < count; i++) {
        uintptr_t wmodel = *(const uintptr_t *)(begin + (uintptr_t)i * 8u);
        uintptr_t wheel, pin;
        unsigned char tmp = 0;
        unsigned char *res;
        if (!ptr_ok(wmodel)) continue;
        wheel = *(const uintptr_t *)(wmodel + OFF_WMODEL_WHEEL);
        if (!ptr_ok(wheel)) continue;
        pin = *(const uintptr_t *)(wheel + 0x108);
        if (!ptr_ok(pin)) continue;
        res = g_coop_pin_is_enabled_fn((void *)pin, &tmp);
        if (res && *res != 0u) {
            g_coop_pin_disable_fn((void *)pin);
            unlocked++;
        }
    }
    if (g_event_log && unlocked > 0u && InterlockedCompareExchange(&g_coop_brake_unlock_logged, 1, 0) == 0) {
        char buf[192], *p = buf;
        p = ps(p, "[CoopSync] unlocked stale remote ground-pin constraints: wheels=");
        p = pu(p, unlocked);
        *p = 0;
        coop_log_line(buf);
    }
}

COOP_HOOK_WRAP(float, coop_trailer_stiff_hook,
               (const unsigned char *model_state, const uintptr_t *v184_ptr, float orig_factor),
               (model_state, v184_ptr, orig_factor))
COOP_HOOK_WRAP_VOID(coop_truck_interp_hook,
                    (const unsigned char *a, const unsigned char *b, unsigned char *out, float t, float dt),
                    (a, b, out, t, dt))
COOP_HOOK_WRAP_VOID(coop_remote_brake_unlock_hook, (uintptr_t truck), (truck))
