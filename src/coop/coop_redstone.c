#include "coop_internal.h"

volatile int32_t *g_rs_cong_ping = NULL, *g_rs_cong_min_ms = NULL, *g_rs_cong_rate = NULL;
volatile int32_t *g_rs_desired_rate = NULL;
const volatile int32_t *g_rs_max_pkts = NULL;
volatile int32_t *g_rs_drop_min_active = NULL, *g_rs_drop_recv_ms = NULL;
const volatile int32_t *g_rs_payload_sz = NULL;
const volatile int32_t *g_rs_hipri_est_bw = NULL;
const volatile int32_t *g_rs_discard_ancient_thr = NULL;
const uintptr_t *g_rs_clock_slot = NULL;
PFN_RsClockNow g_rs_clock_fn = NULL;

/* An override owns a value only while the same address still holds our last write. */
typedef struct {
    volatile int32_t *addr;
    int32_t baseline, written;
} RsOverride;

static struct {
    RsOverride ping, min_ms, cong_rate, desired_rate, drop_active, drop_recv;
} g_rs_owned;

void coop_redstone_reset(void)
{
    g_rs_cong_ping = NULL;
    g_rs_cong_min_ms = NULL;
    g_rs_cong_rate = NULL;
    g_rs_desired_rate = NULL;
    g_rs_max_pkts = NULL;
    g_rs_drop_min_active = NULL;
    g_rs_drop_recv_ms = NULL;
    g_rs_payload_sz = NULL;
    g_rs_hipri_est_bw = NULL;
    g_rs_discard_ancient_thr = NULL;
    g_rs_clock_slot = NULL;
    g_rs_clock_fn = NULL;
    memset(&g_rs_owned, 0, sizeof(g_rs_owned));
}

/* ------------------------------------------------------------------ */
/* Redstone CVar read-only diagnostics                                */
/* ------------------------------------------------------------------ */
static void rs_resolve_disp32(unsigned char *base, unsigned int img, unsigned char *disp_ptr, volatile int32_t **out)
{
    int32_t d;
    unsigned char *tgt;
    coop_m_copy(&d, disp_ptr, 4);
    tgt = disp_ptr + 4 + d;
    if (image_ok(base, img, tgt, 4)) *out = (volatile int32_t *)(void *)tgt;
}

static void rs_resolve_disp32_ro(unsigned char *base, unsigned int img, unsigned char *disp_ptr,
                                 const volatile int32_t **out)
{
    int32_t d;
    unsigned char *tgt;
    coop_m_copy(&d, disp_ptr, 4);
    tgt = disp_ptr + 4 + d;
    if (image_ok(base, img, tgt, 4)) *out = (const volatile int32_t *)(void *)tgt;
}

unsigned char *coop_rs_find_unique(unsigned char *text, SIZE_T tlen, const char *pat_str)
{
    Pat pat;
    unsigned char *hit = NULL;
    if (!pat_parse(pat_str, &pat)) return NULL;
    if (pat_find(&pat, text, tlen, &hit) != 1) return NULL;
    return hit;
}

void locate_redstone_cvars(unsigned char *base, unsigned int img)
{
    unsigned char *text = NULL, *hit;
    SIZE_T tlen = 0;

    g_rs_cong_ping = NULL;
    g_rs_cong_min_ms = NULL;
    g_rs_cong_rate = NULL;
    g_rs_desired_rate = NULL;
    g_rs_max_pkts = NULL;
    g_rs_drop_min_active = NULL;
    g_rs_drop_recv_ms = NULL;
    g_rs_payload_sz = NULL;
    g_rs_hipri_est_bw = NULL;
    g_rs_discard_ancient_thr = NULL;
    g_rs_clock_slot = NULL;
    g_rs_clock_fn = NULL;
    if (!text_range(base, &text, &tlen)) return;

    hit = coop_rs_find_unique(text, tlen, "66 0F 6E 05 ?? ?? ?? ?? 45 8B 86 70 1A 24 00 41 8B D0");
    if (hit) {
        rs_resolve_disp32(base, img, hit + 4, &g_rs_cong_ping);
        if (image_ok(base, img, hit + 0x4C, 6) && hexcmp(hit + 0x33, "3b05", 2) && hexcmp(hit + 0x4C, "8b35", 2)) {
            rs_resolve_disp32(base, img, hit + 0x33 + 2, &g_rs_cong_min_ms);
            rs_resolve_disp32(base, img, hit + 0x4C + 2, &g_rs_cong_rate);
        }
    }
    hit = coop_rs_find_unique(text, tlen, "C7 44 C7 F0 0D 00 00 00 8B 05 ?? ?? ?? ?? 85 C0 41 0F 48 C7");
    if (hit) rs_resolve_disp32(base, img, hit + 10, &g_rs_desired_rate);

    hit = coop_rs_find_unique(text, tlen, "0F B6 BD B0 01 00 00 44 3B 2D ?? ?? ?? ?? 0F 84 1F 02 00 00");
    if (hit) rs_resolve_disp32_ro(base, img, hit + 10, &g_rs_max_pkts);

    hit = coop_rs_find_unique(text, tlen, "3B 1D ?? ?? ?? ?? 0F 8C E5 03 00 00 44 3B 35 ?? ?? ?? ?? 0F 8C D8 03 00 00");
    if (hit) {
        rs_resolve_disp32(base, img, hit + 2, &g_rs_drop_min_active);
        rs_resolve_disp32(base, img, hit + 15, &g_rs_drop_recv_ms);
    }
    hit = coop_rs_find_unique(text, tlen, "44 38 3D ?? ?? ?? ?? 8B 1D ?? ?? ?? ?? 74 20 48 63 47 6C");
    if (hit) rs_resolve_disp32_ro(base, img, hit + 9, &g_rs_payload_sz);

    hit = coop_rs_find_unique(
        text, tlen,
        "8B 05 ?? ?? ?? ?? 44 89 7C 24 20 4C 89 7C 24 28 0F 10 44 24 20 8D 04 C5 00 00 00 00 89 87 9C 12 00 00");
    if (hit) rs_resolve_disp32_ro(base, img, hit + 2, &g_rs_hipri_est_bw);

    hit = coop_rs_find_unique(text, tlen,
                              "2B 05 ?? ?? ?? ?? 3B F0 0F 8D 60 0D 00 00 E8 ?? ?? ?? ?? 84 C0 75 7E 49 8D 7D 60");
    if (hit) rs_resolve_disp32_ro(base, img, hit + 2, &g_rs_discard_ancient_thr);

    hit = coop_rs_find_unique(text, tlen,
                              "41 39 47 1C 74 2C 41 38 87 A4 00 00 00 75 23 48 8B 3D ?? ?? ?? ?? 38 47 2A 74 05 8B 47 "
                              "08 EB 05 E8 ?? ?? ?? ?? 2B 47 10 41 3B 47 20");
    if (hit) {
        int32_t d_clk = 0, d_fn = 0;
        unsigned char *tgt_clk, *tgt_fn;
        coop_m_copy(&d_clk, hit + 18, 4);
        tgt_clk = hit + 22 + d_clk;
        if (image_ok(base, img, tgt_clk, 8)) g_rs_clock_slot = (const uintptr_t *)(void *)tgt_clk;
        coop_m_copy(&d_fn, hit + 33, 4);
        tgt_fn = hit + 37 + d_fn;
        if (image_ok(base, img, tgt_fn, 8)) g_rs_clock_fn = (PFN_RsClockNow)(void *)tgt_fn;
    }
}

static int rs_read_setting(const volatile int32_t *ptr)
{
    if (!ptr_ok((uintptr_t)ptr) || !sr_mem_is_rw((uintptr_t)ptr, sizeof(*ptr))) return -1;
    return __atomic_load_n(ptr, __ATOMIC_RELAXED);
}

static char *rs_val_append(char *p, const volatile int32_t *ptr, int writable)
{
    int32_t v;
    if (!ptr_ok((uintptr_t)ptr) || (writable && !sr_mem_is_rw((uintptr_t)ptr, sizeof(*ptr)))) {
        *p++ = '?';
        return p;
    }
    v = __atomic_load_n(ptr, __ATOMIC_RELAXED);
    if (v < 0) {
        *p++ = '-';
        return pu(p, (unsigned int)(-(int64_t)v));
    }
    return pu(p, (unsigned int)v);
}

void sync_redstone_diag_meta(void)
{
    CoopDiagRedstoneMeta meta;
    meta.ping_ms = rs_read_setting(g_rs_cong_ping);
    meta.min_time_ms = rs_read_setting(g_rs_cong_min_ms);
    meta.cong_rate = rs_read_setting(g_rs_cong_rate);
    meta.desired_rate = rs_read_setting(g_rs_desired_rate);
    meta.max_pkt = g_rs_max_pkts ? (int)*g_rs_max_pkts : -1;
    meta.drop_active_ms = rs_read_setting(g_rs_drop_min_active);
    meta.drop_recv_ms = rs_read_setting(g_rs_drop_recv_ms);
    meta.payload_size = g_rs_payload_sz ? (int)*g_rs_payload_sz : -1;
    meta.hipri_est_bw = g_rs_hipri_est_bw ? (int)*g_rs_hipri_est_bw : -1;
    meta.discard_ancient_thr = g_rs_discard_ancient_thr ? (int)*g_rs_discard_ancient_thr : -1;
    sr_coop_diag_set_redstone_meta(&meta);
}

void log_redstone_cvars(const char *tag)
{
    char buf[384], *p = buf;
    sync_redstone_diag_meta();
    *p++ = '[';
    p = ps(p, tag);
    p = ps(p, "] ");
    p = ps(p, "cong_ping=");
    p = rs_val_append(p, g_rs_cong_ping, 1);
    p = ps(p, " cong_min_ms=");
    p = rs_val_append(p, g_rs_cong_min_ms, 1);
    p = ps(p, " cong_rate=");
    p = rs_val_append(p, g_rs_cong_rate, 1);
    p = ps(p, " desired_rate=");
    p = rs_val_append(p, g_rs_desired_rate, 1);
    p = ps(p, " max_pkts=");
    p = rs_val_append(p, g_rs_max_pkts, 0);
    p = ps(p, " drop_min_active=");
    p = rs_val_append(p, g_rs_drop_min_active, 1);
    p = ps(p, " drop_recv_ms=");
    p = rs_val_append(p, g_rs_drop_recv_ms, 1);
    p = ps(p, " payload_sz=");
    p = rs_val_append(p, g_rs_payload_sz, 0);
    p = ps(p, " hipri_bw=");
    p = rs_val_append(p, g_rs_hipri_est_bw, 0);
    p = ps(p, " ancient_thr=");
    p = rs_val_append(p, g_rs_discard_ancient_thr, 0);
    *p = 0;
    coop_log_line(buf);
}

static int rs_cvar_apply(volatile int32_t *ptr, RsOverride *owner, int desired, int active)
{
    if (owner->addr != ptr) owner->addr = NULL;
    if (!active || desired <= 0) {
        if (!owner->addr) return 0;
        owner->addr = NULL;
        if (!sr_mem_is_rw((uintptr_t)ptr, sizeof(*ptr))) return 0;
        int32_t expected = owner->written;
        return __atomic_compare_exchange_n(ptr, &expected, owner->baseline, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
    }

    if (!ptr_ok((uintptr_t)ptr) || !sr_mem_is_rw((uintptr_t)ptr, sizeof(*ptr))) return 0;
    int32_t cur = __atomic_load_n(ptr, __ATOMIC_RELAXED);
    if (cur != owner->written) owner->addr = NULL;
    if (cur <= 0 || cur == desired) return 0;
    /* If the game refreshed the setting, restore the new baseline on the next OFF. */
    if (!__atomic_compare_exchange_n(ptr, &cur, desired, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return 0;
    if (!owner->addr) owner->baseline = cur;
    owner->addr = ptr;
    owner->written = desired;
    return 1;
}

int coop_apply_redstone_overrides(int fixes_active)
{
    int active = (fixes_active && g_enabled && g_on[G_COOP_NET]) ? 1 : 0;
    int chg = 0;
    chg |= rs_cvar_apply(g_rs_cong_ping, &g_rs_owned.ping, g_coop_cong_ping_ms, active);
    chg |= rs_cvar_apply(g_rs_cong_min_ms, &g_rs_owned.min_ms, g_coop_cong_min_ms, active);
    chg |= rs_cvar_apply(g_rs_cong_rate, &g_rs_owned.cong_rate, g_coop_cong_rate, active);
    chg |= rs_cvar_apply(g_rs_desired_rate, &g_rs_owned.desired_rate, g_coop_desired_rate, active);
    chg |= rs_cvar_apply(g_rs_drop_min_active, &g_rs_owned.drop_active, g_coop_drop_timeout_ms, active);
    chg |= rs_cvar_apply(g_rs_drop_recv_ms, &g_rs_owned.drop_recv, g_coop_drop_timeout_ms, active);
    sync_redstone_diag_meta();
    return chg;
}

int coop_recheck_redstone_overrides(int fixes_active)
{
    if (!fixes_active || !g_enabled || !g_on[G_COOP_NET]) return 0;
    if (coop_apply_redstone_overrides(1)) {
        if (g_log_on) log_redstone_cvars("RedstoneReapplied");
        return 1;
    }
    return 0;
}

void coop_sync_diag_cfg(int fixes_active)
{
    CoopDiagRuntimeCfg dcfg;
    coop_apply_redstone_overrides(fixes_active);
    dcfg.diag_enabled = (g_enabled && g_on[G_COOP_DIAG]) ? 1 : 0;
    dcfg.level = g_coop_diag_level;
    dcfg.mask = (unsigned int)g_coop_diag_mask;
    dcfg.summary_ms = (unsigned int)g_coop_diag_summary_ms;
    dcfg.auto_export = g_coop_diag_auto_export;
    sr_coop_diag_update_cfg(&dcfg);

    sr_coop_diag_set_mod_bit(COOP_MOD_BIT_SR_COOP, (g_enabled && fixes_active) ? 1 : 0);
    sr_coop_diag_set_mod_bit(COOP_MOD_BIT_COOPNETFIX, (g_enabled && fixes_active && g_on[G_COOP_NET]) ? 1 : 0);
    sr_coop_diag_set_mod_bit(COOP_MOD_BIT_COOPSYNCFIX, (g_enabled && fixes_active && g_on[G_COOP_SYNC]) ? 1 : 0);
    sr_coop_diag_set_mod_bit(COOP_MOD_BIT_COOPDIAG, dcfg.diag_enabled);
}
