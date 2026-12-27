#include "../tweaks_internal.h"

/* Only observed speed loss may be queued. The floor is a target, never
 * a second independent credit. Clear on recovery so there is no delayed push. */
float terrain_carry_release(TwkCarryState *s, float loss, float floor_gap, float room, float strength, float dt)
{
    if (!(room > 0 && strength > 0.001f && dt > 0 && dt <= 0.05f) || !isfinite(room) || !isfinite(loss) ||
        !isfinite(floor_gap) || !isfinite(strength)) {
        s->remaining = s->rate = 0;
        return 0;
    }
    float target = s->remaining + fmaxf(loss, 0) * strength;
    target = fmaxf(target, fmaxf(floor_gap, 0) * strength);
    s->remaining = minf_s(room, target);
    /* Bound the approach by both a short relaxation time and a stopping
     * envelope. Integrate the ramp instead of returning a per-frame kick. */
    float jerk = 180.0f;
    float half = 0.5f * jerk * dt;
    float stop = sqrtf(fmaxf(0, half * half + 2 * jerk * s->remaining - jerk * dt * s->rate)) - half;
    float desired = minf_s(14.0f, minf_s(s->remaining / 0.045f, fmaxf(0, stop)));
    float next = fmaxf(0, s->rate + clampf_s(desired - s->rate, -jerk * dt, jerk * dt));
    float dv = minf_s(s->remaining, 0.5f * (next + s->rate) * dt);
    s->remaining -= dv;
    s->rate = s->remaining > 0.00001f ? next : 0;
    return dv;
}

static float steer_weight(const TruckFrameSnapshot *snap, float *steer)
{
    float input = sr_rd_f32(snap->action, OFF_ACT_STEER_IN);
    float angle = sr_rd_f32(snap->action, OFF_ACT_STEER_RAD);
    if (!isfinite(input) || !isfinite(angle)) return 0;
    *steer = input;
    return 1 - fmaxf(level_smoothstep(fabsf(input), .10f, .40f), level_smoothstep(fabsf(angle), .07f, .22f));
}

static void track_approach(TwkCarryState *s, const float *lv, float yaw, float dt)
{
    float alpha = s->ready ? 1 - expf(-dt / 0.065f) : 1;
    s->vx += alpha * (lv[0] - s->vx);
    s->vz += alpha * (lv[2] - s->vz);
    s->yaw += alpha * (yaw - s->yaw);
    s->ready = 1;
}

/* Travel course is independent of chassis pitch. Remember a single approach
 * per obstacle. A series of contacts must never extend a steering lock. */
CarryDirection terrain_carry_direction(TwkCarryState *s, const TruckFrameSnapshot *snap, const SuspTraceInfo *tr,
                                       int hit, int eligible, const float *lv, const float *av, const float *fwd,
                                       const float *up)
{
    CarryDirection cmd = { 0 };
    float dt = snap->dt;
    float len = sqrtf(fwd[0] * fwd[0] + fwd[2] * fwd[2]);
    if (!(len > 0.2f)) {
        s->ready = s->active = 0;
        return cmd;
    }
    cmd.x = fwd[0] / len;
    cmd.z = fwd[2] / len;
    float yaw = av[0] * up[0] + av[1] * up[1] + av[2] * up[2];
    float steer = steer_weight(snap, &cmd.steer) * terrain_drift_weight(tr->grip.drift);
    float speed = sqrtf(s->vx * s->vx + s->vz * s->vz);
    float along = lv[0] * cmd.x + lv[2] * cmd.z;
    int safe = eligible && tr->grounded_wheels && up[1] > 0.72f && along > .20f && steer > 0 && tr->avg_mud < 0.25f &&
               tr->avg_wat < 0.35f && fabsf(yaw) < 1.5f;
    if (!safe) {
        s->ready = s->active = 0;
        return cmd;
    }
    if (hit && !s->active && s->ready && speed > TWK_CARRY_MIN_SPEED && fabsf(s->yaw) < 0.48f) {
        s->active = 1;
        s->age = 0;
    }
    if (!s->active) {
        track_approach(s, lv, yaw, dt);
        return cmd;
    }
    float x = s->vx / speed, z = s->vz / speed;
    float alignment = cmd.x * x + cmd.z * z;
    float side = lv[2] * x - lv[0] * z;
    s->age += dt;
    if (alignment <= 0.90f || s->age >= 0.24f || fabsf(side) > 0.45f * along) {
        s->active = s->ready = 0;
        return cmd;
    }
    float w = steer * level_smoothstep(alignment, 0.90f, 0.99f) * (1 - level_smoothstep(s->age, 0.10f, 0.24f)) *
              (1 - level_smoothstep(fabsf(s->yaw), 0.14f, 0.48f));
    cmd.x += w * (x - cmd.x);
    cmd.z += w * (z - cmd.z);
    float inv = 1.0f / sqrtf(cmd.x * cmd.x + cmd.z * cmd.z);
    cmd.x *= inv;
    cmd.z *= inv;
    /* Take out only the new transverse motion. Never add sideways speed or
     * reverse an existing yaw. No angular position is prescribed. */
    float lateral = lv[2] * cmd.x - lv[0] * cmd.z;
    float rise = level_smoothstep(s->age, 0, 0.025f);
    cmd.error = side;
    if (lateral * side > 0) {
        float cut = minf_s(fabsf(lateral), fabsf(side)) * (1 - expf(-dt / 0.055f));
        cmd.side = (side > 0 ? -1 : 1) * minf_s(4.5f * dt, cut) * w * rise;
    }
    float excess = yaw - s->yaw;
    if (excess * yaw > 0) {
        float cut = minf_s(fabsf(yaw), fabsf(excess)) * (1 - expf(-dt / 0.045f));
        cmd.yaw = (yaw > 0 ? -1 : 1) * minf_s(3.5f * dt, cut) * w * rise;
    }
    return cmd;
}

void terrain_carry_yaw(uintptr_t body, float delta, OffroadForces *forces)
{
    if (!(fabsf(delta) > 1e-6f)) return;
    uintptr_t motion = body + OFF_BODY_MOTION;
    uintptr_t vt = sr_rd_ptr(body, OFF_BODY_MOTION);
    if (!ptr_ok(vt)) return;
    uintptr_t fn = sr_rd_ptr(vt, OFF_MOTION_VT_SET_AV);
    if (!ptr_ok(fn)) return;
    const float *av = (const float *)(body + OFF_BODY_ANGVEL);
    const float *up = (const float *)(body + OFF_BODY_XFORM_C1);
    __attribute__((aligned(16))) float next[4] = { 0 };
    for (int k = 0; k < 3; ++k)
        next[k] = av[k] + delta * up[k];
    ((void (*)(void *, const float *))fn)((void *)motion, next);
    forces->flow_yaw = delta;
}
