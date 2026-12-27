#include "../tweaks_internal.h"

/* Capture the scalar at the common end of both wheel command paths. The
 * caller still converts it into reaction and axle impulses. Zero is a valid
 * measurement only if we saw the entire wheel loop. No game state writes. */
static void shift_torque_hook_impl(uintptr_t action, float torque)
{
    if (!g_offroad_prof || !ptr_ok(action) || !sr_rd_u8(action, OFF_ACT_IS_AUTO) || twk_act_gear(action) < 1) return;
    uintptr_t truck = twk_act_truck(action);
    if (!ptr_ok(truck) || !twk_truck_is_player(truck) || twk_truck_is_remote(truck) || twk_truck_is_trailer(truck))
        return;
    TruckContext *ctx = twk_truck_ctx_acquire(truck, 0, 0, 0, 0);
    if (!ctx) return;
    spin_lock_acquire(&ctx->lock);
    if (ctx->drive_sample.action != action) {
        ctx->drive_sample.action = action;
        ctx->drive_sample.sum_abs = 0;
        ctx->drive_sample.wheels = 0;
    }
    ctx->drive_sample.sum_abs += fabsf(torque);
    ctx->drive_sample.wheels++;
    spin_lock_release(&ctx->lock);
    twk_truck_ctx_release(ctx);
}

TWK_HOOK_WRAP_VOID(shift_torque_hook, (uintptr_t action, float torque), (action, torque))

/* Use the same weighted radius and gear vector as the stock gear query.
 * Reading the cached corrections avoids calling the game or touching the
 * live tire cache from the decision hook. Slot 0 is reverse, last slot is H. */
static int read_bands(const TruckFrameSnapshot *s, ShiftObservation *o, ShiftBand *bands, float curve, float top)
{
    uintptr_t beg = sr_rd_ptr(s->action, OFF_ACT_GEARS_BEG);
    uintptr_t end = sr_rd_ptr(s->action, OFF_ACT_GEARS_END);
    if (!ptr_ok(beg) || !ptr_ok(end) || end <= beg || ((end - beg) & 3u) || (end - beg) / 4u > SHIFT_MAX_GEARS + 2u ||
        (end - beg) / 4u < (unsigned)s->gear + 2u || !ptr_ok(s->wheels_beg) || !s->n_wheels || s->n_wheels > 32 ||
        s->wheels_end - s->wheels_beg != s->n_wheels * sizeof(uintptr_t))
        return 0;
    float weight = 0, radius = 0;
    for (size_t i = 0; i < s->n_wheels; ++i) {
        uintptr_t model = sr_rd_ptr(s->wheels_beg, i * sizeof(uintptr_t));
        if (!ptr_ok(model)) return 0;
        uintptr_t w = sr_rd_ptr(model, OFF_WMODEL_WHEEL);
        if (!ptr_ok(w)) return 0;
        float share = sr_rd_f32(w, OFF_WHEEL_TORQUE);
        if (!(share >= 0 && share < 1000)) return 0;
        if (!share) continue;
        float r = sr_rd_f32(w, OFF_WHEEL_RADIUS);
        float omega = sr_rd_f32(w, OFF_WHEEL_ANGVEL);
        float mud = sr_rd_f32(w, OFF_WHEEL_MUD_DEPTH);
        if (!(r >= 0.1f && r <= 5) || !isfinite(mud) || !(fabsf(omega) < 10000)) return 0;
        radius += share * r;
        weight += share;
        o->driven++;
        if (sr_rd_u8(w, OFF_WHEEL_GROUNDED)) {
            o->grounded++;
            o->rim += r * fabsf(omega);
            o->mud = fmaxf(o->mud, mud);
        }
    }
    if (o->grounded) o->rim /= (float)o->grounded;
    if (!(weight > 0.01f && curve > 0 && curve <= 1 && top > 0 && top <= 1)) return 0;
    radius /= weight;
    for (int i = 1; i <= s->gear; ++i) {
        float w = sr_rd_f32(beg, (size_t)i * sizeof(float));
        if (!(w > 0 && w < 1000)) return 0;
        bands[i].peak = w * curve * radius;
        bands[i].up = (0.9f * w + 2) * radius * top;
        bands[i].limit = fmaxf((2 * w + 5) * radius * top, bands[i].peak + 0.5f * radius);
    }
    o->top_gear = (int)((end - beg) / sizeof(float)) - 2;
    return 1;
}

static unsigned shift_epoch;
void shift_control_reset(void)
{
    __atomic_fetch_add(&shift_epoch, 1u, __ATOMIC_RELEASE);
}

static void clear_controller(TruckContext *ctx)
{
    ctx->shift_memory = (TwkShiftMemory){ 0 };
    memset(&ctx->handover, 0, sizeof(ctx->handover));
    ctx->decision.valid = 0;
}

void shift_leave_auto(TruckContext *ctx, const TruckFrameSnapshot *s)
{
    spin_lock_acquire(&ctx->lock);
    clear_controller(ctx);
    /* The post-drive step observes H. Consume it before the next automatic drive step. */
    if (s && s->is_player && !s->is_remote && !s->is_trailer && !s->is_auto && (s->flags & 1u) && s->gear >= 2 &&
        s->gear <= SHIFT_MAX_GEARS + 1 && ptr_ok(s->action)) {
        uintptr_t beg = sr_rd_ptr(s->action, OFF_ACT_GEARS_BEG);
        uintptr_t end = sr_rd_ptr(s->action, OFF_ACT_GEARS_END);
        if (ptr_ok(beg) && ptr_ok(end) && end > beg && end - beg == (s->gear + 1u) * sizeof(float)) {
            ctx->shift_memory.previous_high = s->gear;
            ctx->shift_memory.action = s->action;
            ctx->shift_memory.last_ms = s->now_ms;
            ctx->shift_memory.epoch = __atomic_load_n(&shift_epoch, __ATOMIC_ACQUIRE);
        }
    }
    memset(&ctx->drive_sample, 0, sizeof(ctx->drive_sample));
    spin_lock_release(&ctx->lock);
}

static void read_transmission(uintptr_t a, ShiftObservation *o)
{
    o->active = 1;
    o->steer_rad = sr_rd_f32(a, OFF_ACT_STEER_RAD);
    o->pending = sr_rd_i32(a, OFF_ACT_PENDING_GEAR);
    o->delay = sr_rd_f32(a, OFF_ACT_SHIFT_TIMER);
    o->base = sr_rd_f32(a, OFF_ACT_SHIFT_BASE);
    o->cut = sr_rd_f32(a, OFF_ACT_SHIFT_CUT);
    o->load = sr_rd_f32(a, OFF_ACT_DRIVE_LOAD);
}

/* Authorize just this physics step. Do not bridge neutral, braking, an
 * unrelated shift, or a skipped pass through the load-clear branch. */
static void arm_drive(TruckContext *ctx, const TruckFrameSnapshot *s, const ShiftBand *bands, const ShiftObservation *o,
                      unsigned epoch)
{
    ctx->handover.used = 0;
    int eligible = g_shift_handover && s->throttle > .15f && fabsf(s->brake) <= .02f && !s->handbrake && o->load >= 0 &&
                   isfinite(o->load);
    int light_dip = ctx->handover.active && o->cut > 0 && s->throttle >= ctx->handover.entry_throttle - .12f;
    int powered = eligible && (ctx->shift_memory.lift <= 0 || light_dip) && o->grounded && o->grounded * 2 >= o->driven;
    if (!eligible || ctx->handover.ready || ctx->handover.target != s->gear || ctx->handover.action != s->action ||
        ctx->handover.epoch != epoch || !(o->cut > 0))
        ctx->handover.active = 0;
    /* Track the same cooldown through brief pedal dips and contact loss.
     * Consume each paused hook too, so skipped or restarted cuts cannot resume. */
    if (ctx->handover.active) {
        ctx->handover.pause_s = powered ? 0 : ctx->handover.pause_s + s->dt;
        if (ctx->handover.pause_s > .20f) ctx->handover.active = 0;
    }
    if (powered && o->cut <= 0 && o->base > 0 && o->base <= 2 && o->remaining == 0 && o->suggested > 0 &&
        o->suggested < s->gear) {
        int target = o->suggested;
        ctx->handover.action = s->action;
        ctx->handover.target = target;
        ctx->handover.epoch = epoch;
        ctx->handover.total = o->base + 0.05f * (float)(s->gear - target - 1);
        ctx->handover.entry_throttle = s->throttle;
        ctx->handover.pause_s = 0;
        ctx->handover.last_cut = 0;
        ctx->handover.held = 0;
        ctx->handover.tolerance = fminf(s->dt + .0005f, .2f * o->base);
        float ratio = fminf(1, bands[target].peak / bands[s->gear].peak);
        float softness = o->reason == SHIFT_SPIN ? 0.5f : 0.9f;
        ctx->handover.initial = fminf(o->load, s->throttle) * sqrtf(ratio) * softness;
        ctx->handover.active = 1;
    }
    ctx->handover.ready = ctx->handover.active;
}

static int32_t smart_autoshift_hook_impl(unsigned char *action, int32_t cur, int32_t want, float dt, float throttle,
                                         float brake)
{
    uintptr_t a = (uintptr_t)action;
    if (!ptr_ok(a)) return want;
    uintptr_t truck = twk_act_truck(a);
    int local =
        ptr_ok(truck) && twk_truck_is_player(truck) && !twk_truck_is_remote(truck) && !twk_truck_is_trailer(truck);
    if (!local || cur < 1 || want < 1 || !sr_rd_u8(a, OFF_ACT_IS_AUTO)) {
        if (local) {
            TruckContext *old = twk_truck_ctx_acquire(truck, 0, 0, 0, 0);
            if (old) {
                shift_leave_auto(old, NULL);
                twk_truck_ctx_release(old);
            }
        }
        if (sr_rd_i32(a, OFF_ACT_PENDING_GEAR) != want) {
            *(float *)(a + OFF_ACT_SHIFT_TIMER) = 0.5f;
            *(int32_t *)(a + OFF_ACT_PENDING_GEAR) = want;
        }
        return want;
    }

    TruckFrameSnapshot s;
    twk_build_frame_snapshot(&s, action, truck, throttle, brake, dt, GetTickCount64());
    TruckContext *ctx = twk_truck_ctx_acquire(truck, s.chassis, s.main_body, s.now_ms, 1);
    ShiftObservation o = { 0 };
    read_transmission(a, &o);
    if (ctx) {
        ShiftBand bands[SHIFT_MAX_GEARS + 1];
        unsigned epoch = __atomic_load_n(&shift_epoch, __ATOMIC_ACQUIRE);
        spin_lock_acquire(&ctx->lock);
        TwkShiftMemory *m = &ctx->shift_memory;
        if (m->epoch != epoch || m->action != a || s.now_ms < m->last_ms || s.now_ms - m->last_ms > 250)
            clear_controller(ctx);
        if (m->previous_high) {
            /* C431D0 excludes H from the skipped-gear penalty. Ignore a sub-millisecond timer tail. */
            if (cur < m->previous_high && s.gear == cur && (s.flags & 1u) && o.cut >= 0 && o.cut < .001f &&
                o.cut < o.base && isfinite(o.base) && o.base > 0) {
                *(float *)(a + OFF_ACT_SHIFT_CUT) = o.base;
                o.cut = o.base;
            }
            clear_controller(ctx);
        }
        m->epoch = epoch;
        int tire = g_on[G_TIRE_RADIUS] && ctx->tire_k.valid;
        if (s.has_body && cur <= SHIFT_MAX_GEARS && s.gear == cur &&
            read_bands(&s, &o, bands, tire ? ctx->tire_k.inv_c : 1, tire ? ctx->tire_k.inv_t : 1))
            shift_predict(m, &s, bands, &o);
        if (o.suggested) {
            arm_drive(ctx, &s, bands, &o, epoch);
            ctx->decision.valid = 1;
            ctx->decision.reason = o.reason;
            ctx->decision.suggested = o.suggested;
            ctx->decision.delta = o.pedal_delta;
            ctx->decision.accel = o.accel;
            ctx->decision.wait = o.wait;
            ctx->decision.up = o.up;
            ctx->decision.floor = o.floor;
        } else {
            clear_controller(ctx);
        }
        spin_lock_release(&ctx->lock);
        twk_truck_ctx_release(ctx);
    }
    /* The game still applies the selected gear and sets its cooldown.
     * A missing sample holds the gear and cancels an obsolete pending change. */
    int target = o.suggested ? o.suggested : cur;
    *(int32_t *)(a + OFF_ACT_PENDING_GEAR) = target;
    *(float *)(a + OFF_ACT_SHIFT_TIMER) = o.remaining;
    if (target != cur && !o.remaining && g_event_log && g_smart_shift_log_count < 32 &&
        InterlockedIncrement(&g_smart_shift_log_count) <= 32) {
        char line[160], *p = ps(line, "[SmartShift] cur=");
        p = pu(p, (unsigned)cur);
        p = ps(p, " target=");
        p = pu(p, (unsigned)target);
        p = ps(p, " stock=");
        p = pu(p, (unsigned)want);
        p = ps(p, " reason=");
        p = pu(p, (unsigned)o.reason);
        p = ps(p, " wait=");
        p = pf2(p, o.wait);
        *p = 0;
        log_line(line);
    }
    return target;
}
TWK_HOOK_WRAP(int32_t, smart_autoshift_hook,
              (unsigned char *action, int32_t cur, int32_t want, float dt, float throttle, float brake),
              (action, cur, want, dt, throttle, brake))

static int shift_handover_hook_impl(uintptr_t action, float throttle)
{
    if (!g_shift_handover || !ptr_ok(action) || !sr_rd_u8(action, OFF_ACT_IS_AUTO)) return 0;
    uintptr_t truck = twk_act_truck(action);
    if (!ptr_ok(truck) || !twk_truck_is_player(truck) || twk_truck_is_remote(truck) || twk_truck_is_trailer(truck))
        return 0;
    TruckContext *ctx = twk_truck_ctx_acquire(truck, 0, 0, 0, 0);
    if (!ctx) return 0;
    spin_lock_acquire(&ctx->lock);
    float cut = sr_rd_f32(action, OFF_ACT_SHIFT_CUT);
    float total = ctx->handover.total, last = ctx->handover.last_cut;
    float load = sr_rd_f32(action, OFF_ACT_DRIVE_LOAD);
    int ok = ctx->handover.ready && ctx->handover.epoch == __atomic_load_n(&shift_epoch, __ATOMIC_ACQUIRE) &&
             ctx->handover.action == action && twk_act_gear(action) == ctx->handover.target && throttle > 0.15f &&
             isfinite(throttle) && !sr_rd_u8(action, OFF_ACT_HANDBRAKE) && isfinite(load) && load >= 0 && cut > 0 &&
             total > 0 &&
             (last > 0 ? (cut < last || (cut == last && !ctx->handover.held))
                       : fabsf(cut - total) <= ctx->handover.tolerance);
    ctx->handover.ready = 0;
    if (ok) {
        ctx->handover.held = cut == last;
        ctx->handover.last_cut = cut;
    } else {
        ctx->handover.active = 0;
    }
    ok = ok && ctx->handover.pause_s == 0;
    if (ok) {
        float x = fmaxf(0, 1 - cut / total);
        float f = ctx->handover.initial;
        float cap = f + (1 - f) * x * x * (3 - 2 * x);
        *(float *)(action + OFF_ACT_DRIVE_LOAD) = fminf(load, fminf(throttle, cap));
        ctx->handover.used = 1;
    }
    spin_lock_release(&ctx->lock);
    twk_truck_ctx_release(ctx);
    return ok;
}
TWK_HOOK_WRAP(int, shift_handover_hook, (uintptr_t action, float throttle), (action, throttle))

void shift_observe(TruckContext *ctx, const TruckFrameSnapshot *s, ShiftObservation *o)
{
    *o = (ShiftObservation){ .torque = NAN };
    float curve = 1, top = 1;
    spin_lock_acquire(&ctx->lock);
    if (ctx->drive_sample.action == s->action) {
        o->sampled = ctx->drive_sample.wheels;
        if (o->sampled && o->sampled == s->n_wheels && !s->handbrake && fabsf(s->brake) <= 0.02f)
            o->torque = ctx->drive_sample.sum_abs;
    }
    memset(&ctx->drive_sample, 0, sizeof(ctx->drive_sample));
    if (g_on[G_TIRE_RADIUS] && ctx->tire_k.valid) {
        curve = ctx->tire_k.inv_c;
        top = ctx->tire_k.inv_t;
    }
    if (ctx->decision.valid && ctx->shift_memory.action == s->action) {
        o->handover = ctx->handover.used;
        o->suggested = ctx->decision.suggested;
        o->reason = ctx->decision.reason;
        o->wait = ctx->decision.wait;
        o->accel = ctx->decision.accel;
        o->pedal_delta = ctx->decision.delta;
        o->up = ctx->decision.up;
        o->floor = ctx->decision.floor;
    }
    ctx->decision.valid = ctx->handover.used = 0;
    spin_lock_release(&ctx->lock);
    if (!s->is_player || s->is_remote || s->is_trailer || !s->is_auto || s->gear < 1 || s->gear > SHIFT_MAX_GEARS ||
        !ptr_ok(s->action))
        return;
    read_transmission(s->action, o);
    ShiftBand bands[SHIFT_MAX_GEARS + 1];
    if (read_bands(s, o, bands, curve, top) && !o->suggested) {
        o->up = bands[s->gear].up;
        o->floor = NAN; /* No valid decision this step. */
        if (o->cut > 0) o->reason = SHIFT_CUT;
    }
}
