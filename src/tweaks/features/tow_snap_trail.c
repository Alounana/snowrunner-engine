#include "../tweaks_internal.h"

static volatile LONGLONG g_deb_last_ms = 0;

static void debris_impact_hook_impl(unsigned char *ev)
{
    float self_m, other_m, impact, old_impact, nx, ny, nz, n2, n_dot_v, abs_nv, m_ratio;
    if (!ev) return;
    other_m = *(const float *)(ev + 0x30);
    if (!isfinite(other_m) || !(other_m > 0.0f && other_m < g_debris_max_mass)) return;
    self_m = *(const float *)(ev + 0x2C);
    old_impact = *(const float *)(ev + 0x28);
    impact = old_impact;
    if (!isfinite(impact) || impact <= 0.0f) return;
    nx = *(const float *)(ev + 0x0C);
    ny = *(const float *)(ev + 0x10);
    nz = *(const float *)(ev + 0x14);
    n2 = nx * nx + ny * ny + nz * nz;
    if (!isfinite(n2) || n2 < 0.25f) return;
    n_dot_v =
        nx * (*(const float *)(ev + 0x18)) + ny * (*(const float *)(ev + 0x1C)) + nz * (*(const float *)(ev + 0x20));
    if (!isfinite(n_dot_v)) return;
    abs_nv = ((n_dot_v < 0.0f) ? -n_dot_v : n_dot_v) / sqrtf(n2);
    if (abs_nv < impact) impact = abs_nv;
    if (isfinite(self_m) && self_m > 1.0f) {
        m_ratio = other_m / self_m;
        if (m_ratio < 0.0f) m_ratio = 0.0f;
        if (m_ratio > 1.0f) m_ratio = 1.0f;
        if (other_m > 80.0f) {
            float min_r = clampf_s((other_m - 80.0f) / 170.0f, 0.0f, 1.0f) * 0.25f;
            if (m_ratio < min_r) m_ratio = min_r;
        }
        impact *= m_ratio;
    }
    *(float *)(ev + 0x28) = impact;
    if (g_offroad_prof && g_event_log) impact_trace_debris((uintptr_t)ev, self_m, other_m, old_impact, impact);
    if (g_event_log && old_impact > impact + 0.05f && g_debris_log_count < 32) {
        LONGLONG now = (LONGLONG)GetTickCount64();
        LONGLONG prev = g_deb_last_ms;
        if (now >= prev && (now - prev) >= 300LL && InterlockedCompareExchange64(&g_deb_last_ms, now, prev) == prev) {
            LONG idx = InterlockedIncrement(&g_debris_log_count) - 1;
            if (idx < 32) {
                char line[192], *p = line;
                p = ps(p, "[DebrisFix] #");
                p = pu(p, (unsigned int)(idx + 1));
                p = ps(p, ": selfM=");
                p = pf2(p, self_m);
                p = ps(p, " debrisM=");
                p = pf2(p, other_m);
                p = ps(p, " imp=");
                p = pf2(p, old_impact);
                p = ps(p, "->");
                p = pf2(p, impact);
                *p = 0;
                log_line(line);
            }
        }
    }
}

TWK_HOOK_WRAP_VOID(debris_impact_hook, (unsigned char *ev), (ev))

typedef struct {
    uintptr_t truck;
    float timer;
    float last_max_len;
    LONGLONG last_qpc;
} TowSnapSlot;
static TowSnapSlot g_tow_snap_slots[4];
static int g_tow_snap_cursor = 0;
static LARGE_INTEGER g_tow_snap_freq;
static volatile LONGLONG g_tow_snap_last_ms = 0;
static volatile LONG g_tow_snap_lock = 0;

static unsigned char tow_snap_grace_hook_impl(void *truck, float dist, float max_len, float slack)
{
    LARGE_INTEGER now;
    TowSnapSlot *slot = NULL;
    float dt;
    int i, emit_kind = 0;
    uintptr_t tp = (uintptr_t)truck;

    if (!isfinite(dist) || !isfinite(max_len) || !isfinite(slack)) return 0;
    if (ptr_ok(tp) && *(const unsigned char *)(tp + OFF_TRUCK_IS_TRAILER) != 0u) {
        float orig_slack = (g_tow_snap_mult > 0.01f) ? (slack / g_tow_snap_mult) : slack;
        return (dist > max_len + orig_slack) ? 1u : 0u;
    }
    if (g_tow_snap_freq.QuadPart == 0) QueryPerformanceFrequency(&g_tow_snap_freq);
    QueryPerformanceCounter(&now);

    spin_lock_acquire(&g_tow_snap_lock);
    for (i = 0; i < 4; i++) {
        if (g_tow_snap_slots[i].truck == tp) {
            slot = &g_tow_snap_slots[i];
            break;
        }
    }
    if (!slot) {
        for (i = 0; i < 4; i++) {
            if (g_tow_snap_slots[i].truck == 0) {
                slot = &g_tow_snap_slots[i];
                break;
            }
        }
        if (!slot) slot = &g_tow_snap_slots[(g_tow_snap_cursor++) & 3];
        slot->truck = tp;
        slot->timer = 0.0f;
        slot->last_max_len = max_len;
        slot->last_qpc = now.QuadPart;
    } else if (fabsf(max_len - slot->last_max_len) > 0.5f) {
        slot->timer = 0.0f;
        slot->last_max_len = max_len;
    } else {
        slot->last_max_len = max_len;
    }

    dt = (g_tow_snap_freq.QuadPart > 0)
             ? (float)((double)(now.QuadPart - slot->last_qpc) / (double)g_tow_snap_freq.QuadPart)
             : (1.0f / 60.0f);
    slot->last_qpc = now.QuadPart;
    if (!isfinite(dt) || dt > 0.5f) {
        slot->timer = 0.0f;
        dt = 1.0f / 60.0f;
    } else {
        if (dt < 0.0f) dt = 0.0f;
        if (dt > 0.1f) dt = 0.1f;
    }

    if (dist > max_len + fmaxf(15.0f, slack * 2.0f)) {
        slot->timer = 0.0f;
        emit_kind = 1;
    } else if (dist <= max_len + slack) {
        slot->timer -= dt * 2.0f;
        if (slot->timer < 0.0f) slot->timer = 0.0f;
        spin_lock_release(&g_tow_snap_lock);
        return 0;
    } else if (g_tow_snap_grace_time <= 0.001f) {
        spin_lock_release(&g_tow_snap_lock);
        return 1;
    } else {
        slot->timer += dt;
        if (slot->timer >= g_tow_snap_grace_time) {
            slot->timer = 0.0f;
            emit_kind = 2;
        }
    }
    spin_lock_release(&g_tow_snap_lock);

    if (emit_kind != 0) {
        if (g_event_log && g_tow_snap_log_count < 32) {
            LONGLONG ms = (LONGLONG)GetTickCount64();
            LONGLONG prev = g_tow_snap_last_ms;
            if (ms >= prev && (ms - prev) >= 300LL &&
                InterlockedCompareExchange64(&g_tow_snap_last_ms, ms, prev) == prev) {
                LONG idx = InterlockedIncrement(&g_tow_snap_log_count) - 1;
                if (idx < 32) {
                    char line[192], *p = line;
                    p = ps(p, "[TowSnap] #");
                    p = pu(p, (unsigned int)(idx + 1));
                    p = ps(p, emit_kind == 1 ? ": extreme dist=" : ": grace_snap dist=");
                    p = pf2(p, dist);
                    p = ps(p, " max=");
                    p = pf2(p, max_len);
                    p = ps(p, " slack=");
                    p = pf2(p, slack);
                    *p = 0;
                    log_line(line);
                }
            }
        }
        return 1;
    }
    return 0;
}

TWK_HOOK_WRAP(unsigned char, tow_snap_grace_hook, (void *truck, float dist, float max_len, float slack),
              (truck, dist, max_len, slack))

static uintptr_t g_tow_last_tower = 0;
static uintptr_t g_tow_last_towed = 0;
static LONGLONG g_tow_last_qpc = 0;
static LARGE_INTEGER g_tow_trail_freq;
static float g_tow_pts[64][2];
static int g_tow_head = 0;
static int g_tow_count = 0;
static volatile LONG g_tow_trail_lock = 0;

static void tow_steer_trail_hook_impl(void *tower, void *towed, const float *tower_xf, const float *towed_xf,
                                      float *out_dxz)
{
    float tx, tz, tfx, tfz, wx, wz, wfx, wfz, dx, dz, dist2, dot_fwd, gap;
    LARGE_INTEGER now;
    uintptr_t p_tower = (uintptr_t)tower, p_towed = (uintptr_t)towed;
    uintptr_t act;
    int rev = 0;

    if (!tower_xf || !towed_xf || !out_dxz) return;
    tx = tower_xf[12];
    tz = tower_xf[14];
    tfx = tower_xf[0];
    tfz = tower_xf[2];
    wx = towed_xf[12];
    wz = towed_xf[14];
    wfx = towed_xf[0];
    wfz = towed_xf[2];
    dx = tx - wx;
    dz = tz - wz;
    out_dxz[0] = dx;
    out_dxz[1] = dz;
    if (!isfinite(dx) || !isfinite(dz) || !isfinite(tfx) || !isfinite(tfz) || !isfinite(wfx) || !isfinite(wfz)) {
        return;
    }
    if ((ptr_ok(p_tower) && *(const unsigned char *)(p_tower + OFF_TRUCK_IS_TRAILER) != 0u) ||
        (ptr_ok(p_towed) && *(const unsigned char *)(p_towed + OFF_TRUCK_IS_TRAILER) != 0u)) {
        return;
    }

    if (g_tow_trail_freq.QuadPart == 0) QueryPerformanceFrequency(&g_tow_trail_freq);
    QueryPerformanceCounter(&now);

    spin_lock_acquire(&g_tow_trail_lock);
    gap = (g_tow_last_qpc != 0 && g_tow_trail_freq.QuadPart > 0)
              ? (float)((double)(now.QuadPart - g_tow_last_qpc) / (double)g_tow_trail_freq.QuadPart)
              : 10.0f;
    g_tow_last_qpc = now.QuadPart;

    dist2 = dx * dx + dz * dz;
    if (p_tower != g_tow_last_tower || p_towed != g_tow_last_towed || !isfinite(gap) || gap > 0.5f || dist2 > 1600.0f) {
        g_tow_last_tower = p_tower;
        g_tow_last_towed = p_towed;
        g_tow_head = 0;
        g_tow_count = 0;
    }

    dot_fwd = wfx * dx + wfz * dz;
    act = ptr_ok(p_tower) ? *(const uintptr_t *)((const unsigned char *)tower + OFF_TRUCK_ACTION) : 0;
    if (ptr_ok(act) && *(const int32_t *)(act + OFF_ACT_GEAR) < 0) rev = 1;
    if (dot_fwd < 0.0f || rev) {
        g_tow_head = 0;
        g_tow_count = 0;
        spin_lock_release(&g_tow_trail_lock);
        return;
    }

    if (g_tow_count == 0) {
        g_tow_pts[g_tow_head][0] = tx;
        g_tow_pts[g_tow_head][1] = tz;
        g_tow_head = (g_tow_head + 1) & 63;
        g_tow_count = 1;
    } else {
        int newest = (g_tow_head - 1 + 64) & 63;
        float px = g_tow_pts[newest][0], pz = g_tow_pts[newest][1];
        float sdx = tx - px, sdz = tz - pz;
        if (sdx * sdx + sdz * sdz >= 0.64f && (sdx * tfx + sdz * tfz) > 0.0f) {
            g_tow_pts[g_tow_head][0] = tx;
            g_tow_pts[g_tow_head][1] = tz;
            g_tow_head = (g_tow_head + 1) & 63;
            if (g_tow_count < 64) g_tow_count++;
        }
    }

    if (g_tow_count < 2) {
        spin_lock_release(&g_tow_trail_lock);
        return;
    }

    {
        int oldest = (g_tow_head - g_tow_count + 64) & 63;
        int best = 0, k;
        float best_d2 = 1e30f;
        float la2 = g_tow_trail_lookahead * g_tow_trail_lookahead;
        for (k = 0; k < g_tow_count; k++) {
            int idx_p = (oldest + k) & 63;
            float ex = g_tow_pts[idx_p][0] - wx, ez = g_tow_pts[idx_p][1] - wz;
            float d2 = ex * ex + ez * ez;
            if (d2 < best_d2) {
                best_d2 = d2;
                best = k;
            } else if (k > best && d2 > best_d2 * 1.25f) {
                break;
            }
        }
        g_tow_count -= best;
        oldest = (g_tow_head - g_tow_count + 64) & 63;
        for (k = 0; k < g_tow_count; k++) {
            int idx_p = (oldest + k) & 63;
            float ex = g_tow_pts[idx_p][0] - wx, ez = g_tow_pts[idx_p][1] - wz;
            if (ex * ex + ez * ez >= la2 && (ex * wfx + ez * wfz) > 0.0f) {
                out_dxz[0] = ex;
                out_dxz[1] = ez;
                break;
            }
        }
    }
    spin_lock_release(&g_tow_trail_lock);
}

TWK_HOOK_WRAP_VOID(tow_steer_trail_hook,
                   (void *tower, void *towed, const float *tower_xf, const float *towed_xf, float *out_dxz),
                   (tower, towed, tower_xf, towed_xf, out_dxz))

typedef struct {
    uintptr_t wheel;
    float acc;
    uint32_t last_seen;
} WheelDigSlot;
#define WHEEL_DIG_SLOTS 512u
static WheelDigSlot g_wheel_dig_slots[WHEEL_DIG_SLOTS];
static uint32_t g_wheel_dig_tick = 0;
static volatile LONG g_wheel_dig_lock = 0;

static void wheel_dig_fps_hook_impl(void *wheel_ptr, float dt)
{
    uintptr_t wheel = (uintptr_t)wheel_ptr;
    volatile uint16_t *pflags;
    uint16_t flags;
    WheelDigSlot *slot = NULL;
    unsigned int base = (unsigned int)((wheel >> 6) ^ (wheel >> 15)) & (WHEEL_DIG_SLOTS - 1u);
    unsigned int p, empty_i = WHEEL_DIG_SLOTS, lru_idx = base;
    float rate, period, clamped_dt;
    int do_log = 0;

    if (!ptr_ok(wheel)) return;
    pflags = (volatile uint16_t *)(wheel + 0x1D4);
    flags = *pflags;

    rate = g_wheel_dig_rate_hz;
    if (!isfinite(dt) || dt <= 0.0f || !isfinite(rate) || rate <= 0.0f) {
        (void)__sync_fetch_and_and(pflags, (uint16_t)0xFFFEu);
        return;
    }

#ifdef TWK_TEST_WHEEL_DIG
    extern void test_wheel_dig_before_lock(void *wheel);
    test_wheel_dig_before_lock(wheel_ptr);
#endif
    spin_lock_acquire(&g_wheel_dig_lock);
    /* Compare all eight timestamps from the same locked view. */
    uint32_t oldest = g_wheel_dig_slots[base].last_seen;
    g_wheel_dig_tick++;
    for (p = 0u; p < 8u; p++) {
        unsigned int idx = (base + p) & (WHEEL_DIG_SLOTS - 1u);
        WheelDigSlot *cur_s = &g_wheel_dig_slots[idx];
        if (cur_s->wheel == wheel) {
            slot = cur_s;
            break;
        }
        if (cur_s->wheel == 0u && empty_i == WHEEL_DIG_SLOTS) empty_i = idx;
        if (cur_s->last_seen < oldest) {
            oldest = cur_s->last_seen;
            lru_idx = idx;
        }
    }
    if (!slot) slot = &g_wheel_dig_slots[(empty_i < WHEEL_DIG_SLOTS) ? empty_i : lru_idx];
    if (slot->wheel != wheel) {
        slot->wheel = wheel;
        slot->acc = 0.0f;
    }
    slot->last_seen = g_wheel_dig_tick;

    period = 1.0f / rate;
    clamped_dt = (dt > 0.10f) ? 0.10f : dt;
    slot->acc += clamped_dt;
    if ((flags & 1u) == 0u) {
        if (slot->acc > period) slot->acc = period;
        spin_lock_release(&g_wheel_dig_lock);
        return;
    }

    if (slot->acc >= period) {
        slot->acc -= period;
        if (slot->acc > period) slot->acc = period;
        (void)__sync_fetch_and_and(pflags, (uint16_t)0xFFFEu);
    } else if (g_event_log && InterlockedCompareExchange(&g_wheel_dig_logged, 1, 0) == 0) {
        do_log = 1;
    }
    spin_lock_release(&g_wheel_dig_lock);
    if (do_log) {
        char buf[256], *pb = buf;
        pb = ps(pb, "[WheelDigFps] active rate=");
        pb = pf2(pb, rate);
        pb = ps(pb, "Hz frame_dt_ms=");
        pb = pf2(pb, dt * 1000.0f);
        *pb = 0;
        log_line(buf);
    }
}

TWK_HOOK_WRAP_VOID(wheel_dig_fps_hook, (void *wheel_ptr, float dt), (wheel_ptr, dt))

void tow_snap_trail_reset(void)
{
    g_deb_last_ms = 0;

    memset(g_tow_snap_slots, 0, sizeof(g_tow_snap_slots));
    g_tow_snap_cursor = 0;
    g_tow_snap_freq.QuadPart = 0;
    g_tow_snap_last_ms = 0;
    g_tow_snap_lock = 0;

    g_tow_last_tower = 0;
    g_tow_last_towed = 0;
    g_tow_last_qpc = 0;
    g_tow_trail_freq.QuadPart = 0;
    memset(g_tow_pts, 0, sizeof(g_tow_pts));
    g_tow_head = 0;
    g_tow_count = 0;
    g_tow_trail_lock = 0;

    memset(g_wheel_dig_slots, 0, sizeof(g_wheel_dig_slots));
    g_wheel_dig_tick = 0;
    g_wheel_dig_lock = 0;
}
