#include "coop_internal.h"

/* #2A In-flight ownership timeout tracking */
CoopOwnInflightSlot g_coop_own_inflight[COOP_OWN_INFLIGHT_CAP];
static volatile LONG g_coop_own_inflight_lock = 0;
volatile uint32_t g_coop_own_inflight_active = 0;
static ULONGLONG g_coop_own_sweep_last_ms = 0ULL;
static ULONGLONG g_coop_own_last_hitch_ms = 0ULL;

typedef struct {
    uint64_t eid;
    ULONGLONG cleared_ms;
    int used;
} CoopOwnClearedSlot;
#define COOP_OWN_CLEARED_CAP 16u
static CoopOwnClearedSlot g_coop_2a_cleared[COOP_OWN_CLEARED_CAP];
static unsigned int g_coop_2a_cleared_wr = 0u;
static volatile LONG g_coop_2a_cleared_lock = 0;

/* #2B Shared ownership hold debounce */
CoopOwnHoldSlot g_coop_own_hold[COOP_OWN_HOLD_CAP];
static volatile LONG g_coop_own_hold_lock = 0;
static uint64_t g_coop_own_hold_seq = 0ULL;

void coop_ownership_reset(void)
{
    memset(g_coop_own_inflight, 0, sizeof(g_coop_own_inflight));
    g_coop_own_inflight_lock = 0;
    g_coop_own_inflight_active = 0u;
    g_coop_own_sweep_last_ms = 0ULL;
    g_coop_own_last_hitch_ms = 0ULL;

    memset(g_coop_2a_cleared, 0, sizeof(g_coop_2a_cleared));
    g_coop_2a_cleared_wr = 0u;
    g_coop_2a_cleared_lock = 0;

    memset(g_coop_own_hold, 0, sizeof(g_coop_own_hold));
    g_coop_own_hold_lock = 0;
    g_coop_own_hold_seq = 0ULL;
}

static void coop_2a_record_cleared(uint64_t eid, ULONGLONG now_ms)
{
    unsigned int idx;
    spin_lock_acquire(&g_coop_2a_cleared_lock);
    idx = (g_coop_2a_cleared_wr++) & (COOP_OWN_CLEARED_CAP - 1u);
    g_coop_2a_cleared[idx].eid = eid;
    g_coop_2a_cleared[idx].cleared_ms = now_ms;
    g_coop_2a_cleared[idx].used = 1;
    spin_lock_release(&g_coop_2a_cleared_lock);
}

uint32_t coop_own_check_late_ack(uint64_t eid, ULONGLONG now_ms)
{
    unsigned int i;
    uint32_t late_ms = 0u;
    if (eid == 0ULL) return 0u;
    spin_lock_acquire(&g_coop_2a_cleared_lock);
    for (i = 0u; i < COOP_OWN_CLEARED_CAP; i++) {
        CoopOwnClearedSlot *s = &g_coop_2a_cleared[i];
        if (s->used && s->eid == eid) {
            if (now_ms >= s->cleared_ms && (now_ms - s->cleared_ms) <= 60000ULL) {
                ULONGLONG diff = now_ms - s->cleared_ms;
                late_ms = (diff == 0ULL) ? 1u : (uint32_t)diff;
            }
            s->used = 0;
            break;
        }
    }
    spin_lock_release(&g_coop_2a_cleared_lock);
    return late_ms;
}

static void coop_own_inflight_track_hook_impl(void *pol, void *client_obj, void *ent)
{
    uintptr_t pol_u = (uintptr_t)pol, cli_u = (uintptr_t)client_obj, ent_u = (uintptr_t)ent;
    uintptr_t slots_base, slots_end;
    size_t off_bytes;
    uint32_t peer_idx, peer_nonce;
    uint64_t eid;
    ULONGLONG now_ms;
    unsigned int i, free_idx = COOP_OWN_INFLIGHT_CAP, oldest_idx = 0u;
    ULONGLONG oldest_ts = ~0ULL;

    if (!ptr_ok(pol_u) || !ptr_ok(cli_u) || !ptr_ok(ent_u)) return;
    slots_base = *(const uintptr_t *)((const unsigned char *)pol_u + 8u);
    slots_end = *(const uintptr_t *)((const unsigned char *)pol_u + 16u);
    if (!ptr_ok(slots_base) || slots_end <= slots_base || cli_u < slots_base) return;
    off_bytes = (size_t)(cli_u - slots_base);
    if (off_bytes < 4u || ((off_bytes - 4u) % 220u) != 0u) return;
    peer_idx = (uint32_t)((off_bytes - 4u) / 220u);
    if (peer_idx >= 32u || ((slots_end - slots_base) / 220u) <= (size_t)peer_idx) return;
    peer_nonce = *(const uint32_t *)(slots_base + (size_t)peer_idx * 220u);
    if (peer_nonce == 0u) return;
    eid = *(const uint64_t *)((const unsigned char *)ent_u + 24u);
    now_ms = GetTickCount64();

    spin_lock_acquire(&g_coop_own_inflight_lock);
    for (i = 0u; i < COOP_OWN_INFLIGHT_CAP; i++) {
        CoopOwnInflightSlot *s = &g_coop_own_inflight[i];
        if (s->used) {
            if (s->pol == pol_u && s->peer_idx == peer_idx && s->ent == ent_u) {
                s->peer_nonce = peer_nonce;
                s->eid = eid;
                s->start_ms = now_ms;
                spin_lock_release(&g_coop_own_inflight_lock);
                return;
            }
            if (s->start_ms < oldest_ts) {
                oldest_ts = s->start_ms;
                oldest_idx = i;
            }
        } else if (free_idx == COOP_OWN_INFLIGHT_CAP) {
            free_idx = i;
        }
    }
    if (free_idx == COOP_OWN_INFLIGHT_CAP) free_idx = oldest_idx;
    g_coop_own_inflight[free_idx].used = 1;
    g_coop_own_inflight[free_idx].pol = pol_u;
    g_coop_own_inflight[free_idx].peer_idx = peer_idx;
    g_coop_own_inflight[free_idx].peer_nonce = peer_nonce;
    g_coop_own_inflight[free_idx].eid = eid;
    g_coop_own_inflight[free_idx].ent = ent_u;
    g_coop_own_inflight[free_idx].start_ms = now_ms;
    {
        uint32_t active = 0u;
        for (i = 0u; i < COOP_OWN_INFLIGHT_CAP; i++) {
            if (g_coop_own_inflight[i].used) active++;
        }
        __atomic_store_n(&g_coop_own_inflight_active, active, __ATOMIC_RELEASE);
    }
    spin_lock_release(&g_coop_own_inflight_lock);
}

unsigned int coop_own_timeout_sweep_pol(uintptr_t live_pol, uintptr_t rep_mgr_u, ULONGLONG now_ms)
{
    uintptr_t slots_base, slots_end, ctx, pool_beg, pool_end;
    size_t slot_cap;
    unsigned int i, rec_n = 0u;
    uint64_t rec_eids[COOP_OWN_INFLIGHT_CAP];
    uint32_t rec_peers[COOP_OWN_INFLIGHT_CAP];
    uint32_t active = 0u;
    uint32_t rtt_ms, rtt_floor, eff_ms;

    if (!g_on[G_COOP_NET] || g_coop_own_timeout_ms <= 0 || !ptr_ok(live_pol)) return 0u;
    rtt_ms = sr_coop_diag_get_smooth_rtt_ms();
    rtt_floor = (rtt_ms > 0u && 20u * rtt_ms > 10000u) ? (20u * rtt_ms) : 10000u;
    eff_ms = (uint32_t)g_coop_own_timeout_ms;
    if (eff_ms < rtt_floor) eff_ms = rtt_floor;
    if (eff_ms < 10000u) eff_ms = 10000u;
    if (eff_ms > 60000u) eff_ms = 60000u;
    slots_base = *(const uintptr_t *)((const unsigned char *)live_pol + 8u);
    slots_end = *(const uintptr_t *)((const unsigned char *)live_pol + 16u);
    ctx = *(const uintptr_t *)((const unsigned char *)live_pol + 32u);
    if (!ptr_ok(slots_base) || slots_end <= slots_base || !ptr_ok(ctx)) return 0u;
    if (rep_mgr_u != 0u && ctx != rep_mgr_u + 0x18u) return 0u;

    slot_cap = (size_t)((slots_end - slots_base) / 220u);
    pool_beg = *(const uintptr_t *)((const unsigned char *)ctx + 72u);
    pool_end = *(const uintptr_t *)((const unsigned char *)ctx + 80u);

    spin_lock_acquire(&g_coop_own_inflight_lock);
    for (i = 0u; i < COOP_OWN_INFLIGHT_CAP; i++) {
        CoopOwnInflightSlot *s = &g_coop_own_inflight[i];
        uintptr_t slot_entry, vec_ptr;
        int32_t cnt, k, found_k = -1;
        uint32_t e_idx, e_gen;

        if (!s->used) continue;
        if (s->pol != live_pol || (size_t)s->peer_idx >= slot_cap) {
            s->used = 0;
            continue;
        }
        slot_entry = slots_base + (size_t)s->peer_idx * 220u;
        if (*(const uint32_t *)slot_entry != s->peer_nonce) {
            s->used = 0;
            continue;
        }
        vec_ptr = *(const uintptr_t *)(slot_entry + 12u);
        cnt = *(const int32_t *)(slot_entry + 20u);
        if (cnt <= 0 || cnt > 4096 || !ptr_ok(vec_ptr)) {
            s->used = 0;
            continue;
        }
        for (k = 0; k < cnt; k++) {
            if (((const uintptr_t *)vec_ptr)[k] == s->ent) {
                found_k = k;
                break;
            }
        }
        if (found_k < 0) {
            s->used = 0;
            continue;
        }
        if (now_ms < s->start_ms || (now_ms - s->start_ms) < (ULONGLONG)eff_ms) {
            active++;
            continue;
        }

        e_idx = (uint32_t)s->eid;
        e_gen = (uint32_t)(s->eid >> 32);
        if (e_gen != 0u && ptr_ok(pool_beg) && pool_end > pool_beg &&
            ((size_t)(pool_end - pool_beg) >> 4) > (size_t)e_idx) {
            uintptr_t e_slot = pool_beg + (size_t)e_idx * 16u;
            if (*(const uint32_t *)e_slot == e_gen && *(const uintptr_t *)(e_slot + 4u) == s->ent && ptr_ok(s->ent)) {
                uint32_t *p_flags = (uint32_t *)(s->ent + 88u);
                if ((*p_flags & 2u) != 0u) {
                    *p_flags &= ~2u;
                    if (cnt - found_k - 1 > 0) {
                        memmove((void *)(vec_ptr + (size_t)found_k * 8u),
                                (const void *)(vec_ptr + (size_t)(found_k + 1) * 8u), (size_t)(cnt - found_k - 1) * 8u);
                    }
                    *(int32_t *)(slot_entry + 20u) = cnt - 1;
                    __atomic_fetch_add(&g_coop_2a_recovered, 1u, __ATOMIC_RELAXED);
                    if (rec_n < COOP_OWN_INFLIGHT_CAP) {
                        rec_eids[rec_n] = s->eid;
                        rec_peers[rec_n] = s->peer_idx;
                        rec_n++;
                    }
                }
            }
        }
        s->used = 0;
    }
    __atomic_store_n(&g_coop_own_inflight_active, active, __ATOMIC_RELEASE);
    spin_lock_release(&g_coop_own_inflight_lock);

    for (i = 0u; i < rec_n; i++) {
        coop_2a_record_cleared(rec_eids[i], now_ms);
    }

    if (g_event_log && rec_n > 0u) {
        for (i = 0u; i < rec_n; i++) {
            char buf[128], *p = buf;
            p = ps(p, "[CoopNetFix] #2A cleared stale TRANSFER_IN_FLIGHT eid=0x");
            p = px(p, (unsigned int)(rec_eids[i] >> 32), 8);
            p = px(p, (unsigned int)rec_eids[i], 8);
            p = ps(p, " peer=");
            p = pu(p, rec_peers[i]);
            *p = 0;
            coop_log_line(buf);
        }
    }
    return rec_n;
}

void coop_own_note_hitch_at(uint32_t gap_ms, ULONGLONG now_ms)
{
    unsigned int i;
    if (gap_ms < 1000u) return;
    if (gap_ms > 60000u) gap_ms = 60000u;
    spin_lock_acquire(&g_coop_own_inflight_lock);
    if (g_coop_own_last_hitch_ms != 0ULL && now_ms < g_coop_own_last_hitch_ms + 1000ULL) {
        spin_lock_release(&g_coop_own_inflight_lock);
        return;
    }
    g_coop_own_last_hitch_ms = now_ms;
    for (i = 0u; i < COOP_OWN_INFLIGHT_CAP; i++) {
        if (g_coop_own_inflight[i].used) {
            ULONGLONG shifted = g_coop_own_inflight[i].start_ms + (ULONGLONG)gap_ms;
            g_coop_own_inflight[i].start_ms = (shifted > now_ms) ? now_ms : shifted;
        }
    }
    spin_lock_release(&g_coop_own_inflight_lock);
}

void coop_own_note_hitch(uint32_t gap_ms)
{
    coop_own_note_hitch_at(gap_ms, GetTickCount64());
}

void coop_own_timeout_sweep(void *rep_mgr)
{
    ULONGLONG now_ms, prev_ms;
    uintptr_t live_pol;
    if (!g_on[G_COOP_NET] || g_coop_own_timeout_ms <= 0 || !g_coop_get_own_pol_fn) return;
    if (!ptr_ok((uintptr_t)rep_mgr)) return;
    if (__atomic_load_n(&g_coop_own_inflight_active, __ATOMIC_RELAXED) == 0u) return;
    now_ms = GetTickCount64();
    prev_ms = g_coop_own_sweep_last_ms;
    if (prev_ms != 0ULL && now_ms >= prev_ms && (now_ms - prev_ms) < 200ULL) {
        return;
    }
    g_coop_own_sweep_last_ms = now_ms;
    if (prev_ms != 0ULL && now_ms > prev_ms) {
        ULONGLONG gap = now_ms - prev_ms;
        if (gap >= 1500ULL && gap <= 60000ULL) {
            coop_own_note_hitch_at((uint32_t)gap, now_ms);
        }
    }
    live_pol = g_coop_get_own_pol_fn((unsigned char *)rep_mgr + 0xA0u);
    if (ptr_ok(live_pol)) {
        (void)coop_own_timeout_sweep_pol(live_pol, (uintptr_t)rep_mgr, now_ms);
    }
}

static void coop_own_acquire_hook_impl(void *ent, const void *id_owner, uint8_t is_local)
{
    uintptr_t ent_u = (uintptr_t)ent;
    unsigned int i, free_idx = COOP_OWN_HOLD_CAP, lru_idx = 0u;
    uint64_t lru_min = ~0ULL;

    if (!ptr_ok(ent_u)) return;
    if (is_local == 0u) {
        spin_lock_acquire(&g_coop_own_hold_lock);
        for (i = 0u; i < COOP_OWN_HOLD_CAP; i++) {
            if (g_coop_own_hold[i].used && g_coop_own_hold[i].ent == ent_u) {
                g_coop_own_hold[i].used = 0;
                break;
            }
        }
        spin_lock_release(&g_coop_own_hold_lock);
        return;
    }

    if (!ptr_ok((uintptr_t)id_owner)) return;
    {
        uint64_t eid = *(const uint64_t *)id_owner;
        ULONGLONG now_ms = GetTickCount64();
        spin_lock_acquire(&g_coop_own_hold_lock);
        g_coop_own_hold_seq++;
        for (i = 0u; i < COOP_OWN_HOLD_CAP; i++) {
            CoopOwnHoldSlot *s = &g_coop_own_hold[i];
            if (s->used) {
                if (s->ent == ent_u) {
                    s->eid = eid;
                    s->acquire_ms = now_ms;
                    s->lru_seq = g_coop_own_hold_seq;
                    spin_lock_release(&g_coop_own_hold_lock);
                    return;
                }
                if (s->lru_seq < lru_min) {
                    lru_min = s->lru_seq;
                    lru_idx = i;
                }
            } else if (free_idx == COOP_OWN_HOLD_CAP) {
                free_idx = i;
            }
        }
        if (free_idx == COOP_OWN_HOLD_CAP) free_idx = lru_idx;
        g_coop_own_hold[free_idx].used = 1;
        g_coop_own_hold[free_idx].ent = ent_u;
        g_coop_own_hold[free_idx].eid = eid;
        g_coop_own_hold[free_idx].acquire_ms = now_ms;
        g_coop_own_hold[free_idx].lru_seq = g_coop_own_hold_seq;
        spin_lock_release(&g_coop_own_hold_lock);
    }
}

static int coop_own_should_hold_hook_impl(void *ent)
{
    uintptr_t ent_u = (uintptr_t)ent;
    uint64_t eid;
    ULONGLONG now_ms;
    unsigned int i;
    int hold = 0;

    if (!g_on[G_COOP_NET] || g_coop_own_hold_ms <= 0 || !ptr_ok(ent_u)) return 0;
    eid = *(const uint64_t *)((const unsigned char *)ent_u + 24u);
    now_ms = GetTickCount64();

    spin_lock_acquire(&g_coop_own_hold_lock);
    for (i = 0u; i < COOP_OWN_HOLD_CAP; i++) {
        CoopOwnHoldSlot *s = &g_coop_own_hold[i];
        if (s->used && s->ent == ent_u && s->eid == eid) {
            if (now_ms >= s->acquire_ms && (now_ms - s->acquire_ms) < (ULONGLONG)g_coop_own_hold_ms) {
                s->lru_seq = ++g_coop_own_hold_seq;
                hold = 1;
            } else {
                s->used = 0;
            }
            break;
        }
    }
    spin_lock_release(&g_coop_own_hold_lock);
    if (hold) __atomic_fetch_add(&g_coop_2b_held, 1u, __ATOMIC_RELAXED);
    return hold;
}

COOP_HOOK_WRAP_VOID(coop_own_inflight_track_hook, (void *pol, void *client_obj, void *ent), (pol, client_obj, ent))
COOP_HOOK_WRAP_VOID(coop_own_acquire_hook, (void *ent, const void *id_owner, uint8_t is_local),
                    (ent, id_owner, is_local))
COOP_HOOK_WRAP(int, coop_own_should_hold_hook, (void *ent), (ent))
