#include "../tweaks_internal.h"

/* Read-only, single player-step writer. No vehicle pointers survive a step. */
#define DEG_PER_RAD 57.2957795f

enum { FRONT_SPLIT = 1, FRONT_AXIS = 2, BODY_LEAN = 4, BODY_SIDE = 8, BODY_INVERTED = 16, FRONT_REBOUND = 32 };

typedef struct {
    unsigned int active;
    float cooldown;
} Alert;

typedef struct {
    Alert split, axis, lean, side, inverted, rebound;
    unsigned int index[2], pair_ok, action_ok, pending;
    float bump_left[2];
} StabilityState;

static StabilityState g_stability;

static float axis_dot(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static int unit_axis(const float *a)
{
    float l2 = axis_dot(a, a);
    return l2 >= 0.90f && l2 <= 1.10f;
}

/* Caller holds the validated wheel pass. +154 is the wheel axle used for
 * drive projection. A skew here alone cannot establish a broken joint. */
void offroad_front_sample(OffroadFront *side, unsigned int index, uintptr_t wheel, uintptr_t body)
{
    side->count++;
    side->index = index;
    side->grounded = sr_rd_u8(wheel, OFF_WHEEL_GROUNDED) != 0;
    side->omega = sr_rd_f32(wheel, OFF_WHEEL_ANGVEL);
    side->torque = sr_rd_f32(wheel, OFF_WHEEL_TORQUE);
    side->axis_ok = 0;
    const float *axis = (const float *)(wheel + OFF_WHEEL_AXLE);
    const float *f = (const float *)(body + OFF_BODY_XFORM_C0);
    const float *u = (const float *)(body + OFF_BODY_XFORM_C1);
    const float *z = (const float *)(body + OFF_BODY_XFORM_C2);
    /* Direct wheel centre displacement in the carrier frame. Absolute Z
     * includes the wheel offset. Compare deltas for the same wheel only. */
    side->hub_z = NAN;
    uintptr_t wb = sr_rd_ptr(wheel, OFF_WHEEL_WHEEL_BODY);
    if (ptr_ok(wb) && unit_axis(z)) {
        const float *centre = (const float *)(wb + OFF_BODY_POS);
        const float *origin = (const float *)(body + OFF_BODY_POS);
        float r[3] = { centre[0] - origin[0], centre[1] - origin[1], centre[2] - origin[2] };
        float lateral = axis_dot(r, z);
        if (twk_absf(lateral) < 30.0f) side->hub_z = lateral;
    }
    if (!unit_axis(axis) || !unit_axis(f) || !unit_axis(u) || !unit_axis(z)) return;
    float ax = axis_dot(axis, f), ay = axis_dot(axis, u), az = axis_dot(axis, z);
    float sign = az < 0.0f ? -1.0f : 1.0f;
    side->steer_deg = atan2f(sign * ax, sign * az) * DEG_PER_RAD;
    side->camber_deg = atan2f(sign * ay, sqrtf(ax * ax + az * az)) * DEG_PER_RAD;
    side->axis_ok = 1;
}

static unsigned int edge(Alert *alert, float dt, int high, int low, unsigned int bit)
{
    if (alert->cooldown > 0.0f) alert->cooldown -= dt;
    if (low) alert->active = 0;
    if (!high || alert->active) return 0;
    alert->active = 1;
    if (alert->cooldown > 0.0f) return 0;
    alert->cooldown = 1.5f;
    return bit;
}

static void sample_body(const TruckFrameSnapshot *snap, float dt, OffroadStabilityRow *row)
{
    const float *f = snap->fwd, *u = snap->up;
    float zy = f[2] * u[0] - f[0] * u[2];
    row->roll_ok = 0;
    if (!unit_axis(f) || !unit_axis(u) || twk_absf(axis_dot(f, u)) > 0.05f) return;
    /* World Y up. Looking almost vertically makes the roll projection unstable. */
    if (zy * zy + u[1] * u[1] < 0.04f) return;
    row->roll_ok = 1;
    row->roll_deg = atan2f(zy, u[1]) * DEG_PER_RAD;
    row->roll_rate = axis_dot(snap->angvel, f);
    row->yaw_rate = axis_dot(snap->angvel, u);
    float lateral[3] = { f[1] * u[2] - f[2] * u[1], zy, f[0] * u[1] - f[1] * u[0] };
    row->pitch_rate = axis_dot(snap->angvel, lateral);
    if (-row->pitch_rate > row->pitch_down_pk) row->pitch_down_pk = -row->pitch_rate;
    float roll = twk_absf(row->roll_deg);
    if (roll > row->roll_pk) row->roll_pk = roll;
    row->flags |= edge(&g_stability.lean, dt, roll >= 30, roll < 24, BODY_LEAN);
    row->flags |= edge(&g_stability.side, dt, roll >= 70, roll < 55, BODY_SIDE);
    row->flags |= edge(&g_stability.inverted, dt, roll >= 100, roll < 85, BODY_INVERTED);
}

static void sample_action(const TruckFrameSnapshot *snap, OffroadStabilityRow *row)
{
    uintptr_t act = snap->action;
    row->action_ok = 0;
    if (!ptr_ok(act)) {
        g_stability.action_ok = 0;
        return;
    }
    row->steer_in = sr_rd_f32(act, OFF_ACT_STEER_IN);
    row->steer_rad = sr_rd_f32(act, OFF_ACT_STEER_RAD);
    row->base_tq = sr_rd_f32(act, OFF_ACT_BASE_TQ);
    row->tq_scale = sr_rd_f32(act, OFF_ACT_TQ_SCALE);
    row->automatic = snap->is_auto != 0;
    int pending = sr_rd_i32(act, OFF_ACT_PENDING_GEAR);
    float timer = sr_rd_f32(act, OFF_ACT_SHIFT_TIMER);
    if (!row->automatic || pending < 0 || pending > 64 || !(timer >= -10.0f && timer <= 10.0f)) {
        g_stability.action_ok = 0;
        return;
    }
    row->action_ok = 1;
    row->pending = (unsigned int)pending;
    row->timer_ms = timer * 1000.0f;
    if (g_stability.action_ok && g_stability.pending != row->pending) row->changes++;
    g_stability.pending = row->pending;
    g_stability.action_ok = 1;
}

static void sample_front(const SuspTraceInfo *tr, float dt, OffroadStabilityRow *row)
{
    row->pair_ok = 0;
    if (!tr || tr->front[0].count != 1 || tr->front[1].count != 1 || tr->front[0].index == tr->front[1].index) {
        g_stability.pair_ok = 0;
        return;
    }
    const OffroadFront *a = &tr->front[0], *b = &tr->front[1];
    if (!g_stability.pair_ok || a->index != g_stability.index[0] || b->index != g_stability.index[1]) {
        /* A missing frame cancels rebound history. Keep cooldowns across
         * invalid frames so a flickering pair cannot flood the queue. */
        g_stability.split.active = 0;
        g_stability.axis.active = 0;
        g_stability.rebound.active = 0;
        for (int i = 0; i < 2; i++) {
            g_stability.index[i] = tr->front[i].index;
            g_stability.bump_left[i] = 0.0f;
            row->compression_pk[i] = 0.0f;
        }
        row->split_pk = 0.0f;
    }
    g_stability.pair_ok = row->pair_ok = 1;
    int rebound = 0;
    for (int i = 0; i < 2; i++) {
        row->front[i] = tr->front[i];
        float u = tr->front[i].u;
        if (u > row->compression_pk[i]) row->compression_pk[i] = u;
        if (u >= 0.90f)
            g_stability.bump_left[i] = 0.25f;
        else if (g_stability.bump_left[i] > 0.0f) {
            g_stability.bump_left[i] -= dt;
            if (u <= 0.10f && g_stability.bump_left[i] >= 0.0f) {
                rebound = 1;
                g_stability.bump_left[i] = 0.0f;
            }
        }
    }
    float du = twk_absf(a->u - b->u);
    if (du > row->split_pk) row->split_pk = du;
    int compressed = a->u >= 0.90f || b->u >= 0.90f;
    row->flags |= edge(&g_stability.split, dt, compressed && du >= 0.35f, du < 0.20f, FRONT_SPLIT);
    row->flags |= edge(&g_stability.rebound, dt, rebound, !rebound, FRONT_REBOUND);
    if (a->axis_ok && b->axis_ok) {
        float diff = twk_absf(a->steer_deg - b->steer_deg);
        float ca = twk_absf(a->camber_deg), cb = twk_absf(b->camber_deg);
        row->flags |=
            edge(&g_stability.axis, dt, diff >= 18 || ca >= 12 || cb >= 12, diff < 12 && ca < 8 && cb < 8, FRONT_AXIS);
    }
}

void offroad_stability_step(const TruckFrameSnapshot *snap, const SuspTraceInfo *tr, int continuous,
                            OffroadStabilityRow *row)
{
    float dt = snap->dt;
    int valid = dt > 0.0001f && dt < 0.08f;
    if (!continuous || !valid) {
        memset(&g_stability, 0, sizeof(g_stability));
        memset(row, 0, sizeof(*row));
    }
    if (!valid) return;
    sample_body(snap, dt, row);
    sample_action(snap, row);
    sample_front(tr, dt, row);
}
