/*
 * damage_recover.c — Collision damage scaling & cargo-preserving recovery hooks
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Inspiration credit:
 *   CargoStrap by belovleo (https://mod.io/g/snowrunner/u/belovleo)
 *   Thank you to belovleo for the inspiration behind preserving cargo on a
 *   vehicle when recovering to the garage. This module is an independent
 *   clean-room implementation using native SSL VM frame inspection and hooks;
 *   no CargoStrap code or binary material is used.
 */
#include "../tweaks_internal.h"

/* ------------------------------------------------------------------ */
/* Collision damage hooks & recover preservation hooks                */
/* ------------------------------------------------------------------ */
typedef struct {
    DWORD tid;
    uintptr_t ptr;
    uintptr_t span[2];
    unsigned char tpl[5 * 0x28];
} DmgTls;

static DmgTls g_dmg_tls[32];
static unsigned int g_dmg_tls_cursor = 0;
static volatile LONG g_dmg_tls_lock = 0;

typedef struct {
    uintptr_t arr_ptr;
    ULONGLONG last_ms;
    float susp_mult;
    float wheels_mult;
} SuspMapEntry;

static SuspMapEntry g_susp_map[256];
static volatile LONG g_susp_lock = 0;

void damage_recover_reset(void)
{
    g_diag_damage_class = 0;
    g_dmg_tls_cursor = 0u;
    g_dmg_tls_lock = 0;
    memset(g_dmg_tls, 0, sizeof(g_dmg_tls));
    g_susp_lock = 0;
    memset(g_susp_map, 0, sizeof(g_susp_map));
    damage_batch_reset();
}

static DmgTls *dmg_get_tls(void)
{
    DWORD tid = GetCurrentThreadId();
    DmgTls *slot = NULL;
    unsigned int i;

    spin_lock_acquire(&g_dmg_tls_lock);
    for (i = 0; i < 32; i++) {
        if (g_dmg_tls[i].tid == tid) {
            slot = &g_dmg_tls[i];
            break;
        }
    }
    if (!slot) {
        for (i = 0; i < 32; i++) {
            if (!g_dmg_tls[i].tid) {
                slot = &g_dmg_tls[i];
                break;
            }
        }
        if (!slot) slot = &g_dmg_tls[(g_dmg_tls_cursor++) & 31u];
        slot->tid = tid;
        if (g_tpl) m_copy(slot->tpl, g_tpl, 5 * 0x28);
        slot->span[0] = (uintptr_t)slot->tpl;
        slot->span[1] = (uintptr_t)(slot->tpl + 5 * 0x28);
        slot->ptr = (uintptr_t)slot->span - 0x718;
    }
    spin_lock_release(&g_dmg_tls_lock);
    return slot;
}

static void susp_map_set(uintptr_t arr_ptr, float susp_mult, float wheels_mult)
{
    ULONGLONG now_ms, oldest = ~0ULL;
    unsigned int i, empty = 256u, lru = 0u;
    if (!arr_ptr) return;
    spin_lock_acquire(&g_susp_lock);
    now_ms = GetTickCount64();
    for (i = 0; i < 256u; i++) {
        if (g_susp_map[i].arr_ptr == arr_ptr) {
            g_susp_map[i].susp_mult = susp_mult;
            g_susp_map[i].wheels_mult = wheels_mult;
            g_susp_map[i].last_ms = now_ms;
            spin_lock_release(&g_susp_lock);
            return;
        }
        if (empty == 256u && g_susp_map[i].arr_ptr == 0) empty = i;
        if (g_susp_map[i].last_ms < oldest) {
            oldest = g_susp_map[i].last_ms;
            lru = i;
        }
    }
    i = (empty < 256u) ? empty : lru;
    g_susp_map[i].arr_ptr = arr_ptr;
    g_susp_map[i].last_ms = now_ms;
    g_susp_map[i].susp_mult = susp_mult;
    g_susp_map[i].wheels_mult = wheels_mult;
    spin_lock_release(&g_susp_lock);
}

static int susp_map_get(uintptr_t arr_ptr, float *out_susp, float *out_wheels)
{
    ULONGLONG now_ms;
    unsigned int i;
    if (!arr_ptr) return 0;
    spin_lock_acquire(&g_susp_lock);
    now_ms = GetTickCount64();
    for (i = 0; i < 256u; i++) {
        if (g_susp_map[i].arr_ptr == arr_ptr) {
            g_susp_map[i].last_ms = now_ms;
            *out_susp = g_susp_map[i].susp_mult;
            *out_wheels = g_susp_map[i].wheels_mult;
            spin_lock_release(&g_susp_lock);
            return 1;
        }
    }
    spin_lock_release(&g_susp_lock);
    return 0;
}

static uintptr_t dmg_rebuild_hook_impl(void *truck, unsigned char *const *orig_begin, unsigned char *const *orig_end,
                                       uintptr_t *out_end)
{
    static const char *dtypes[5] = { "Engine", "FuelTank", "Gearbox", "Suspension", "Wheels" };
    float ch[5] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
    float ad_min[5] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
    float ad_max[5] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
    float final_m[5];
    uintptr_t arr_ptr = 0;
    DmgTls *tls;
    unsigned int n_models = 0;
    int t;

    if (ptr_ok((uintptr_t)truck) &&
        *(const unsigned char *)((const unsigned char *)truck + OFF_TRUCK_IS_REMOTE) != 0u) {
        *out_end = (uintptr_t)orig_end;
        return (uintptr_t)orig_begin;
    }
    tls = dmg_get_tls();

    if (orig_begin && orig_end && orig_end > orig_begin) {
        SIZE_T span = (SIZE_T)(orig_end - orig_begin);
        if (span <= 256) {
            unsigned int idx;
            n_models = (unsigned int)span;
            for (idx = 0; idx < n_models; idx++) {
                const unsigned char *m = orig_begin[idx];
                uintptr_t vb, ve;
                if (!m) continue;
                vb = *(const uintptr_t *)(m + 0x718);
                ve = *(const uintptr_t *)(m + 0x720);
                if (vb && ve >= vb && (ve - vb) <= 0x400 && ((ve - vb) % 0x28) == 0) {
                    uintptr_t q;
                    for (q = vb; q < ve; q += 0x28) {
                        int inline_flag = *(const int *)(q + 12);
                        const char *name = inline_flag ? (const char *)(q + 16) : *(const char *const *)(q + 16);
                        float f = *(const float *)(q + 0x20);
                        if (!name || !(f >= 0.0f && f <= 100.0f)) continue;
                        for (t = 0; t < 5; t++) {
                            if (str_eq(name, dtypes[t]) || (t == 4 && str_eq(name, "Wheel"))) {
                                if (idx == 0) {
                                    ch[t] *= f;
                                } else {
                                    if (f < ad_min[t]) ad_min[t] = f;
                                    if (f > ad_max[t]) ad_max[t] = f;
                                }
                                break;
                            }
                        }
                    }
                }
            }
        }
    }

    for (t = 0; t < 5; t++) {
        final_m[t] = ch[t] * (ad_min[t] * ad_max[t]) * g_dmg;
        if (g_tpl) {
            float *dst = (float *)(tls->tpl + t * 0x28 + 0x20);
            *dst = final_m[t];
        }
    }

    if (truck) {
        uintptr_t raw_arr = *(const uintptr_t *)((const unsigned char *)truck + 0x190);
        arr_ptr = (uintptr_t)(raw_arr & 0xFF00FFFFFFFFFFFFULL);
        susp_map_set(arr_ptr, final_m[3], final_m[4]);
    }

    if (g_event_log) {
        LONG call_idx = InterlockedIncrement(&g_dmg_calls) - 1;
        if (call_idx < 16) {
            char line[256], *p = line;
            p = ps(p, "[DmgRebuild] #");
            p = pu(p, (unsigned int)(call_idx + 1));
            p = ps(p, ": truck=");
            p = px(p, (unsigned int)((uintptr_t)truck >> 32), 8);
            *p++ = ':';
            p = px(p, (unsigned int)(uintptr_t)truck, 8);
            p = ps(p, " models=");
            p = pu(p, n_models);
            p = ps(p, " eng=");
            p = pf2(p, final_m[0]);
            p = ps(p, " fuel=");
            p = pf2(p, final_m[1]);
            p = ps(p, " gbx=");
            p = pf2(p, final_m[2]);
            p = ps(p, " susp=");
            p = pf2(p, final_m[3]);
            p = ps(p, " whl=");
            p = pf2(p, final_m[4]);
            p = ps(p, " arr=");
            p = px(p, (unsigned int)(arr_ptr >> 32), 8);
            *p++ = ':';
            p = px(p, (unsigned int)arr_ptr, 8);
            if (p >= line + sizeof(line)) p = line + sizeof(line) - 1;
            *p = 0;
            log_line(line);
        }
    }

    *out_end = (uintptr_t)(&tls->ptr + 1);
    return (uintptr_t)&tls->ptr;
}

TWK_HOOK_WRAP(uintptr_t, dmg_rebuild_hook,
              (void *truck, unsigned char *const *orig_begin, unsigned char *const *orig_end, uintptr_t *out_end),
              (truck, orig_begin, orig_end, out_end))

typedef unsigned char(__fastcall *PFN_SslGetMember)(uintptr_t class_desc, const void *ssl_ctx, uintptr_t obj_ptr,
                                                    unsigned int member_id, uint64_t *out_var);
typedef void(__fastcall *PFN_VariantDtor)(uint64_t *var_ptr);
typedef unsigned char(__fastcall *PFN_SslPushFrame)(void *ssl_ctx, uintptr_t fn_desc);
typedef unsigned char(__fastcall *PFN_SslVmExec)(void *vm, void *ssl_ctx);
typedef void(__fastcall *PFN_SslPopFrame)(void *ssl_ctx);

static void ssl_find_tic_members(const unsigned char *cls_desc, uintptr_t str_base)
{
    const unsigned char *c = cls_desc;
    int depth;
    for (depth = 0; depth < 4 && ptr_ok((uintptr_t)c); depth++) {
        const uint32_t *map_pairs = *(const uint32_t *const *)(c + 0x48);
        int32_t map_cnt = *(const int32_t *)(c + 0x50);
        const unsigned char *members = *(const unsigned char *const *)(c + 0x58);
        int32_t mem_cnt = *(const int32_t *)(c + 0x60);
        if (ptr_ok((uintptr_t)map_pairs) && map_cnt > 0 && map_cnt <= 2048 && ptr_ok((uintptr_t)members) &&
            mem_cnt > 0 && mem_cnt <= 2048) {
            int32_t k;
            for (k = 0; k < map_cnt; k++) {
                uint32_t h = map_pairs[k * 2];
                uint32_t mid = map_pairs[k * 2 + 1];
                const unsigned char *ent;
                unsigned char kind;
                if (mid >= (uint32_t)mem_cnt) continue;
                ent = members + (size_t)mid * 32u;
                kind = ent[4];
                if (!g_tic_change_awd_fn_desc && h == 0xDEC10D0Bu && kind == 2) {
                    uintptr_t fn = *(const uintptr_t *)(ent + 8);
                    if (ptr_ok(fn)) {
                        const uint32_t *mptr = *(const uint32_t *const *)(fn + 0x40);
                        if (ptr_ok((uintptr_t)mptr) && str_eq((const char *)(str_base + *mptr), "ChangeAwd")) {
                            g_tic_change_awd_fn_desc = fn;
                        }
                    }
                }
                if (g_tic_curr_truck_id == 0xFFFFFFFFu && h == 0xC463604Fu && kind >= 4 && kind <= 6) {
                    if (ptr_ok(*(const uintptr_t *)(ent + 8))) g_tic_curr_truck_id = mid;
                }
                if (g_tic_change_awd_fn_desc && g_tic_curr_truck_id != 0xFFFFFFFFu) return;
            }
        }
        c = *(const unsigned char *const *)(c + 0x20);
    }
}

static void dmg_coupled_hook_impl(const void *ssl_ctx, uintptr_t callee_fn_desc)
{
    uintptr_t str_base;
    const uintptr_t *frame, *caller;
    const unsigned char *callee = (const unsigned char *)callee_fn_desc;
    const unsigned char *cls_desc, *caller_fn;
    const uint32_t *mname_ptr, *code;
    const char *cls_name, *m_name;
    uint32_t caller_pc;
    uintptr_t sp;
    uint64_t dmg_var, this_var;
    int32_t dmg_in, dmg_out;
    float susp_mult = g_dmg, wheels_mult = g_dmg, ratio = 1.0f;
    uintptr_t arr_obj = 0;
    uintptr_t handler_key = 0;
    uint32_t truck_lo = 0;
    int from_map = 0;
    int eff_th = 0;

    if (!ssl_ctx || !callee || !g_ssl_strpool_ptr) return;

    if (g_hgear_ui_sync_pending) {
        ULONGLONG now_ms, sync_ms, alive_ms;
        uintptr_t sync_trk;
        spin_lock_acquire(&g_hgear_ui_lock);
        now_ms = GetTickCount64();
        sync_ms = g_hgear_ui_sync_ms;
        alive_ms = g_hgear_sync_alive_ms;
        sync_trk = g_hgear_sync_truck;
        spin_lock_release(&g_hgear_ui_lock);
        if ((now_ms >= sync_ms && (now_ms - sync_ms) > 300ULL) ||
            (now_ms >= alive_ms && (now_ms - alive_ms) > 150ULL)) {
            InterlockedExchange(&g_hgear_ui_sync_pending, 0);
        } else {
            str_base = *g_ssl_strpool_ptr;
            if (str_base) {
                int is_get_node = 0;
                if (g_get_node_fn_desc) {
                    is_get_node = (callee_fn_desc == g_get_node_fn_desc);
                } else {
                    cls_desc = *(const unsigned char *const *)(callee + 0x48);
                    mname_ptr = *(const uint32_t *const *)(callee + 0x40);
                    if (ptr_ok((uintptr_t)cls_desc) && ptr_ok((uintptr_t)mname_ptr)) {
                        cls_name = (const char *)(str_base + *(const uint32_t *)(cls_desc + 0x18));
                        m_name = (const char *)(str_base + *mname_ptr);
                        if (str_eq(m_name, "GetNodeByType") && str_eq(cls_name, "HudTransmissionController")) {
                            g_get_node_fn_desc = callee_fn_desc;
                            is_get_node = 1;
                        }
                    }
                }
                if (is_get_node) {
                    frame = *(const uintptr_t *const *)((const unsigned char *)ssl_ctx + 0x30);
                    caller = frame ? (const uintptr_t *)frame[3] : NULL;
                    caller_fn = caller ? (const unsigned char *)caller[1] : NULL;
                    mname_ptr = ptr_ok((uintptr_t)caller_fn) ? *(const uint32_t *const *)(caller_fn + 0x40) : NULL;
                    if (ptr_ok((uintptr_t)mname_ptr) &&
                        str_eq((const char *)(str_base + *mname_ptr), "HandleForceGearReset")) {
                        if (sync_trk != 0 && now_ms >= alive_ms && (now_ms - alive_ms) <= 150ULL) {
                            sp = frame[0];
                            if (sp) {
                                uint64_t arg_var = *(const uint64_t *)(sp + 8);
                                if (((arg_var >> 48) & 0xFFu) == 1u && (int32_t)(uint32_t)arg_var == 1) {
                                    *(uint64_t *)(sp + 8) = ((uint64_t)1 << 48);
                                    InterlockedExchange(&g_hgear_ui_sync_pending, 0);
                                    if (g_event_log) log_line("[HgearDownshift] UI synced -> AUTO");
                                    return;
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    if (g_auto_awd_ui_sync_pending && !g_in_awd_ssl_call && g_ssl_push_frame && g_ssl_pop_frame && g_ssl_vm_exec &&
        g_ssl_get_member && g_variant_dtor) {
        ULONGLONG now_ms, sync_ms;
        uintptr_t sync_trk, sync_act;
        int want;
        LONG gen;
        spin_lock_acquire(&g_auto_awd_ui_lock);
        now_ms = GetTickCount64();
        sync_ms = g_auto_awd_sync_ms;
        sync_trk = g_auto_awd_sync_truck;
        sync_act = g_auto_awd_sync_action;
        gen = g_auto_awd_sync_gen;
        spin_lock_release(&g_auto_awd_ui_lock);
        if (now_ms >= sync_ms && (now_ms - sync_ms) > 2000ULL) {
            InterlockedExchange(&g_auto_awd_ui_sync_pending, 0);
        } else {
            str_base = *g_ssl_strpool_ptr;
            cls_desc = *(const unsigned char *const *)(callee + 0x48);
            mname_ptr = *(const uint32_t *const *)(callee + 0x40);
            if (str_base && ptr_ok((uintptr_t)cls_desc) && ptr_ok((uintptr_t)mname_ptr)) {
                int is_tic = 0;
                if (g_tic_cls_desc) {
                    is_tic = ((uintptr_t)cls_desc == g_tic_cls_desc);
                } else {
                    cls_name = (const char *)(str_base + *(const uint32_t *)(cls_desc + 0x18));
                    if (str_eq(cls_name, "TruckInputController")) {
                        g_tic_cls_desc = (uintptr_t)cls_desc;
                        ssl_find_tic_members(cls_desc, str_base);
                        if (!g_tic_change_awd_fn_desc || g_tic_curr_truck_id == 0xFFFFFFFFu) {
                            InterlockedExchange(&g_auto_awd_ui_sync_pending, 0);
                            if (g_event_log && g_auto_awd_ui_log_count < 16 &&
                                InterlockedIncrement(&g_auto_awd_ui_log_count) <= 16) {
                                log_line("[AutoAWD] UI sync disabled: TIC members not found");
                            }
                            return;
                        }
                        is_tic = 1;
                    }
                }
                if (is_tic && g_tic_change_awd_fn_desc && g_tic_curr_truck_id != 0xFFFFFFFFu &&
                    callee_fn_desc != g_tic_change_awd_fn_desc) {
                    m_name = (const char *)(str_base + *mname_ptr);
                    if (str_eq(m_name, "Update") || str_eq(m_name, "OnUpdate") || str_eq(m_name, "UpdateEngine") ||
                        str_eq(m_name, "UpdateTruckController")) {
                        frame = *(const uintptr_t *const *)((const unsigned char *)ssl_ctx + 0x30);
                        sp = frame ? frame[0] : 0;
                        if (sp) {
                            this_var = *(const uint64_t *)sp;
                            if (((this_var >> 48) & 0xFFu) == 0x20u) {
                                uintptr_t tic_obj = (uintptr_t)(this_var & 0xFF00FFFFFFFFFFFFULL);
                                if (ptr_ok(tic_obj)) {
                                    uint64_t truck_var = 0;
                                    uintptr_t cpp_trk = 0;
                                    if (((PFN_SslGetMember)g_ssl_get_member)(g_tic_cls_desc, ssl_ctx, tic_obj,
                                                                             g_tic_curr_truck_id, &truck_var) == 0) {
                                        if (((truck_var >> 48) & 0xFFu) == 0x20u) {
                                            uintptr_t ssl_trk = (uintptr_t)(truck_var & 0xFF00FFFFFFFFFFFFULL);
                                            if (ptr_ok(ssl_trk) &&
                                                (*(const unsigned char *)(ssl_trk + 0x10) & 1u) != 0) {
                                                uintptr_t pp = *(const uintptr_t *)(ssl_trk + 0x38);
                                                if (ptr_ok(pp)) {
                                                    uintptr_t c38 = *(const uintptr_t *)pp;
                                                    if (ptr_ok(c38)) cpp_trk = c38;
                                                }
                                                if (cpp_trk != sync_trk) {
                                                    uintptr_t pp48 = *(const uintptr_t *)(ssl_trk + 0x48);
                                                    if (ptr_ok(pp48)) {
                                                        uintptr_t c48 = *(const uintptr_t *)pp48;
                                                        if (c48 == sync_trk && ptr_ok(c48)) cpp_trk = c48;
                                                    }
                                                }
                                            }
                                        }
                                    }
                                    ((PFN_VariantDtor)g_variant_dtor)(&truck_var);

                                    if (cpp_trk != sync_trk || !ptr_ok(sync_act) || !ptr_ok(cpp_trk) ||
                                        *(const uintptr_t *)(cpp_trk + OFF_TRUCK_ACTION) != sync_act) {
                                        spin_lock_acquire(&g_auto_awd_ui_lock);
                                        if (g_auto_awd_sync_gen == gen)
                                            InterlockedExchange(&g_auto_awd_ui_sync_pending, 0);
                                        spin_lock_release(&g_auto_awd_ui_lock);
                                        return;
                                    }
                                    {
                                        uint64_t *ctx_q = (uint64_t *)(uintptr_t)ssl_ctx;
                                        uint64_t old_sp = ctx_q[3];
                                        uint64_t sp_lim = ctx_q[4];
                                        int depth = *(const int *)((const unsigned char *)ssl_ctx + 0x60);
                                        if (old_sp >= sp_lim + 64ULL && depth < 160 && ptr_ok((uintptr_t)ctx_q[2])) {
                                            uint64_t new_sp = old_sp - 16ULL;
                                            int synced;
                                            spin_lock_acquire(&g_auto_awd_ui_lock);
                                            if (!g_auto_awd_ui_sync_pending || g_auto_awd_sync_truck != cpp_trk ||
                                                g_auto_awd_sync_action != sync_act) {
                                                spin_lock_release(&g_auto_awd_ui_lock);
                                                return;
                                            }
                                            want = g_auto_awd_sync_want;
                                            gen = g_auto_awd_sync_gen;
                                            InterlockedExchange(&g_in_awd_ssl_call, 1);
                                            spin_lock_release(&g_auto_awd_ui_lock);
                                            *(unsigned char *)(sync_act + OFF_ACT_AWD) = (unsigned char)(want ? 0 : 1);
                                            ctx_q[3] = new_sp;
                                            InterlockedIncrement((volatile LONG *)tic_obj);
                                            *(uint64_t *)(uintptr_t)new_sp =
                                                ((uint64_t)tic_obj & 0xFF00FFFFFFFFFFFFULL) | (0x20ULL << 48);
                                            *(uint64_t *)(uintptr_t)(new_sp + 8ULL) = 0x20000000000000ULL;
                                            if (((PFN_SslPushFrame)g_ssl_push_frame)((void *)(uintptr_t)ssl_ctx,
                                                                                     g_tic_change_awd_fn_desc) == 0) {
                                                ((PFN_SslVmExec)g_ssl_vm_exec)((void *)(uintptr_t)ctx_q[2],
                                                                               (void *)(uintptr_t)ssl_ctx);
                                                ((PFN_SslPopFrame)g_ssl_pop_frame)((void *)(uintptr_t)ssl_ctx);
                                            }
                                            while (ctx_q[3] < old_sp) {
                                                ((PFN_VariantDtor)g_variant_dtor)((uint64_t *)(uintptr_t)ctx_q[3]);
                                                ctx_q[3] += 8ULL;
                                            }
                                            synced = (*(const unsigned char *)(sync_act + OFF_ACT_AWD) ==
                                                      (unsigned char)want);
                                            if (!synced)
                                                *(unsigned char *)(sync_act + OFF_ACT_AWD) = (unsigned char)want;
                                            spin_lock_acquire(&g_auto_awd_ui_lock);
                                            if (g_auto_awd_sync_gen == gen)
                                                InterlockedExchange(&g_auto_awd_ui_sync_pending, 0);
                                            InterlockedExchange(&g_in_awd_ssl_call, 0);
                                            spin_lock_release(&g_auto_awd_ui_lock);
                                            if (g_event_log && g_auto_awd_ui_log_count < 16) {
                                                LONG idx = InterlockedIncrement(&g_auto_awd_ui_log_count) - 1;
                                                if (idx < 16) {
                                                    if (synced)
                                                        log_line(want ? "[AutoAWD] UI synced -> ON"
                                                                      : "[AutoAWD] UI synced -> OFF");
                                                    else
                                                        log_line(want ? "[AutoAWD] UI sync fallback -> ON"
                                                                      : "[AutoAWD] UI sync fallback -> OFF");
                                                }
                                            }
                                            return;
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

    if (!g_on[G_DAMAGE]) return;
    if (g_dist_fn_desc && callee_fn_desc != g_dist_fn_desc) {
        if (g_offroad_prof && g_event_log && g_diag_damage_class && *g_ssl_strpool_ptr &&
            sr_rd_ptr(callee_fn_desc, 0x48) == g_diag_damage_class)
            impact_trace_vm(ssl_ctx, callee_fn_desc, *g_ssl_strpool_ptr);
        return;
    }

    str_base = *g_ssl_strpool_ptr;
    if (!str_base) return;

    if (!g_dist_fn_desc) {
        cls_desc = *(const unsigned char *const *)(callee + 0x48);
        mname_ptr = *(const uint32_t *const *)(callee + 0x40);
        if (!cls_desc || !mname_ptr) return;
        cls_name = (const char *)(str_base + *(const uint32_t *)(cls_desc + 0x18));
        m_name = (const char *)(str_base + *mname_ptr);
        if (!str_eq(m_name, "DistributeDamageByCritThreshold") || !str_eq(cls_name, "TruckDamageHandler")) {
            if (g_offroad_prof && g_event_log && str_eq(cls_name, "TruckDamageHandler"))
                impact_trace_vm(ssl_ctx, callee_fn_desc, str_base);
            return;
        }
        g_diag_damage_class = (uintptr_t)cls_desc;
        g_dist_fn_desc = callee_fn_desc;
    }

    frame = *(const uintptr_t *const *)((const unsigned char *)ssl_ctx + 0x30);
    if (!frame) return;
    caller = (const uintptr_t *)frame[3];
    if (!caller) return;

    caller_fn = (const unsigned char *)caller[1];
    if (!caller_fn) return;
    mname_ptr = *(const uint32_t *const *)(caller_fn + 0x40);
    if (!mname_ptr) return;
    m_name = (const char *)(str_base + *mname_ptr);
    if (g_offroad_prof && g_event_log && g_diag_damage_class) impact_trace_vm(ssl_ctx, callee_fn_desc, str_base);
    if (!str_eq(m_name, "ProcessImpacts")) return;
    caller_pc = (uint32_t)caller[2];
    code = *(const uint32_t *const *)(caller_fn + 0x60);
    if (!code) return;

    if (!g_coupled_cached) {
        uint32_t call_op = code[caller_pc];
        uint32_t first_pc = caller_pc;
        uint32_t k;
        uint32_t truck_id = 18, dmgmult_id = 95;
        for (k = 0; k < caller_pc; k++) {
            if (code[k] == call_op) {
                first_pc = k;
                break;
            }
        }
        for (k = 0; k + 3 < first_pc; k++) {
            if (code[k] == 0x80000007u && (code[k + 1] & 0xFFu) == 0x0Au && (code[k + 2] & 0xFFu) == 0x0Au &&
                code[k + 3] == 0x80000003u && (code[k + 1] & 0x80000000u) != 0u && (code[k + 2] & 0x80000000u) != 0u) {
                truck_id = (code[k + 1] >> 8) - 0x800000u;
                dmgmult_id = (code[k + 2] >> 8) - 0x800000u;
                break;
            }
        }
        g_coupled_pc = first_pc;
        g_id_truck = truck_id;
        g_id_dmgmult = dmgmult_id;
        InterlockedExchange(&g_coupled_cached, 1);
    }

    sp = frame[0];
    if (!sp) return;
    dmg_var = *(const uint64_t *)(sp + 8);
    if (((dmg_var >> 48) & 0xFFu) != 1u) return;
    dmg_in = (int32_t)(uint32_t)dmg_var;
    if (dmg_in <= 0) return;

    dmg_out = dmg_in;
    {
        this_var = *(const uint64_t *)sp;
        if (((this_var >> 48) & 0xFFu) == 0x20u && g_ssl_get_member && g_variant_dtor) {
            uintptr_t tdh = (uintptr_t)(this_var & 0xFF00FFFFFFFFFFFFULL);
            if (ptr_ok(tdh)) {
                uint64_t truck_var = 0;
                if (((PFN_SslGetMember)g_ssl_get_member)(*(const uintptr_t *)(tdh + 0x18), ssl_ctx, tdh, g_id_truck,
                                                         &truck_var) == 0) {
                    uintptr_t ssl_trk = 0;
                    if (((truck_var >> 48) & 0xFFu) == 0x20u) {
                        uintptr_t cand = (uintptr_t)(truck_var & 0xFF00FFFFFFFFFFFFULL);
                        if (ptr_ok(cand)) {
                            ssl_trk = cand;
                            handler_key = tdh;
                            if ((*(const unsigned char *)(ssl_trk + 0x10) & 1u) != 0) {
                                uintptr_t pp = *(const uintptr_t *)(ssl_trk + 0x38);
                                uintptr_t cpp_trk = ptr_ok(pp) ? *(const uintptr_t *)pp : 0;
                                if (!ptr_ok(cpp_trk) || !ptr_ok(*(const uintptr_t *)(cpp_trk + OFF_TRUCK_CHASSIS))) {
                                    uintptr_t pp48 = *(const uintptr_t *)(ssl_trk + 0x48);
                                    cpp_trk = ptr_ok(pp48) ? *(const uintptr_t *)pp48 : 0;
                                }
                                if (ptr_ok(cpp_trk) && ptr_ok(*(const uintptr_t *)(cpp_trk + OFF_TRUCK_CHASSIS))) {
                                    if (*(const unsigned char *)(cpp_trk + OFF_TRUCK_IS_REMOTE) != 0u) {
                                        ((PFN_VariantDtor)g_variant_dtor)(&truck_var);
                                        return;
                                    }
                                    truck_lo = (uint32_t)cpp_trk;
                                }
                            }
                        }
                    }
                    if (caller_pc == g_coupled_pc && ssl_trk) {
                        uint64_t arr_var = 0;
                        if (((PFN_SslGetMember)g_ssl_get_member)(*(const uintptr_t *)(ssl_trk + 0x18), ssl_ctx, ssl_trk,
                                                                 g_id_dmgmult, &arr_var) == 0) {
                            arr_obj = (uintptr_t)(arr_var & 0xFF00FFFFFFFFFFFFULL);
                            if (arr_obj && susp_map_get(arr_obj, &susp_mult, &wheels_mult)) from_map = 1;
                            ((PFN_VariantDtor)g_variant_dtor)(&arr_var);
                        }
                    }
                    ((PFN_VariantDtor)g_variant_dtor)(&truck_var);
                }
            }
        }
    }
    if (caller_pc == g_coupled_pc && wheels_mult > 1e-6f) {
        ratio = susp_mult / wheels_mult;
        if (ratio < 0.9999f || ratio > 1.0001f) {
            float scaled = (float)dmg_in * ratio;
            if (!isfinite(scaled) || scaled < 0.0f) scaled = 0.0f;
            if (scaled > 1e8f) scaled = 1e8f;
            dmg_out = (int32_t)(scaled + 0.5f);
            *(uint64_t *)(sp + 8) = ((uint64_t)1 << 48) | (uint32_t)dmg_out;
        }
    }

    eff_th = damage_threshold();
    unsigned target = 4;
    if (caller_pc != g_coupled_pc) {
        target = 0;
        if (caller_pc == 1007 && caller[0] > sp + 20 * 8 && caller[0] - sp < 4096) {
            uint64_t area = *(const uint64_t *)(caller[0] - 20 * 8);
            if (((area >> 48) & 255) == 1 && (unsigned)area == 4) target = 4;
        }
    }
    int filtered = damage_batch_filter(handler_key, target, dmg_out, eff_th);
    if (filtered != dmg_out) {
        dmg_out = filtered;
        *(uint64_t *)(sp + 8) = ((uint64_t)1 << 48) | (uint32_t)dmg_out;
    }

    /* Same monotonic clock as offroad_prof. Keep the ordinary event budget
     * when profiling is disabled. Values are script arguments, not HUD damage. */
    if (g_event_log && (g_offroad_prof || caller_pc == g_coupled_pc || dmg_out != dmg_in)) {
        LONG idx = InterlockedIncrement(&g_dmg_coupled_calls) - 1;
        if (idx < (g_offroad_prof ? 512 : 16)) {
            char line[224], *p = line;
            p = ps(p, caller_pc == g_coupled_pc ? "[DmgCoupled] #"
                      : dmg_out == dmg_in       ? "[DmgPass] #"
                                                : "[DmgFiltered] #");
            p = pu(p, (unsigned int)(idx + 1));
            p = ps(p, ": pc=");
            p = pu(p, caller_pc);
            p = ps(p, " in=");
            p = pu(p, (unsigned int)dmg_in);
            p = ps(p, " out=");
            p = pu(p, (unsigned int)dmg_out);
            if (caller_pc == g_coupled_pc) {
                p = ps(p, " susp=");
                p = pf2(p, susp_mult);
                p = ps(p, " whl=");
                p = pf2(p, wheels_mult);
                p = ps(p, from_map ? " (map)" : " (fallback)");
            } else if (dmg_out != dmg_in) {
                p = ps(p, " (batch raw_th=");
                p = pu(p, (unsigned int)g_dmg_min_threshold);
                p = ps(p, ",eff=");
                p = pu(p, (unsigned int)eff_th);
                p = ps(p, ")");
            }
            if (g_offroad_prof) {
                p = ps(p, " truck_lo=");
                p = px(p, truck_lo, 8);
                p = ps(p, " t_ms=");
                p = twk_pu64_bounded(p, line + sizeof(line) - 1, GetTickCount64());
            }
            if (p >= line + sizeof(line)) p = line + sizeof(line) - 1;
            *p = 0;
            log_line(line);
        }
    }
}

TWK_HOOK_WRAP_VOID(dmg_coupled_hook, (const void *ssl_ctx, uintptr_t callee_fn_desc), (ssl_ctx, callee_fn_desc))

static int recover_read_frame_names(const uintptr_t *frame, uintptr_t str_base, const char **out_cls,
                                    const char **out_mname)
{
    const unsigned char *fn_desc, *cls_desc;
    const uint32_t *mname_ptr;
    const char *cls_name, *m_name;

    if (out_cls) *out_cls = NULL;
    if (out_mname) *out_mname = NULL;
    if (!ptr_ok((uintptr_t)frame) || !str_base) return 0;

    fn_desc = (const unsigned char *)frame[1];
    if (!ptr_ok((uintptr_t)fn_desc)) return 0;
    cls_desc = *(const unsigned char *const *)(fn_desc + 0x48);
    if (!ptr_ok((uintptr_t)cls_desc)) return 0;
    mname_ptr = *(const uint32_t *const *)(fn_desc + 0x40);
    if (!ptr_ok((uintptr_t)mname_ptr)) return 0;

    cls_name = (const char *)(str_base + *(const uint32_t *)(cls_desc + 0x18));
    m_name = (const char *)(str_base + *mname_ptr);
    if (!ptr_ok_byte((uintptr_t)cls_name) || !ptr_ok_byte((uintptr_t)m_name)) return 0;

    if (out_cls) *out_cls = cls_name;
    if (out_mname) *out_mname = m_name;
    return 1;
}

static int recover_is_popup_method(const char *m_name)
{
    return str_eq(m_name, "Restore") || str_eq(m_name, "GoToGarage") || str_eq(m_name, "RestoreInStartZone") ||
           str_eq(m_name, "RestoreInContestZone");
}

static int recover_is_popup_caller(const void *ssl_ctx, const char **out_mname, const char **top_cls,
                                   const char **top_method)
{
    uintptr_t str_base;
    const uintptr_t *frame;
    int depth;

    if (out_mname) *out_mname = NULL;
    if (!ssl_ctx || !g_ssl_strpool_ptr) return 0;
    str_base = *g_ssl_strpool_ptr;
    if (!str_base) return 0;

    frame = *(const uintptr_t *const *)((const unsigned char *)ssl_ctx + 0x30);
    if (!ptr_ok((uintptr_t)frame)) return 0;
    frame = (const uintptr_t *)frame[3];
    for (depth = 0; depth < 4 && ptr_ok((uintptr_t)frame); depth++, frame = (const uintptr_t *)frame[3]) {
        const char *cls_name = NULL, *m_name = NULL;
        if (!recover_read_frame_names(frame, str_base, &cls_name, &m_name)) continue;
        if (!*top_cls) {
            *top_cls = cls_name;
            *top_method = m_name;
        }
        if (str_eq(cls_name, "PopupRecoveryUiController") && recover_is_popup_method(m_name)) {
            if (out_mname) *out_mname = m_name;
            return 1;
        }
    }
    return 0;
}

/*
 * Cargo-preserving recovery caller filter (RecoverKeepCargo / RecoverKeepUnpackedCargo).
 * Feature concept inspired by CargoStrap by belovleo (https://mod.io/g/snowrunner/u/belovleo);
 * independently implemented here via native SnowRunner SSL VM frame inspection.
 */
static int recover_is_keep_cargo_caller(const void *ssl_ctx, const char **out_cls, const char **out_mname,
                                        const char **out_top_cls, const char **out_top_mname)
{
    uintptr_t str_base;
    const uintptr_t *frame;
    int depth;

    if (out_cls) *out_cls = NULL;
    if (out_mname) *out_mname = NULL;
    if (out_top_cls) *out_top_cls = NULL;
    if (out_top_mname) *out_top_mname = NULL;
    if (!ssl_ctx || !g_ssl_strpool_ptr) return 0;
    str_base = *g_ssl_strpool_ptr;
    if (!str_base) return 0;

    frame = *(const uintptr_t *const *)((const unsigned char *)ssl_ctx + 0x30);
    if (!ptr_ok((uintptr_t)frame)) return 0;
    frame = (const uintptr_t *)frame[3];
    for (depth = 0; depth < 4 && ptr_ok((uintptr_t)frame); depth++, frame = (const uintptr_t *)frame[3]) {
        const char *cls_name = NULL, *m_name = NULL;
        int match = 0;
        if (!recover_read_frame_names(frame, str_base, &cls_name, &m_name)) continue;
        if (out_top_cls && !*out_top_cls) *out_top_cls = cls_name;
        if (out_top_mname && !*out_top_mname) *out_top_mname = m_name;
        if (str_eq(cls_name, "PopupRecoveryUiController")) {
            match = recover_is_popup_method(m_name);
        } else if (str_eq(cls_name, "SlotMenuUiController")) {
            match = str_eq(m_name, "RemoveCargoAndRetain") || str_eq(m_name, "TryRemoveCargoAndRetain") ||
                    str_eq(m_name, "TryRetainTruck") || str_eq(m_name, "HandleOnTruckRetain");
        } else if (str_eq(cls_name, "UiTruckWarehouseController")) {
            match = str_eq(m_name, "ShowWithParams") || str_eq(m_name, "TryRemoveCargoAndDeploySelectedTruck") ||
                    str_eq(m_name, "DeploySelectedTruck");
        } else if (str_eq(cls_name, "UiTruckCarouselShopController")) {
            match = str_eq(m_name, "RemoveCargoAndFinishPurchase");
        } else if (str_eq(cls_name, "CustomizationViewController")) {
            match = str_eq(m_name, "SetData");
        }
        if (match) {
            if (out_cls) *out_cls = cls_name;
            if (out_mname) *out_mname = m_name;
            return 1;
        }
    }
    return 0;
}

static void recover_log_allowed(const char *op, const char *cls, const char *method, const char *reason)
{
    char line[256], *end = line + sizeof(line) - 1;
    char *p = sr_ini_bappend(line, end, "[Recover] allowed ");
    p = sr_ini_bappend(p, end, op);
    p = sr_ini_bappend(p, end, " in ");
    p = sr_ini_bappend(p, end, cls ? cls : "<unknown>");
    p = sr_ini_bappend(p, end, "::");
    p = sr_ini_bappend(p, end, method ? method : "<unknown>");
    p = sr_ini_bappend(p, end, " reason=");
    p = sr_ini_bappend(p, end, reason);
    *p = 0;
    log_line(line);
}

static int recover_cargo_decide_impl(void *truck, const void *ssl_ctx)
{
    const char *cls_name = NULL, *m_name = NULL;
    const char *top_cls = NULL, *top_mname = NULL;
    (void)truck;
    if (recover_is_keep_cargo_caller(ssl_ctx, &cls_name, &m_name, &top_cls, &top_mname)) {
        if (g_event_log && cls_name && m_name) {
            static volatile LONG g_recover_kept_logs = 0;
            LONG idx = InterlockedIncrement(&g_recover_kept_logs) - 1;
            if (idx < 32) {
                char line[192], *p = line;
                p = ps(p, "[Recover] kept packed cargo in ");
                p = ps(p, cls_name);
                p = ps(p, "::");
                p = ps(p, m_name);
                p = ps(p, " (#");
                p = pu(p, (unsigned int)(idx + 1));
                p = ps(p, ")");
                if (p >= line + sizeof(line)) p = line + sizeof(line) - 1;
                *p = 0;
                log_line(line);
                if (g_log != INVALID_HANDLE_VALUE) FlushFileBuffers(g_log);
            }
        }
        return 0;
    }
    if (g_event_log) {
        static volatile LONG g_recover_allow_logs = 0;
        if (InterlockedIncrement(&g_recover_allow_logs) <= 16)
            recover_log_allowed("UninstallAllCargo", top_cls, top_mname, top_cls ? "unmatched" : "no-frame");
    }
    return 1;
}

TWK_HOOK_WRAP(int, recover_cargo_decide, (void *truck, const void *ssl_ctx), (truck, ssl_ctx))

static int recover_unpacked_keep_impl(const void *ssl_ctx)
{
    const char *m_name = NULL;

    InterlockedIncrement(&g_recover_loose_calls);
    const char *cls = NULL, *method = NULL;
    if (recover_is_popup_caller(ssl_ctx, &m_name, &cls, &method)) {
        if (g_event_log && m_name) {
            LONG idx = InterlockedIncrement(&g_recover_loose_skipped) - 1;
            if (idx < 16) {
                char line[192], *p = line;
                p = ps(p, "[Recover] skipped MrDestroyTerrainModel in PopupRecoveryUiController::");
                p = ps(p, m_name);
                p = ps(p, " (#");
                p = pu(p, (unsigned int)(idx + 1));
                p = ps(p, ")");
                if (p >= line + sizeof(line)) p = line + sizeof(line) - 1;
                *p = 0;
                log_line(line);
                if (g_log != INVALID_HANDLE_VALUE) FlushFileBuffers(g_log);
            }
        } else {
            InterlockedIncrement(&g_recover_loose_skipped);
        }
        return 1;
    }
    if (g_event_log) {
        static volatile LONG allowed = 0;
        if (InterlockedIncrement(&allowed) <= 16)
            recover_log_allowed("MrDestroyTerrainModel", cls, method,
                                cls ? "unmatched"
                                    : (!ssl_ctx                                      ? "no-context"
                                       : (!g_ssl_strpool_ptr || !*g_ssl_strpool_ptr) ? "no-pool"
                                                                                     : "no-readable-frame"));
    }
    return 0;
}

TWK_HOOK_WRAP(int, recover_unpacked_keep, (const void *ssl_ctx), (ssl_ctx))
