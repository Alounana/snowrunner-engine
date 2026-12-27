#include "../tweaks_internal.h"

/* Wheel basis follows steering, not tire spin. Project hub velocity into
 * the rolling plane: a vertical landing must not look like wheelspin. */
static float dot_tire(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

int tire_motion_sample(TireMotion *m, uintptr_t wheel, uintptr_t wb, float fwd[3])
{
    const float *dir = (const float *)(wheel + OFF_WHEEL_FORWARD);
    const float *axis = (const float *)(wheel + OFF_WHEEL_AXLE);
    const float *v = (const float *)(wb + OFF_BODY_LINVEL);
    float f2 = dot_tire(dir, dir), a2 = dot_tire(axis, axis);
    if (!(f2 > .25f && f2 < 2 && a2 > .25f && a2 < 2)) return 0;
    float inv = 1 / sqrtf(f2);
    for (int k = 0; k < 3; k++)
        fwd[k] = dir[k] * inv;
    float skew = dot_tire(fwd, axis);
    float side2 = a2 - skew * skew;
    if (!(side2 > .25f)) return 0;
    float along = dot_tire(v, fwd);
    float lateral = (dot_tire(v, axis) - skew * along) / sqrtf(side2);
    if (!(fabsf(along) < 150 && fabsf(lateral) < 150)) return 0;
    m->angle = atan2f(fabsf(lateral), sqrtf(along * along + 2.25f));
    float omega = sr_rd_f32(wheel, OFF_WHEEL_ANGVEL);
    float radius = sr_rd_f32(wheel, OFF_WHEEL_RADIUS_EFF);
    if (!(radius > .05f && radius < 5)) radius = sr_rd_f32(wheel, OFF_WHEEL_RADIUS);
    m->spin = 0;
    if (radius > .05f && radius < 5 && fabsf(omega) < 500) {
        float rim = fabsf(omega) * radius;
        m->spin = fmaxf(0, rim - fabsf(along)) / fmaxf(2, rim);
    }
    m->mud = sr_rd_f32(wheel, OFF_WHEEL_MUD_DEPTH);
    m->water = sr_rd_f32(wheel, OFF_WHEEL_WATER_DEPTH);
    m->asphalt = sr_rd_u8(wheel, OFF_WHEEL_ASPHALT) != 0;
    return isfinite(m->mud) && isfinite(m->water);
}

static float soil_weight(float mud, float water)
{
    return (1 - level_smoothstep(mud, .055f, .22f)) * (1 - level_smoothstep(water, .025f, .14f));
}

/* Apply after filtering so braking through 30 km/h leaves no residual slip. */
float corner_slip_speed_weight(float speed_mps)
{
    return clampf_s((speed_mps * 3.6f - 30.f) / 30.f, 0, 1);
}

/* Blend the ellipse itself, not an estimated vanilla coefficient. The
 * solver may already have a smaller radius from tire material or soft mud.
 * Keep the native longitudinal semi-axis: the solver spends the same
 * friction budget on drive/braking and side force. */
TireGrip tire_grip_target(const TireMotion *m)
{
    int dirt = !m->asphalt;
    float moving = level_smoothstep(m->forward, .25f, 3.2f) * level_smoothstep(m->speed, .7f, dirt ? 5.5f : 8.f);
    float weight = moving * level_smoothstep(m->upright, .64f, .85f) * soil_weight(m->mud, m->water);
    float steer = level_smoothstep(fabsf(m->steer), .035f, .63f);
    float yaw = level_smoothstep(fabsf(m->yaw), .065f, .56f);
    float turn = fmaxf(steer, yaw);
    float fast = level_smoothstep(m->speed, 3.2f, 12);
    float slip = level_smoothstep(m->angle, .018f, .22f);
    float spin = m->driven ? level_smoothstep(m->spin, .025f, .33f) : 0;
    float loose = dirt ? level_smoothstep(m->mud, 0, .075f) : 0;
    float brake = level_smoothstep(m->brake, .04f, .65f);
    float drive = m->driven ? level_smoothstep(m->throttle, .12f, .88f) * (1 - brake) : 0;
    float hand = m->handbrake && !m->front ? level_smoothstep(m->speed, 1, 6) : 0;
    float push = fast * turn * drive;
    float side = level_smoothstep(m->beta, .055f, .32f);
    float risk = level_smoothstep(m->outward, .025f, .28f);
    float activity = fmaxf(hand, fmaxf(risk, fmaxf(slip, turn * (.38f + .62f * fast))));
    if (dirt) activity = fmaxf(activity, .23f + .30f * spin);
    TireGrip out = { 0 };
    out.speed_weight = corner_slip_speed_weight(m->speed);
    out.limit = weight;
    out.blend = weight * activity;
    out.drift = weight * side * fmaxf(hand, turn);
    /* Ease dirt cornering loss even when the ellipse hits its floor.
     * Bias the rear gently and yield to outward roll protection. */
    int settle = dirt && !m->scout && !m->handbrake;
    float support = settle ? fast * fmaxf(turn, side) * (1 - risk) : 0;
    out.blend *= 1 - support * (m->front ? .05f : .08f);
    float reference = dirt ? 2 : 1.5f;
    float xml = m->xml > .05f && isfinite(m->xml) ? clampf_s(m->xml, .30f, 3.5f) : reference;
    float base = (dirt ? g_corner_lat_dirt : g_corner_lat_asphalt) * clampf_s(sqrtf(xml / reference), .65f, 1.35f);
    base = minf_s(base, sqrtf(xml * (dirt ? 1.2f : .90f)));
    float drop = clampf_s(g_corner_slip_drop, 0, .6f);
    float scale = 1;
    if (dirt) {
        /* A broad shoulder around initial slip, then a shallow sliding
         * plateau. Only driven tires trade additional grip for wheelspin. */
        scale -= .065f + .085f * loose;
        scale -= drop * (.34f * slip + .22f * fast * turn + .24f * spin * drive);
        if (!m->front) {
            scale -= drop * (.22f * push + .08f * side);
            scale += support * drop * (.08f * push + .03f * side);
        }
    } else {
        scale -= drop * (.80f * fast * turn + .16f * slip) * (m->front ? .90f : 1);
    }
    if (m->scout && !m->front) {
        float power = clampf_s(push * drop / .28f, 0, 1);
        float drift = g_scout_drift_rear * (dirt ? .92f : 1);
        scale += (minf_s(scale, drift) - scale) * power;
        scale += (minf_s(scale, drift * .80f) - scale) * hand;
    } else if (!m->front) {
        scale *= 1 - .25f * hand;
    }
    /* Keep the front steerable. Restore rear support progressively when
     * the driver lifts or the body angle is already large. */
    if (!m->front && !m->handbrake) {
        float recovery = fmaxf(level_smoothstep(m->beta, .38f - .14f * support, .86f), side * (1 - drive) * .58f);
        scale += fmaxf(0, .88f - scale) * recovery;
    }
    scale *= 1 - .12f * risk;
    out.mu = clampf_s(base * scale, m->scout ? .25f : .38f, 2);
    out.floor = m->scout ? .25f : .42f;
    return out;
}

TireGrip tire_grip_step(TireGrip old, TireGrip target, float dt)
{
    if (!(dt > 0 && dt <= .05f)) return (TireGrip){ 0 };
    if (!(old.mu > 0)) old.mu = target.mu;
    float engage = 1 - expf(-dt / .048f);
    float recover = 1 - expf(-dt / .115f);
    target.mu = old.mu + (target.mu - old.mu) * (target.mu < old.mu ? engage : recover);
    target.blend = old.blend + (target.blend - old.blend) * (target.blend > old.blend ? engage : recover);
    target.drift = old.drift + (target.drift - old.drift) * (target.drift > old.drift ? engage : recover);
    /* No stale dry-road reduction after driving into deep water or slowing to a crawl. */
    target.blend = minf_s(target.blend, target.limit);
    target.drift = minf_s(target.drift, target.limit);
    return target;
}

float tire_ellipse_ratio(TireGrip g, float normal, float longitudinal)
{
    if (!(normal > 0 && longitudinal > 1e-6f && g.mu > 0 && g.blend > 0 && g.blend <= 1 && isfinite(normal) &&
          isfinite(longitudinal)))
        return 1;
    float ratio = clampf_s(g.mu * normal / longitudinal, g.floor, 1);
    return 1 - g.speed_weight * g.blend * (1 - ratio);
}

/* Only called on a verified player heightfield. Ease the first millimeters
 * of rolling contact, leaving static load, landings and deep support intact. */
float tire_soil_tau(uintptr_t wheel, uintptr_t wb, float tau, float depth, float up)
{
    if (!(tau > 0 && tau <= 1 && depth >= 0 && depth < .10f && up > .70f) || sr_rd_u8(wheel, OFF_WHEEL_ASPHALT) ||
        sr_rd_u8(wheel, OFF_WHEEL_ON_ICE))
        return tau;
    const float *v = (const float *)(wb + OFF_BODY_LINVEL);
    const float *dir = (const float *)(wheel + OFF_WHEEL_FORWARD);
    float along = dot_tire(v, dir);
    const float *susp = (const float *)(wheel + OFF_WHEEL_UP);
    float len2 = dot_tire(susp, susp);
    float bounce = fabsf(len2 > .5f && len2 < 1.5f ? dot_tire(v, susp) / sqrtf(len2) : v[1]);
    float mud = sr_rd_f32(wheel, OFF_WHEEL_MUD_DEPTH);
    float water = sr_rd_f32(wheel, OFF_WHEEL_WATER_DEPTH);
    if (!(along > 0 && along < 100 && bounce < 3 && isfinite(mud) && isfinite(water))) return tau;
    float give = level_smoothstep(along, 1, 7) * level_smoothstep(up, .70f, .94f) *
                 (1 - level_smoothstep(bounce, .9f, 3)) * (1 - level_smoothstep(depth, .025f, .10f));
    give *= (1 - level_smoothstep(mud, .04f, .15f)) * (1 - level_smoothstep(water, .025f, .09f));
    return tau * (1 - .14f * give);
}

/* Per-window solver observations, independent of verbose trace logging. */
static volatile uint32_t g_soft_count, g_grip_count, g_loss_peak;

void tire_note_contact(int softened, float reduction)
{
    if (softened) __atomic_fetch_add(&g_soft_count, 1u, __ATOMIC_RELAXED);
    if (!(reduction > 0 && reduction <= 1)) return;
    __atomic_fetch_add(&g_grip_count, 1u, __ATOMIC_RELAXED);
    uint32_t value = (uint32_t)(reduction * 10000 + .5f);
    uint32_t old = __atomic_load_n(&g_loss_peak, __ATOMIC_RELAXED);
    while (old < value &&
           !__atomic_compare_exchange_n(&g_loss_peak, &old, value, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
    }
}

void tire_drain_contacts(GripReport *out)
{
    uint32_t soft = __atomic_exchange_n(&g_soft_count, 0u, __ATOMIC_RELAXED);
    uint32_t applied = __atomic_exchange_n(&g_grip_count, 0u, __ATOMIC_RELAXED);
    uint32_t peak = __atomic_exchange_n(&g_loss_peak, 0u, __ATOMIC_RELAXED);
    if (!out) return;
    out->soft += soft;
    out->applied += applied;
    out->reduction = fmaxf(out->reduction, peak * .0001f);
}
