#include "truck_ctx.h"
#include <string.h>
#include <math.h>
#include "../sr_core/sr_common.h"
#include "offsets.h"

static TruckContext  g_truck_ctxs[TWK_TRUCK_CTX_CAP];
static volatile LONG g_tctx_dir_lock __attribute__((aligned(64))) = 0;

static void tctx_init_slot(TruckContext *s, uintptr_t truck, uintptr_t chassis_model,
                           uintptr_t main_body, ULONGLONG now_ms)
{
    memset(s, 0, sizeof(*s));
    s->truck = truck;
    s->chassis_model = chassis_model;
    s->main_body = main_body;
    s->last_ms = now_ms;
    s->is_scout = -1;
    s->trace.tire_k = 1.0f;
    s->trace.low_mult = 1.0f;
    s->trace.tc_ratio = 1.0f;
    s->trace.tc_sr = 1.0f;
    s->trace.steer_s = 1.0f;
    s->trace.artic_s = 1.0f;
    s->trace.slip_mu = 1.0f;
    s->trace.slip_s = 1.0f;
}

static void tctx_reset_on_aba(TruckContext *s, uintptr_t chassis_model,
                              uintptr_t main_body, ULONGLONG now_ms)
{
    uintptr_t truck = s->truck;
    LONG saved_pin = s->pin_cnt;
    tctx_init_slot(s, truck, chassis_model, main_body, now_ms);
    s->pin_cnt = saved_pin;
}

void twk_truck_ctx_reset_all(void)
{
    unsigned int i;
    spin_lock_acquire(&g_tctx_dir_lock);
    memset(g_truck_ctxs, 0, sizeof(g_truck_ctxs));
    for (i = 0u; i < TWK_TRUCK_CTX_CAP; i++) {
        g_truck_ctxs[i].is_scout = -1;
        g_truck_ctxs[i].trace.tire_k = 1.0f;
        g_truck_ctxs[i].trace.low_mult = 1.0f;
        g_truck_ctxs[i].trace.tc_ratio = 1.0f;
        g_truck_ctxs[i].trace.tc_sr = 1.0f;
        g_truck_ctxs[i].trace.steer_s = 1.0f;
        g_truck_ctxs[i].trace.artic_s = 1.0f;
        g_truck_ctxs[i].trace.slip_mu = 1.0f;
        g_truck_ctxs[i].trace.slip_s = 1.0f;
    }
    spin_lock_release(&g_tctx_dir_lock);
}

TruckContext *twk_truck_ctx_acquire(uintptr_t truck, uintptr_t chassis_model,
                                    uintptr_t main_body, ULONGLONG now_ms, int create)
{
    TruckContext *found = NULL;
    unsigned int i, empty_i = TWK_TRUCK_CTX_CAP, lru_i = TWK_TRUCK_CTX_CAP;
    ULONGLONG oldest = ~0ULL;

    if (!truck) return NULL;
    spin_lock_acquire(&g_tctx_dir_lock);
    for (i = 0u; i < TWK_TRUCK_CTX_CAP; i++) {
        TruckContext *s = &g_truck_ctxs[i];
        if (s->truck == truck) {
            found = s;
            break;
        }
        if (empty_i == TWK_TRUCK_CTX_CAP && s->truck == 0u &&
            __atomic_load_n(&s->pin_cnt, __ATOMIC_ACQUIRE) == 0) {
            empty_i = i;
        }
        if (__atomic_load_n(&s->pin_cnt, __ATOMIC_ACQUIRE) == 0 && s->last_ms < oldest) {
            oldest = s->last_ms;
            lru_i = i;
        }
    }

    if (found) {
        if (chassis_model != 0u && found->chassis_model != 0u &&
            found->chassis_model != chassis_model &&
            __atomic_load_n(&found->pin_cnt, __ATOMIC_ACQUIRE) == 0) {
            tctx_reset_on_aba(found, chassis_model, main_body, now_ms);
        } else {
            if (chassis_model != 0u && found->chassis_model == 0u)
                found->chassis_model = chassis_model;
            if (main_body != 0u)
                found->main_body = main_body;
            if (now_ms != 0ULL)
                found->last_ms = now_ms;
        }
        InterlockedIncrement(&found->pin_cnt);
        spin_lock_release(&g_tctx_dir_lock);
        return found;
    }

    if (!create) {
        spin_lock_release(&g_tctx_dir_lock);
        return NULL;
    }

    {
        unsigned int target_i = (empty_i < TWK_TRUCK_CTX_CAP) ? empty_i : lru_i;
        if (target_i >= TWK_TRUCK_CTX_CAP) {
            spin_lock_release(&g_tctx_dir_lock);
            return NULL;
        }
        found = &g_truck_ctxs[target_i];
        tctx_init_slot(found, truck, chassis_model, main_body, now_ms);
        InterlockedIncrement(&found->pin_cnt);
    }
    spin_lock_release(&g_tctx_dir_lock);
    return found;
}

TruckContext *twk_truck_ctx_acquire_by_body(uintptr_t main_body, ULONGLONG now_ms)
{
    TruckContext *found = NULL;
    unsigned int i;

    if (!main_body) return NULL;
    spin_lock_acquire(&g_tctx_dir_lock);
    for (i = 0u; i < TWK_TRUCK_CTX_CAP; i++) {
        TruckContext *s = &g_truck_ctxs[i];
        if (s->truck != 0u && s->main_body == main_body) {
            if (now_ms != 0ULL && s->last_ms != 0ULL &&
                now_ms >= s->last_ms && (now_ms - s->last_ms) <= 5000ULL) {
                found = s;
                InterlockedIncrement(&found->pin_cnt);
            } else if (now_ms == 0ULL) {
                found = s;
                InterlockedIncrement(&found->pin_cnt);
            }
            break;
        }
    }
    spin_lock_release(&g_tctx_dir_lock);
    return found;
}

void twk_truck_ctx_release(TruckContext *ctx)
{
    if (ctx) InterlockedDecrement(&ctx->pin_cnt);
}

void twk_build_frame_snapshot(TruckFrameSnapshot *snap, void *action, uintptr_t truck,
                              float throttle, float brake, float dt, ULONGLONG now_ms)
{
    uintptr_t ch = 0u, mb = 0u, wb = 0u, we = 0u;
    size_t nw = 0u;

    memset(snap, 0, sizeof(*snap));
    snap->truck = truck;
    snap->action = (uintptr_t)action;
    snap->throttle = throttle;
    snap->brake = brake;
    snap->dt = dt;
    snap->now_ms = now_ms;

    if (ptr_ok(truck)) {
        ch = twk_truck_chassis(truck);
        if (!ptr_ok(ch)) ch = 0u;
        if (ch != 0u) {
            mb = twk_chassis_main_body(ch);
            if (!ptr_ok(mb)) mb = 0u;
        }
        wb = sr_rd_ptr(truck, OFF_TRUCK_WHEELS_BEG);
        we = sr_rd_ptr(truck, OFF_TRUCK_WHEELS_END);
        if (ptr_ok(wb) && ptr_ok(we) && we > wb && ((we - wb) & 7u) == 0u) {
            size_t cnt = (size_t)((we - wb) >> 3);
            if (cnt >= 1u && cnt <= 32u) {
                snap->wheels_beg = wb;
                snap->wheels_end = we;
                nw = cnt;
            }
        }
        snap->flags      = sr_rd_u32(truck, OFF_TRUCK_FLAGS);
        snap->is_remote  = twk_truck_is_remote(truck);
        snap->is_trailer = twk_truck_is_trailer(truck);
        snap->is_player  = (snap->flags & 0x200u) ? 1u : 0u;
    }
    if (ptr_ok(snap->action)) {
        snap->gear      = twk_act_gear(snap->action);
        snap->is_auto   = sr_rd_u8(snap->action, OFF_ACT_IS_AUTO);
        snap->handbrake = sr_rd_u8(snap->action, OFF_ACT_HANDBRAKE);
        snap->awd       = sr_rd_u8(snap->action, OFF_ACT_AWD);
        snap->difflock  = sr_rd_u8(snap->action, OFF_ACT_DIFFLOCK);
    }

    snap->chassis = ch;
    snap->main_body = mb;
    snap->n_wheels = nw;

    if (mb != 0u) {
        const float *p  = twk_body_pos(mb);
        const float *lv = twk_body_linvel(mb);
        const float *av = twk_body_angvel(mb);
        const float *c0 = (const float *)(mb + OFF_BODY_XFORM_C0);
        const float *c1 = (const float *)(mb + OFF_BODY_XFORM_C1);
        if (isfinite(p[0]) && isfinite(p[1]) && isfinite(p[2]) &&
            isfinite(lv[0]) && isfinite(lv[1]) && isfinite(lv[2]) &&
            isfinite(av[0]) && isfinite(av[1]) && isfinite(av[2]) &&
            isfinite(c0[0]) && isfinite(c0[1]) && isfinite(c0[2]) &&
            isfinite(c1[0]) && isfinite(c1[1]) && isfinite(c1[2])) {
            float vh2 = lv[0] * lv[0] + lv[2] * lv[2];
            float v32 = vh2 + lv[1] * lv[1];
            snap->has_body = 1;
            snap->pos[0] = p[0];   snap->pos[1] = p[1];   snap->pos[2] = p[2];
            snap->linvel[0] = lv[0]; snap->linvel[1] = lv[1]; snap->linvel[2] = lv[2];
            snap->angvel[0] = av[0]; snap->angvel[1] = av[1]; snap->angvel[2] = av[2];
            snap->fwd[0] = c0[0];  snap->fwd[1] = c0[1];  snap->fwd[2] = c0[2];
            snap->up[0] = c1[0];   snap->up[1] = c1[1];   snap->up[2] = c1[2];
            snap->spd_horiz = (vh2 >= 0.0f && vh2 < 10000.0f) ? sqrtf(vh2) : 0.0f;
            snap->spd_3d    = (v32 >= 0.0f && v32 < 10000.0f) ? sqrtf(v32) : 0.0f;
            snap->v_fwd     = lv[0] * c0[0] + lv[1] * c0[1] + lv[2] * c0[2];
        }
    }
}

void twk_tctx_set_throttle(uintptr_t truck, float throttle, float brake, ULONGLONG now_ms)
{
    TruckContext *ctx;
    int create;
    if (!truck) return;
    create = (throttle != 0.0f || brake != 0.0f);
    ctx = twk_truck_ctx_acquire(truck, 0u, 0u, now_ms, create);
    if (!ctx) return;
    spin_lock_acquire(&ctx->lock);
    if (!ctx->throttle.valid && throttle == 0.0f && brake == 0.0f) {
        spin_lock_release(&ctx->lock);
        twk_truck_ctx_release(ctx);
        return;
    }
    ctx->throttle.throttle = throttle;
    ctx->throttle.brake = brake;
    ctx->throttle.last_ms = now_ms;
    ctx->throttle.valid = 1u;
    spin_lock_release(&ctx->lock);
    twk_truck_ctx_release(ctx);
}

float twk_tctx_get_throttle(uintptr_t truck, ULONGLONG now_ms)
{
    float thr = 0.0f;
    twk_tctx_get_throttle_brake(truck, now_ms, &thr, NULL);
    return thr;
}

void twk_tctx_get_throttle_brake(uintptr_t truck, ULONGLONG now_ms, float *out_thr, float *out_brk)
{
    float thr = 0.0f, brk = 0.0f;
    TruckContext *ctx = twk_truck_ctx_acquire(truck, 0u, 0u, 0ULL, 0);
    if (ctx) {
        spin_lock_acquire(&ctx->lock);
        if (ctx->throttle.valid && ctx->throttle.last_ms != 0ULL &&
            now_ms >= ctx->throttle.last_ms &&
            (now_ms - ctx->throttle.last_ms) <= 2000ULL) {
            thr = ctx->throttle.throttle;
            brk = ctx->throttle.brake;
        }
        spin_lock_release(&ctx->lock);
        twk_truck_ctx_release(ctx);
    }
    if (out_thr) *out_thr = thr;
    if (out_brk) *out_brk = brk;
}

void twk_tctx_set_tc_load(TruckContext *ctx, float load_t, ULONGLONG now_ms)
{
    if (!ctx) return;
    spin_lock_acquire(&ctx->lock);
    ctx->tc_load.load_t = load_t;
    ctx->tc_load.last_ms = now_ms;
    spin_lock_release(&ctx->lock);
}

float twk_tctx_get_tc_load(uintptr_t truck, ULONGLONG now_ms)
{
    float res = 0.0f;
    TruckContext *ctx = twk_truck_ctx_acquire(truck, 0u, 0u, 0ULL, 0);
    if (ctx) {
        spin_lock_acquire(&ctx->lock);
        if (ctx->tc_load.last_ms != 0ULL && now_ms >= ctx->tc_load.last_ms &&
            (now_ms - ctx->tc_load.last_ms) <= 5000ULL) {
            res = ctx->tc_load.load_t;
        }
        spin_lock_release(&ctx->lock);
        twk_truck_ctx_release(ctx);
    }
    return res;
}

float twk_tctx_get_drift_relief(uintptr_t main_body, ULONGLONG now_ms)
{
    float relief = 0.0f;
    TruckContext *ctx = twk_truck_ctx_acquire_by_body(main_body, now_ms);
    if (ctx) {
        spin_lock_acquire(&ctx->lock);
        if (ctx->aniso.last_ms != 0ULL && now_ms >= ctx->aniso.last_ms &&
            (now_ms - ctx->aniso.last_ms) <= 200ULL) {
            relief = ctx->aniso.drift_relief;
        }
        spin_lock_release(&ctx->lock);
        twk_truck_ctx_release(ctx);
    }
    return relief;
}

int twk_tctx_trace_due(uintptr_t truck, ULONGLONG tick_ms, unsigned int interval_ms)
{
    unsigned int i;
    if (!truck || tick_ms == 0ULL) return 1;
    for (i = 0u; i < TWK_TRUCK_CTX_CAP; i++) {
        if (__atomic_load_n(&g_truck_ctxs[i].truck, __ATOMIC_RELAXED) == truck) {
            ULONGLONG lt = __atomic_load_n(&g_truck_ctxs[i].trace.last_trace_ms, __ATOMIC_RELAXED);
            if (lt != 0ULL && tick_ms >= lt && (tick_ms - lt) < (ULONGLONG)interval_ms &&
                __atomic_load_n(&g_truck_ctxs[i].truck, __ATOMIC_RELAXED) == truck) {
                return 0;
            }
            return 1;
        }
    }
    return 1;
}
