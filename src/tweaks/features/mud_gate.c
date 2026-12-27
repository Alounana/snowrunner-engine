#include "../tweaks_internal.h"

#define MUD_GATE_WHEEL_CAP 128u
typedef struct __attribute__((aligned(64))) {
    volatile LONG seq;       /* even = stable, odd = writer updating */
    uintptr_t wheel;         /* TRUCK_WHEEL_PARAMS* */
    uintptr_t wbody_xform;   /* wbody + 0x170 (matches queryIn+0x40 / +0x48) */
    uintptr_t truck;         /* owning TRUCK* */
    ULONGLONG last_ms;       /* staleness guard */
    int32_t gear;            /* action + 0x74 */
    float brake;             /* current brake input */
    unsigned char handbrake; /* action + 0x48 */
    unsigned char engine_on; /* (truck + 0x768) & 1 */
    unsigned char active;    /* 1 = valid entry */
} MudGateWheelSlot;

typedef struct __attribute__((aligned(64))) {
    volatile LONG seq;
    unsigned int count;
    unsigned char idx[MUD_GATE_WHEEL_CAP];
} MudGateActiveList;

static MudGateWheelSlot g_mud_gate_slots[MUD_GATE_WHEEL_CAP];
static MudGateActiveList g_mud_gate_active_list;
static volatile LONG g_mud_gate_write_lock __attribute__((aligned(64))) = 0;
static volatile LONG g_mud_gate_active_cnt __attribute__((aligned(64))) = 0;

void mud_thrust_gate_update(const TruckFrameSnapshot *snap)
{
    uintptr_t beg_addr, end_addr, truck;
    size_t n_total, i;
    int32_t gear;
    unsigned char handbrake, engine_on;
    float brake;
    ULONGLONG now_ms;

    if (!g_on[G_MUD_THRUST_FIX] || !snap || !ptr_ok(snap->truck) || !ptr_ok(snap->action)) return;
    if (snap->is_remote != 0u || snap->is_trailer != 0u) return;

    truck = snap->truck;
    gear = snap->gear;
    handbrake = (snap->handbrake != 0u) ? 1u : 0u;
    engine_on = ((snap->flags & 1u) != 0u) ? 1u : 0u;
    brake = snap->brake;
    if (!isfinite(brake) || brake < 0.0f) brake = 0.0f;

    beg_addr = snap->wheels_beg;
    end_addr = snap->wheels_end;
    if (!ptr_ok(beg_addr) || !ptr_ok(end_addr) || end_addr <= beg_addr || ((end_addr - beg_addr) & 7u) != 0u) return;
    n_total = (size_t)((end_addr - beg_addr) >> 3);
    if (n_total == 0u || n_total > 32u) return;

    now_ms = snap->now_ms;
    spin_lock_acquire(&g_mud_gate_write_lock);
    for (i = 0; i < n_total; i++) {
        uintptr_t wmodel = *(const uintptr_t *)(beg_addr + i * 8u);
        uintptr_t wheel, wbody, xform_key = 0;
        MudGateWheelSlot *slot = NULL;
        int hit = 0;
        LONG s;

        if (!ptr_ok(wmodel)) continue;
        wheel = *(const uintptr_t *)(wmodel + OFF_WMODEL_WHEEL);
        if (!ptr_ok(wheel)) continue;
        wbody = *(const uintptr_t *)((const unsigned char *)wheel + OFF_WHEEL_WHEEL_BODY);
        if (ptr_ok(wbody)) xform_key = wbody + OFF_BODY_XFORM_C0;

        LRU_FIND_OR_ALLOC(g_mud_gate_slots, MUD_GATE_WHEEL_CAP, wheel, last_ms, wheel, slot, hit);
        (void)hit;
        s = slot->seq;
        __atomic_store_n(&slot->seq, s + 1, __ATOMIC_RELEASE);
        __asm__ volatile("" ::: "memory");
        slot->wheel = wheel;
        slot->wbody_xform = xform_key;
        slot->truck = truck;
        slot->last_ms = now_ms;
        slot->gear = gear;
        slot->brake = brake;
        slot->handbrake = handbrake;
        slot->engine_on = engine_on;
        slot->active = 1u;
        __asm__ volatile("" ::: "memory");
        __atomic_store_n(&slot->seq, s + 2, __ATOMIC_RELEASE);
    }

    {
        unsigned char tmp_idx[MUD_GATE_WHEEL_CAP];
        unsigned int cnt = 0, list_changed = 0;
        for (i = 0; i < MUD_GATE_WHEEL_CAP; i++) {
            if (g_mud_gate_slots[i].active) {
                if (now_ms >= g_mud_gate_slots[i].last_ms && (now_ms - g_mud_gate_slots[i].last_ms) <= 500ULL) {
                    tmp_idx[cnt++] = (unsigned char)i;
                } else {
                    LONG s = g_mud_gate_slots[i].seq;
                    __atomic_store_n(&g_mud_gate_slots[i].seq, s + 1, __ATOMIC_RELEASE);
                    __asm__ volatile("" ::: "memory");
                    g_mud_gate_slots[i].active = 0u;
                    __asm__ volatile("" ::: "memory");
                    __atomic_store_n(&g_mud_gate_slots[i].seq, s + 2, __ATOMIC_RELEASE);
                }
            }
        }
        if (cnt != g_mud_gate_active_list.count) {
            list_changed = 1;
        } else {
            for (i = 0; i < cnt; i++) {
                if (g_mud_gate_active_list.idx[i] != tmp_idx[i]) {
                    list_changed = 1;
                    break;
                }
            }
        }
        if (list_changed) {
            LONG ls = g_mud_gate_active_list.seq;
            __atomic_store_n(&g_mud_gate_active_list.seq, ls + 1, __ATOMIC_RELEASE);
            __asm__ volatile("" ::: "memory");
            g_mud_gate_active_list.count = cnt;
            for (i = 0; i < cnt; i++)
                g_mud_gate_active_list.idx[i] = tmp_idx[i];
            __asm__ volatile("" ::: "memory");
            __atomic_store_n(&g_mud_gate_active_list.seq, ls + 2, __ATOMIC_RELEASE);
        }
        __atomic_store_n(&g_mud_gate_active_cnt, (LONG)cnt, __ATOMIC_RELEASE);
    }
    spin_lock_release(&g_mud_gate_write_lock);
}

static unsigned int mud_gate_read_active_list(unsigned char *local_idx, int *out_got_list)
{
    unsigned int k;
    int tries;
    for (tries = 0; tries < 3; tries++) {
        LONG ls1 = __atomic_load_n(&g_mud_gate_active_list.seq, __ATOMIC_ACQUIRE);
        unsigned int lc;
        if ((ls1 & 1) != 0) continue;
        __asm__ volatile("" ::: "memory");
        lc = g_mud_gate_active_list.count;
        if (lc > MUD_GATE_WHEEL_CAP) lc = MUD_GATE_WHEEL_CAP;
        for (k = 0; k < lc; k++)
            local_idx[k] = g_mud_gate_active_list.idx[k];
        __asm__ volatile("" ::: "memory");
        if (ls1 == __atomic_load_n(&g_mud_gate_active_list.seq, __ATOMIC_RELAXED)) {
            if (out_got_list) *out_got_list = 1;
            return lc;
        }
    }
    if (out_got_list) *out_got_list = 0;
    return MUD_GATE_WHEEL_CAP;
}

static int mud_thrust_dir_allow_hook_impl(void *wheel_ptr)
{
    uintptr_t wheel = (uintptr_t)wheel_ptr;
    float smooth_w;
    ULONGLONG now_ms;
    unsigned char local_idx[MUD_GATE_WHEEL_CAP];
    unsigned int cnt, k;
    int got_list;

    if (!g_on[G_MUD_THRUST_FIX] || twk_offroad_baseline_active() || !ptr_ok(wheel)) return 1;
    if (((const unsigned char *)wheel_ptr)[OFF_WHEEL_STEER_DIS] != 0u) return 1;
    smooth_w = *(const float *)((const unsigned char *)wheel_ptr + OFF_WHEEL_ANGVEL);
    if (!isfinite(smooth_w)) return 1;
    if (__atomic_load_n(&g_mud_gate_active_cnt, __ATOMIC_ACQUIRE) <= 0) return 1;

    now_ms = phys_now_ms();
    got_list = 0;
    cnt = mud_gate_read_active_list(local_idx, &got_list);

    for (k = 0; k < cnt; k++) {
        unsigned int idx = got_list ? (unsigned int)local_idx[k] : k;
        const MudGateWheelSlot *sl;
        if (idx >= MUD_GATE_WHEEL_CAP) continue;
        sl = &g_mud_gate_slots[idx];
        LONG s1, s2;
        uintptr_t wkey;
        ULONGLONG lm;
        int32_t gear;
        float brk;
        unsigned char hb, eng, act;

        s1 = __atomic_load_n(&sl->seq, __ATOMIC_ACQUIRE);
        if ((s1 & 1) != 0) continue;
        __asm__ volatile("" ::: "memory");
        wkey = sl->wheel;
        if (wkey != wheel) continue;
        act = sl->active;
        lm = sl->last_ms;
        gear = sl->gear;
        brk = sl->brake;
        hb = sl->handbrake;
        eng = sl->engine_on;
        __asm__ volatile("" ::: "memory");
        s2 = __atomic_load_n(&sl->seq, __ATOMIC_RELAXED);
        if (s1 != s2 || !act) return 1;
        if (now_ms < lm || (now_ms - lm) > 200ULL) return 1;

        {
            int block = 0;
            if (!eng || hb != 0u || brk > 0.15f || gear == 0)
                block = 1;
            else if (gear > 0 && smooth_w < 0.0f)
                block = 1;
            else if (gear < 0 && smooth_w > 0.0f)
                block = 1;

            if (block) {
                if (g_event_log) {
                    LONG n = InterlockedIncrement(&g_mud_gate_log_count);
                    if (n <= 16) {
                        char buf[192], *p = buf;
                        p = ps(p, "[MudDirFix] #");
                        p = pu(p, (unsigned int)n);
                        p = ps(p, " blocked mud thrust gear=");
                        if (gear < 0) {
                            *p++ = '-';
                            p = pu(p, (unsigned int)(-gear));
                        } else {
                            p = pu(p, (unsigned int)gear);
                        }
                        p = ps(p, " smooth_w=");
                        p = pf2(p, smooth_w);
                        p = ps(p, " hb=");
                        p = pu(p, (unsigned int)hb);
                        p = ps(p, " brk=");
                        p = pf2(p, brk);
                        *p = 0;
                        log_line(buf);
                    }
                }
                return 0;
            }
            return 1;
        }
    }
    return 1;
}

TWK_HOOK_WRAP_FASTCALL(int, mud_thrust_dir_allow_hook, (void *wheel_ptr), (wheel_ptr))

static int mud_soft_fric_lookup_xform(uintptr_t xform_a, uintptr_t xform_b, ULONGLONG now_ms)
{
    unsigned char local_idx[MUD_GATE_WHEEL_CAP];
    unsigned int cnt, k;
    int got_list = 0;
    if ((xform_a == 0 && xform_b == 0) || __atomic_load_n(&g_mud_gate_active_cnt, __ATOMIC_ACQUIRE) <= 0) return 0;
    cnt = mud_gate_read_active_list(local_idx, &got_list);
    for (k = 0; k < cnt; k++) {
        unsigned int idx = got_list ? (unsigned int)local_idx[k] : k;
        const MudGateWheelSlot *sl;
        if (idx >= MUD_GATE_WHEEL_CAP) continue;
        sl = &g_mud_gate_slots[idx];
        LONG s1, s2;
        uintptr_t key;
        ULONGLONG lm;
        unsigned char act;

        s1 = __atomic_load_n(&sl->seq, __ATOMIC_ACQUIRE);
        if ((s1 & 1) != 0) continue;
        __asm__ volatile("" ::: "memory");
        key = sl->wbody_xform;
        if (key == 0 || (key != xform_a && key != xform_b)) continue;
        act = sl->active;
        lm = sl->last_ms;
        __asm__ volatile("" ::: "memory");
        s2 = __atomic_load_n(&sl->seq, __ATOMIC_RELAXED);
        if (s1 != s2 || !act) continue;
        if (now_ms < lm || (now_ms - lm) > 200ULL) continue;
        return (key == xform_a) ? 1 : 2;
    }
    return 0;
}

void mud_soft_fric_apply(const unsigned char *atom, const unsigned char *qin, unsigned char *orig_out,
                         unsigned char *end, float *out_eff_damping)
{
    uintptr_t emitted, xform_a, xform_b;
    float damping;
    const float *accA, *accB, *other_acc;
    unsigned char *blk = NULL;
    float *bf;
    int wheel_side, is_3d = 0;
    ULONGLONG now_ms;

    *out_eff_damping = 0.0f;
    if (!g_on[G_MUD_THRUST_FIX] || twk_offroad_baseline_active()) return;
    if (g_mud_fric_rhs_cap <= 0.0f && g_mud_fric_tau_floor <= 0.01f) return;
    if (__atomic_load_n(&g_mud_gate_active_cnt, __ATOMIC_ACQUIRE) <= 0) return;

    damping = *(const float *)(qin + 0x24);
    if (!isfinite(damping) || damping <= 1e-4f || damping >= 0.99f) return;

    emitted = (uintptr_t)end - (uintptr_t)orig_out;
    if (emitted < 112u) return;

    xform_a = *(const uintptr_t *)(qin + 0x40);
    xform_b = *(const uintptr_t *)(qin + 0x48);
    now_ms = phys_now_ms();
    wheel_side = mud_soft_fric_lookup_xform(xform_a, xform_b, now_ms);
    if (wheel_side == 0) return;

    accA = *(const float *const *)(qin + 0x30);
    accB = *(const float *const *)(qin + 0x38);
    if (!accA || !accB) return;
    other_acc = (wheel_side == 1) ? accB : accA;
    if (!isfinite(other_acc[15]) || other_acc[15] > 1e-7f) return;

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
    if (!blk) return;

    bf = (float *)blk;
    if (g_mud_fric_tau_floor > 0.01f && damping < g_mud_fric_tau_floor) {
        float target_tau = (g_mud_fric_tau_floor > 1.0f) ? 1.0f : g_mud_fric_tau_floor;
        float sc = target_tau / damping;
        bf[7] *= sc;
        bf[11] *= sc;
        bf[19] *= sc;
        bf[23] *= sc;
        if (is_3d) {
            bf[27] *= sc;
            bf[32] *= sc;
        } else {
            bf[24] *= sc;
        }
        *out_eff_damping = target_tau;
    }

    if (g_mud_fric_rhs_cap > 0.0f) {
        float r1 = bf[3], r2 = bf[15];
        if (isfinite(r1) && isfinite(r2)) {
            float r2_sq = r1 * r1 + r2 * r2;
            float cap = g_mud_fric_rhs_cap;
            if (r2_sq > cap * cap) {
                float r_mag = sqrtf(r2_sq);
                float sc = cap / r_mag;
                bf[3] = r1 * sc;
                bf[15] = r2 * sc;
                if (g_event_log) {
                    LONG n = InterlockedIncrement(&g_mud_rhs_log_count);
                    if (n <= 12) {
                        char buf[160], *p = buf;
                        p = ps(p, "[MudSoftFric] #");
                        p = pu(p, (unsigned int)n);
                        p = ps(p, " clamped rhs=");
                        p = pf2(p, r_mag);
                        p = ps(p, "->");
                        p = pf2(p, cap);
                        p = ps(p, " tau=");
                        p = pf2(p, damping);
                        *p = 0;
                        log_line(buf);
                    }
                }
            }
        }
    }
}

void mud_gate_reset(void)
{
    memset(g_mud_gate_slots, 0, sizeof(g_mud_gate_slots));
    memset(&g_mud_gate_active_list, 0, sizeof(g_mud_gate_active_list));
    g_mud_gate_write_lock = 0;
    g_mud_gate_active_cnt = 0;
}
