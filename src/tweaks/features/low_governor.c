#include "../tweaks_internal.h"

/* A = shadow, B = omit only the old brake, C = govern positive drive. */
static int (*local_only)(void);
static unsigned trial;
static volatile LONG lock;
typedef struct {
    uintptr_t action, truck, stack;
    DWORD thread;
    unsigned next, count;
    float ratio;
    int passive;
    int gear, automatic;
    LowControl control;
} LowPass;
static LowPass pass;

void low_trial_configure(int (*quiet)(void), unsigned mode)
{
    local_only = quiet;
    trial = mode;
    memset(&pass, 0, sizeof pass);
}

void low_trial_init(int (*quiet)(void))
{
    low_trial_configure(quiet, g_all_gear_governor ? 4 : 0);
}

int low_trial_armed(void)
{
    return trial != 0;
}

/* Median of unfiltered forward axle projections, before the first wheel impulse. */
int low_curve(float *values, unsigned n, float target, LowControl *c)
{
    if (n < 2 || n > 32 || !(target > 0 && isfinite(target))) return 0;
    for (unsigned i = 0; i < n; i++) {
        float v = values[i];
        if (!(fabsf(v) < 500)) return 0;
        unsigned j = i;
        while (j && values[j - 1] > v) {
            values[j] = values[j - 1];
            --j;
        }
        values[j] = v;
    }
    float w = .5f * (values[n / 2] + values[(n - 1) / 2]);
    c->feedback = w;
    c->target = target;
    if (values[n - 1] - values[0] > fmaxf(1.f, .35f * fabsf(w))) return 0;
    c->fraction = 1.f - twk_smoothstep(.8f * target, target, w);
    return 1;
}

/* Mode 4 controls the final commands independently. Snapshot every axle before
 * the first application, including airborne and unlocked wheels. */
static unsigned all_gears(LowPass *p, const TruckFrameSnapshot *s)
{
    LowControl *c = &p->control;
    int low = s->gear == 1 && !s->is_auto;
    int automatic = s->gear > 0 && s->is_auto;
    if (!s->gear || !s->n_wheels || (low && !(p->ratio > 0 && p->ratio <= 1))) return 1;
    float tq = 0, min_w = 0, opt = 0, raw = 0, up = 0;
    if (!get_tire_comp_gear_params((void *)s->truck, s->gear, &tq, &min_w, &opt, &raw, &up, NULL) ||
        !(raw > .5f && raw < 500))
        return 6;
    c->direction = s->gear < 0 ? -1.f : 1.f;
    c->target = g_wheel_cap * fmaxf(.5f, raw * (low ? p->ratio : 1.f));
    if (automatic) c->target = raw;
    c->start = .8f * c->target;
    if (!(c->target > 0 && isfinite(c->target))) return 6;
    float weight = 0, radius = 0;
    unsigned valid = 0;
    for (unsigned i = 0; i < p->count; i++) {
        uintptr_t e = sr_rd_ptr(s->wheels_beg, i * sizeof(uintptr_t));
        if (!ptr_ok(e)) continue;
        uintptr_t w = sr_rd_ptr(e, OFF_WMODEL_WHEEL);
        if (!ptr_ok(w)) continue;
        float r = sr_rd_f32(w, OFF_WHEEL_RADIUS), share = sr_rd_f32(w, OFF_WHEEL_TORQUE);
        if (share > 0 && share < 1000 && r >= .1f && r <= 5) {
            weight += share;
            radius += share * r;
        }
        uintptr_t body = sr_rd_ptr(w, OFF_WHEEL_WHEEL_BODY);
        if (!ptr_ok(body)) continue;
        const float *x = (const float *)(w + OFF_WHEEL_AXLE), *v = twk_body_angvel(body);
        float len = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
        if (!(len > .9f && len < 1.1f)) continue;
        float speed = c->direction * (v[0] * x[0] + v[1] * x[1] + v[2] * x[2]) / len;
        if (!(fabsf(speed) < 500)) continue;
        c->drive[i].wheel = w;
        c->drive[i].speed = speed;
        c->drive[i].ground = sr_rd_u8(w, OFF_WHEEL_GROUNDED);
        ++valid;
    }
    if (!valid) return 3;
    /* Match shift_observer's torque-weighted radius. Never taper below
     * the loaded upshift demand. Preserve headroom for turn release. */
    if (automatic && weight > .01f && up > 0 && up < 1000) {
        c->up = up * weight / radius;
        c->start = fmaxf(c->start, 1.12f * c->up);
        c->target = fmaxf(c->target, 1.45f * c->up);
    }
    for (unsigned i = 0; i < p->count; i++)
        if (c->drive[i].wheel) c->drive[i].scale = 1.f - twk_smoothstep(c->start, c->target, c->drive[i].speed);
    c->mode = 4;
    return 0;
}

static unsigned prepare(LowPass *p)
{
    uintptr_t a = p->action, t = p->truck, sp = p->stack;
    float throttle = sr_rd_f32(sp, 0x7c), brake = sr_rd_f32(sp, 0x3b0);
    TruckFrameSnapshot s;
    twk_build_frame_snapshot(&s, (void *)a, t, throttle, brake, 0, 0);
    p->count = (unsigned)s.n_wheels;
    p->ratio = sr_rd_f32(a, OFF_ACT_LOW_MULT);
    p->gear = s.gear;
    p->automatic = s.is_auto;
    if (trial == 4) {
        if (!(s.flags & 1u) || twk_truck_action(t) != a || !isfinite(throttle) || !isfinite(brake)) return 1;
        if (s.gear < 0 || s.gear == 1 || (s.gear > 1 && s.is_auto))
            p->control.coast = 1;
        else if (!s.is_auto && s.gear > 1) {
            uintptr_t beg = sr_rd_ptr(a, OFF_ACT_GEARS_BEG), end = sr_rd_ptr(a, OFF_ACT_GEARS_END);
            if (ptr_ok(beg) && ptr_ok(end) && end > beg && end - beg == ((size_t)s.gear + 1) * sizeof(float))
                p->control.coast = 1;
        }
        /* Keep all in-gear overspeed control even while coasting or braking.
         * Do not reinterpret special commands or pedals as active propulsion. */
        p->passive = s.handbrake || !(fabsf(throttle) > 0 && fabsf(throttle) <= 1.01f && fabsf(brake) < .05f) ||
                     !(fabsf(sr_rd_f32(sp, 0x50)) <= .0001f);
        if (p->passive && !p->control.coast) return 1;
        return all_gears(p, &s);
    }
    if (!s.is_player || s.is_remote || s.is_trailer || !(s.flags & 1u) || s.gear != 1 || s.is_auto || s.handbrake ||
        !(throttle > .05f && throttle <= 1.01f && fabsf(brake) < .05f) || !(p->ratio > 0 && p->ratio <= 1) ||
        twk_truck_action(t) != a || !(fabsf(sr_rd_f32(sp, 0x50)) <= .0001f))
        return 1;
    if (!s.difflock || !(fabsf(sr_rd_f32(a, OFF_ACT_STEER_IN)) <= .1f && fabsf(sr_rd_f32(a, OFF_ACT_STEER_RAD)) <= .1f))
        return 2;
    float values[32], radius = 0;
    unsigned n = 0;
    for (unsigned i = 0; i < p->count; i++) {
        uintptr_t ent = sr_rd_ptr(s.wheels_beg, 8u * i);
        if (!ptr_ok(ent)) return 3;
        uintptr_t w = sr_rd_ptr(ent, OFF_WMODEL_WHEEL);
        if (!ptr_ok(w)) return 3;
        int type = sr_rd_i32(w, OFF_WHEEL_TQ_TYPE);
        if (!type || (type == 2 && !s.awd)) continue;
        if (!sr_rd_u8(w, OFF_WHEEL_GROUNDED)) return 4;
        float r = sr_rd_f32(w, OFF_WHEEL_RADIUS);
        if (!(r >= .15f && r <= 3) || (n && fabsf(r - radius) > .05f * radius)) return 5;
        if (!n) radius = r;
        uintptr_t b = sr_rd_ptr(w, OFF_WHEEL_WHEEL_BODY);
        if (!ptr_ok(b)) return 3;
        const float *x = (const float *)(w + OFF_WHEEL_AXLE), *v = twk_body_angvel(b);
        float len = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
        if (!(len > .9f && len < 1.1f)) return 3;
        values[n++] = (v[0] * x[0] + v[1] * x[1] + v[2] * x[2]) / len;
        p->control.drive[i].wheel = w;
    }
    float tq = 0, min = 0, opt = 0, raw = 0, up = 0;
    if (!get_tire_comp_gear_params((void *)t, 1, &tq, &min, &opt, &raw, &up, NULL) || !(raw > .5f && isfinite(raw)))
        return 6;
    if (!low_curve(values, n, g_wheel_cap * fmaxf(.5f, raw * p->ratio), &p->control)) return 7;
    p->control.mode = trial;
    return 0;
}

static float norm3(const float *v)
{
    return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

/* C42B2D. These are precisely the vectors passed unchanged to C42B47 and C42B8A.
 * The separate overspeed call is outside this hook. */
void low_scale(LowControl *c, unsigned i, const float *axis, float *angular, float *linear)
{
    float j = angular[0] * axis[0] + angular[1] * axis[1] + angular[2] * axis[2];
    float l = norm3(linear);
    if (!isfinite(j) || !isfinite(l)) return;
    c->drive[i].angular = j;
    c->drive[i].linear = l;
    float fraction = c->mode == 4 ? c->drive[i].scale : c->fraction;
    /* Ordinary forward/reverse commands have a signed axle component.
     * At full chassis blend only the paired straight-line drive remains. */
    int active = c->mode == 4 ? (j * c->direction > 0 || (fabsf(j) <= 1e-5f && l > 0)) : c->mode == 3 && j > 0;
    if (active && fraction >= 0 && fraction < 1) {
        for (unsigned k = 0; k < 3; k++) {
            angular[k] *= fraction;
            linear[k] *= fraction;
        }
    }
    c->drive[i].sent = angular[0] * axis[0] + angular[1] * axis[1] + angular[2] * axis[2];
    c->drive[i].pushed = norm3(linear);
}

static void low_drive_hook_impl(uintptr_t a, uintptr_t w, unsigned slot, uintptr_t sp)
{
    if (!trial || !g_enabled || !g_on[G_LOW_RANGE_CAP] || !ptr_ok(a) || !ptr_ok(w) || slot >= 32 ||
        (trial != 4 && (twk_act_gear(a) != 1 || sr_rd_u8(a, OFF_ACT_IS_AUTO))))
        return;
    uintptr_t t = twk_act_truck(a);
    if (!ptr_ok(t) || !twk_truck_is_player(t) || twk_truck_is_remote(t) || twk_truck_is_trailer(t)) return;
    DWORD thread = GetCurrentThreadId();
    if (!slot) {
        LowPass fresh = { .action = a, .truck = t, .thread = thread, .stack = sp };
        fresh.control.fraction = 1;
        if (!local_only || !local_only())
            fresh.control.reason = 8;
        else
            fresh.control.reason = prepare(&fresh);
        spin_lock_acquire(&lock);
        pass = fresh;
    } else
        spin_lock_acquire(&lock);
    if (pass.thread == thread && pass.stack == sp && pass.truck == t && pass.action == a && pass.next == slot) {
        ++pass.next;
        LowControl *c = &pass.control;
        if (!c->reason && (!local_only || !local_only())) c->reason = 8;
        if (!pass.passive && !c->reason && c->drive[slot].wheel == w)
            low_scale(c, slot, (const float *)(w + OFF_WHEEL_AXLE), (float *)(sp + 0x90), (float *)(sp + 0xf0));
    }
    spin_lock_release(&lock);
}
TWK_HOOK_WRAP_VOID(low_drive_hook, (uintptr_t a, uintptr_t w, unsigned slot, uintptr_t sp), (a, w, slot, sp))

/* C42D5B is downstream of both regular drive vectors and upstream of
 * C42D75 only. Leave the original motion call and the later foot brake intact. */
static void gear_coast_hook_impl(uintptr_t a, uintptr_t w, unsigned slot, uintptr_t sp)
{
    if (trial != 4 || slot >= 32 || !ptr_ok(a) || !ptr_ok(w) || !g_enabled || !g_on[G_LOW_RANGE_CAP]) return;
    spin_lock_acquire(&lock);
    LowControl *c = &pass.control;
    if (pass.action == a && pass.truck == twk_act_truck(a) && pass.stack == sp && pass.thread == GetCurrentThreadId() &&
        pass.next == slot + 1 && pass.gear != 0 && pass.gear == twk_act_gear(a) &&
        pass.automatic == sr_rd_u8(a, OFF_ACT_IS_AUTO) && c->mode == 4 && !c->reason && local_only && local_only() &&
        c->drive[slot].wheel == w) {
        const float *axis = (const float *)(w + OFF_WHEEL_AXLE);
        float *j = (float *)(sp + 0x90);
        float along = j[0] * axis[0] + j[1] * axis[1] + j[2] * axis[2];
        if (isfinite(along)) {
            c->drive[slot].extra = along;
            if (c->coast > 0 && along * c->direction < -1e-5f)
                for (unsigned k = 0; k < 3; k++)
                    j[k] = 0;
            c->drive[slot].extra_sent = j[0] * axis[0] + j[1] * axis[1] + j[2] * axis[2];
        }
    }
    spin_lock_release(&lock);
}
TWK_HOOK_WRAP_VOID(gear_coast_hook, (uintptr_t a, uintptr_t w, unsigned slot, uintptr_t sp), (a, w, slot, sp))

/* Consume exactly once after the paired brake call. No wheel pointer is dereferenced here. */
void low_finish(const TruckFrameSnapshot *s, LowControl *out)
{
    out->mode = 0;
    out->reason = 9;
    if (!trial || !s->is_player) return;
    spin_lock_acquire(&lock);
    if (pass.action == s->action && pass.truck == s->truck && pass.thread == GetCurrentThreadId()) {
        if (pass.control.reason ||
            (pass.count == pass.next && pass.count == s->n_wheels && s->gear == pass.gear &&
             s->is_auto == pass.automatic &&
             (s->gear != 1 || s->is_auto || sr_rd_f32(s->action, OFF_ACT_LOW_MULT) == pass.ratio)))
            *out = pass.control;
        pass.action = 0;
    }
    spin_lock_release(&lock);
}
