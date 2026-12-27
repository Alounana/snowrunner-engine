#include "../truck_ctx.h"
#include <math.h>
#include "../../sr_core/sr_common.h"
#include "../offsets.h"

/* Left/right is an arcade heading adjustment about world Y. Do not rotate
 * the linear velocity with the chassis or correct pitch and roll. */
static int air_wheels_clear(const TruckFrameSnapshot *s)
{
    if (!ptr_ok(s->wheels_beg) || s->n_wheels < 2 || s->n_wheels > 32 ||
        s->wheels_end - s->wheels_beg != s->n_wheels * sizeof(uintptr_t))
        return 0;

    /* Include unpowered axles. A missing wheel is not evidence of flight. */
    for (size_t i = 0; i < s->n_wheels; ++i) {
        uintptr_t model = sr_rd_ptr(s->wheels_beg, i * sizeof(uintptr_t));
        if (!ptr_ok(model)) return 0;
        uintptr_t wheel = sr_rd_ptr(model, OFF_WMODEL_WHEEL);
        if (!ptr_ok(wheel) || sr_rd_u8(wheel, OFF_WHEEL_GROUNDED)) return 0;
        float water = sr_rd_f32(wheel, OFF_WHEEL_WATER_DEPTH);
        float mud = sr_rd_f32(wheel, OFF_WHEEL_MUD_DEPTH);
        if (!(water <= 0.06f && mud <= 0.06f) || !isfinite(water) || !isfinite(mud)) return 0;
    }
    return 1;
}

static int air_player_valid(const TruckFrameSnapshot *s, float rate)
{
    return rate > 0 && rate <= 180 && s->is_player && !s->is_remote && !s->is_trailer && s->has_body &&
           ptr_ok(s->action) && ptr_ok(s->main_body) && s->dt > 1e-5f && s->dt <= 0.05f && s->float_righting == 0 &&
           s->up[1] > 0.15f && s->up[1] <= 1.01f && fabsf(s->linvel[1]) < 100 && air_wheels_clear(s);
}

/* Ground flags update at render cadence. A small upward launch qualifies
 * immediately. A level drop needs evidence of falling, not a minimum jump
 * height. */
static int air_flight(struct TwkAirSteer *a, const TruckFrameSnapshot *s)
{
    float vy = s->linvel[1];
    if (a->body != s->main_body || a->action != s->action || s->now_ms - a->last_ms > 150) {
        *a = (struct TwkAirSteer){ .body = s->main_body, .action = s->action };
    }
    float dt = a->prev_dt;
    float dv = vy - a->prev_vy;
    a->prev_dt = s->dt;
    a->prev_vy = vy;
    a->last_ms = s->now_ms;

    if (vy > 0.25f || (dt > 0 && dv < -2 * dt && dv > -24 * dt)) {
        a->free_time = 0.04f;
    } else {
        /* Bridge short suspension oscillations around the apex. */
        a->free_time = fmaxf(0, a->free_time - dt);
    }
    if (a->free_time > 0) return 1;
    a->assisted = 0;
    return 0;
}

static float air_delta(struct TwkAirSteer *a, float input, float yaw, float rate, float dt)
{
    /* +input points right, i.e. negative angular velocity about +Y.
     * Preserve analog precision and remove stick noise around center. */
    float strength = fminf(1, fmaxf(0, (fabsf(input) - 0.06f) / 0.94f));
    float limit = rate * 0.01745329252f;
    float step = limit * 10 * dt;
    float delta;
    if (strength > 0) {
        float target = -copysignf(limit * strength, input);
        delta = fmaxf(-step, fminf(step, target - yaw));
        /* Opposite lock may cancel a pre-existing spin. Only track the
         * part that actually created rotation in the requested direction. */
        if (a->assisted * yaw <= 0) a->assisted = 0;
        float next = yaw + delta;
        if (next * target <= 0) {
            a->assisted = 0;
        } else {
            float added = copysignf(1, target) * (a->assisted + delta);
            a->assisted = copysignf(fminf(fabsf(next), fmaxf(0, added)), target);
        }
    } else {
        /* No input on this jump means no angular damping. Never brake
         * through zero or spend unused correction on a later impact. */
        if (a->assisted * yaw <= 0) {
            a->assisted = 0;
            return 0;
        }
        float remaining = fminf(fabsf(yaw), fabsf(a->assisted));
        float cut = fminf(remaining, step);
        delta = -copysignf(cut, yaw);
        a->assisted = copysignf(remaining - cut, yaw);
    }
    return delta;
}

void air_steer_step(TruckContext *ctx, const TruckFrameSnapshot *s, float rate_deg)
{
    struct TwkAirSteer *a = &ctx->air_steer;
    if (!air_player_valid(s, rate_deg)) {
        if (a->body) *a = (struct TwkAirSteer){ 0 };
        return;
    }
    if (!air_flight(a, s)) return;

    float input = sr_rd_f32(s->action, OFF_ACT_STEER_IN);
    const float *av = twk_body_angvel(s->main_body);
    if (!(fabsf(input) <= 1.1f && fabsf(av[0]) < 50 && fabsf(av[1]) < 50 && fabsf(av[2]) < 50)) {
        *a = (struct TwkAirSteer){ 0 };
        return;
    }
    if (fabsf(input) <= 0.06f && !a->assisted) return;

    uintptr_t motion = s->main_body + OFF_BODY_MOTION;
    uintptr_t vt = sr_rd_ptr(s->main_body, OFF_BODY_MOTION);
    uintptr_t setter = ptr_ok(vt) ? sr_rd_ptr(vt, OFF_MOTION_VT_SET_AV) : 0;
    if (!ptr_ok(setter)) {
        a->assisted = 0;
        return;
    }
    float delta = air_delta(a, input, av[1], rate_deg, s->dt);
    if (!delta) return;
    __attribute__((aligned(16))) float next[4] = { av[0], av[1] + delta, av[2], 0 };
    ((void (*)(void *, const float *))setter)((void *)motion, next);
}
