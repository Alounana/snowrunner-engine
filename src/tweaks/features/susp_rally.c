/*
 * susp_rally.c — Force-driven paired-impulse suspension damper, hydraulic bump stop & sway bar
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Licensed under the GNU General Public License v3.0 (see LICENSE).
 * Attribution & Modification Notice (GPL-3.0 §5(a)):
 *   Part of SR_Engine's suspension redesign inspired by Next Gen Gameplay by andizla
 *   (https://github.com/andizla/snowrunner-dashboard, GPL-3.0-only); independently
 *   extended in SR_Engine with force-driven wheel-to-mount paired impulse transfer,
 *   energy-aware hydraulic travel braking, and articulated anti-roll coupling.
 */
#include "../tweaks_internal.h"

/* Each entry lives for one action step. Never retain a body, motion method
 * or world-space tensor in the persistent truck context. */
typedef void (*RallyPointFn)(void *, const float *, const float *);

static float dot3(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3(const float *a, const float *b, float *out)
{
    for (int k = 0; k < 3; ++k) {
        int i = (k + 1) % 3, j = (k + 2) % 3;
        out[k] = a[i] * b[j] - a[j] * b[i];
    }
}

/* Same world-space inertia getter as the driveline. Invert once per mount.
 * Principal minors must be positive. Reject a singular/ill-conditioned
 * tensor before the constraint's fallback damping can be reduced. */
static int mount_init(RallyMount *mount, uintptr_t body)
{
    uintptr_t vt = sr_rd_ptr(body, OFF_BODY_MOTION);
    if (!ptr_ok(vt)) return 0;
    uintptr_t getter = sr_rd_ptr(vt, OFF_MOTION_VT_INERTIA);
    uintptr_t point = sr_rd_ptr(vt, OFF_MOTION_VT_APPLY_POINT);
    if (!ptr_ok(getter) || !ptr_ok(point)) return 0;
    __attribute__((aligned(16))) float mat[16] = { 0 };
    ((hk_get_inertia_fn)getter)((void *)(body + OFF_BODY_MOTION), mat);
    double a = mat[0], b = mat[4], c = mat[8], d = mat[5], e = mat[9], f = mat[10];
    if (!(a > 0 && d > 0 && f > 0 && a < 1e10 && d < 1e10 && f < 1e10 && a * d > b * b)) return 0;
    double det = a * (d * f - e * e) - b * (b * f - e * c) + c * (b * e - c * d);
    if (!(det > 1e-7 * a * d * f && isfinite(det))) return 0;
    *mount = (RallyMount){ body,
                           point,
                           { (float)((d * f - e * e) / det), (float)((c * e - b * f) / det),
                             (float)((b * e - c * d) / det), (float)((a * f - c * c) / det),
                             (float)((b * c - a * e) / det), (float)((a * d - b * b) / det) } };
    return 1;
}

/* A force through the wheel COM has no wheel spin torque. The same line
 * of action on the real mounting frame must include its angular response. */
static float inverse_mass_at_hub(const RallyWheel *w)
{
    const float *inv = w->mount->inverse;
    uintptr_t b = w->mount->body;
    const float *up = (const float *)(b + OFF_BODY_XFORM_C1);
    const float *hub = (const float *)(w->wb + OFF_BODY_COM);
    const float *com = (const float *)(b + OFF_BODY_COM);
    const float *pos = (const float *)(w->wb + OFF_BODY_POS);
    float r[3], arm[3], offset[3];
    for (int k = 0; k < 3; ++k) {
        r[k] = hub[k] - com[k];
        offset[k] = hub[k] - pos[k];
    }
    if (!(fabsf(dot3(up, up) - 1) < 0.01f && dot3(r, r) < 625 && dot3(offset, offset) < 1)) return 0;
    cross3(r, up, arm);
    float x = arm[0], y = arm[1], z = arm[2];
    float rot =
        inv[0] * x * x + inv[3] * y * y + inv[5] * z * z + 2 * (inv[1] * x * y + inv[2] * x * z + inv[4] * y * z);
    if (!(rot >= 0 && rot < 1)) return 0;
    return sr_rd_f32(b, OFF_BODY_INV_MASS) + sr_rd_f32(w->wb, OFF_BODY_INV_MASS) + rot;
}

static float relative_speed(const RallyWheel *w);

int rally_prepare(RallyStep *step, RallyWheel wheel, uintptr_t body)
{
    if (!step || step->count >= 32 || !ptr_ok(body) || !ptr_ok(wheel.wb) || wheel.wb == body ||
        !(wheel.travel > 0.01f && wheel.travel < 5 && wheel.u >= 0 && wheel.u <= 1 && wheel.damage > 0 &&
          wheel.damage <= 1 && fabsf(wheel.sign) == 1))
        return 0;
    float iw = sr_rd_f32(wheel.wb, OFF_BODY_INV_MASS), ib = sr_rd_f32(body, OFF_BODY_INV_MASS);
    if (!(iw > 1e-7f && iw < 1 && ib > 1e-7f && ib < 0.05f)) return 0;
    uintptr_t vt = sr_rd_ptr(wheel.wb, OFF_BODY_MOTION);
    if (!ptr_ok(vt)) return 0;
    wheel.linear_fn = sr_rd_ptr(vt, OFF_MOTION_VT_APPLY_LIN);
    if (!ptr_ok(wheel.linear_fn)) return 0;
    for (unsigned i = 0; i < step->count; ++i)
        if (step->wheels[i].wb == wheel.wb || step->wheels[i].index == wheel.index) return 0;
    unsigned i = 0;
    while (i < step->mount_count && step->mounts[i].body != body)
        ++i;
    if (i == step->mount_count) {
        if (i >= 4 || !mount_init(&step->mounts[i], body)) return 0;
        step->mount_count++;
    }
    wheel.mount = &step->mounts[i];
    float inv = inverse_mass_at_hub(&wheel);
    if (!(inv > 0 && isfinite(inv) && fabsf(relative_speed(&wheel)) <= 100)) return 0;
    wheel.mass = minf_s(1 / inv, 3000);
    step->wheels[step->count++] = wheel;
    return 1;
}

static float relative_speed(const RallyWheel *w)
{
    uintptr_t b = w->mount->body;
    const float *hub = (const float *)(w->wb + OFF_BODY_COM);
    const float *com = (const float *)(b + OFF_BODY_COM);
    const float *wheel_v = (const float *)(w->wb + OFF_BODY_LINVEL);
    const float *body_v = (const float *)(b + OFF_BODY_LINVEL);
    float r[3], dv[3], spin[3];
    for (int k = 0; k < 3; ++k)
        r[k] = hub[k] - com[k];
    cross3((const float *)(b + OFF_BODY_ANGVEL), r, spin);
    for (int k = 0; k < 3; ++k)
        dv[k] = wheel_v[k] - body_v[k] - spin[k];
    return dot3(dv, (const float *)(b + OFF_BODY_XFORM_C1));
}

/* Do not cancel a natural roll, or pay twice for the same correction. */
float rally_remaining(float request, float delivered)
{
    if (!(request * delivered > 0)) return request;
    return fabsf(delivered) >= fabsf(request) ? 0 : request - delivered;
}

float rally_pitch_rate(uintptr_t body)
{
    return dot3((const float *)(body + OFF_BODY_ANGVEL), (const float *)(body + OFF_BODY_XFORM_C2));
}

/* The two late lift paths also run when the early controller needed zero
 * extra lift. Use actual motion of the main frame, never a rear-frame sample. */
float rally_lift_remaining(const TruckFrameSnapshot *snap, const SuspTraceInfo *tr, float request)
{
    if (!tr->rally_main) return fmaxf(0, request - tr->forces.nose_dw);
    return rally_remaining(request * (1 - snap->float_righting), tr->rally_nose_dw);
}

void rally_dispatch(RallyStep *step, float dt, const TwkSuspDamperParams *dp, const TwkSuspZoneParams *zp,
                    const uintptr_t *bodies, int count, SuspTraceInfo *tr)
{
    float before[4][3];
    for (int i = 0; i < count; ++i)
        if (tr->rally_mask & (1u << i))
            memcpy(before[i], (const void *)(bodies[i] + OFF_BODY_ANGVEL), sizeof(before[i]));
    rally_apply(step, dt, dp, zp, &tr->rally);
    for (int i = 0; i < count; ++i) {
        if (!(tr->rally_mask & (1u << i))) continue;
        float dw[3];
        const float *after = (const float *)(bodies[i] + OFF_BODY_ANGVEL);
        for (int k = 0; k < 3; ++k)
            dw[k] = after[k] - before[i][k];
        tr->rally_roll[i] = dot3(dw, (const float *)(bodies[i] + OFF_BODY_XFORM_C0));
        tr->rally_pitch[i] = dot3(dw, (const float *)(bodies[i] + OFF_BODY_XFORM_C2));
    }
}

static void transfer(const RallyWheel *w, float j)
{
    uintptr_t body = w->mount->body;
    const float *up = (const float *)(body + OFF_BODY_XFORM_C1);
    const float *hub = (const float *)(w->wb + OFF_BODY_COM);
    __attribute__((aligned(16))) float impulse[4] = { 0 }, reaction[4] = { 0 }, at[4] = { 0 };
    for (int k = 0; k < 3; ++k) {
        at[k] = hub[k];
        impulse[k] = j * up[k];
        reaction[k] = -impulse[k];
    }
    ((RallyPointFn)w->mount->point_fn)((void *)(body + OFF_BODY_MOTION), impulse, at);
    ((hk_apply_imp_fn)w->linear_fn)((void *)(w->wb + OFF_BODY_MOTION), reaction);
}

/* Keep both earlier laws for the same-state comparison. */
static float hydraulic_dv(float speed, float rate, float stop, float dt)
{
    float total = rate + stop;
    return total > 0 ? minf_s(speed * (1 - expf(-total * dt)), (36 + 44 * stop / total) * dt) : 0;
}

/* A hydraulic stop can absorb only incoming motion. Use mid-step travel,
 * not a fixed number of ticks. One exponential shares the dissipative
 * budget between the stop and the normal damper, even at 60 Hz. */
static void damp(const RallyWheel *w, float dt, const TwkSuspDamperParams *dp, const TwkSuspZoneParams *zp,
                 RallyReport *report)
{
    float v = relative_speed(w);
    if (!(fabsf(v) <= 100)) {
        if (w->sample) w->sample->skip = RIDE_SPEED;
        report->skipped++;
        return;
    }
    float speed = fabsf(v), comp = v * w->sign;
    if (w->sample) {
        w->sample->measured = 1;
        w->sample->skip = 0;
        w->sample->grounded = w->grounded;
        w->sample->comp = comp;
        w->sample->post_comp = comp;
    }
    report->speed_pk = fmaxf(report->speed_pk, speed);
    if (speed < 0.0001f) return;
    float gain;
    if (g_susp_split_damping) {
        /* Saturating low-speed contribution. Blend the two sides through zero. */
        float knee = fmaxf(.01f, dp->knee);
        float mix = level_smoothstep(comp, -.05f, .05f);
        float low = dp->reb_low + mix * (dp->comp_low - dp->reb_low);
        float high = dp->reb_high + mix * (dp->comp_high - dp->reb_high);
        gain = (high + (low - high) * knee / sqrtf(knee * knee + speed * speed)) *
               twk_math_zone_factor(w->u, comp, 0, 0, 0, zp);
        /* Give the wheel room on sharp shallow inputs. Recover the
         * compression rate progressively before entering the stop. */
        if (comp > 0) {
            float mid = w->u + .5f * comp * dt / w->travel;
            float rapid = level_smoothstep(comp, .45f, 2.4f) * w->road_weight;
            gain *= 1 + rapid * (.58f * level_smoothstep(mid, .45f, .78f) - .22f);
        }
        if (comp < 0) {
            float follow = level_smoothstep(speed, .15f, 1.2f) * (1 - level_smoothstep(w->u, .25f, .72f));
            gain *= 1 - (w->grounded ? .25f + .12f * w->road_weight : .45f + .15f * w->road_weight) * follow;
        }
    } else
        gain = twk_math_damper_gain(comp, dp) * twk_math_zone_factor(w->u, comp, 0, 0, 0, zp);
    float rate = clampf_s(18 * gain, 0, 48) * w->damage;
    float stop = 0, original_stop = 0, fast = 0, request = 0;
    if (g_susp_bump_stops && comp > 0) {
        float zone = minf_s(g_susp_bump_zone, w->travel / 3);
        float left = (1 - w->u) * w->travel - 0.5f * comp * dt;
        float depth = 1 - level_smoothstep(left, 0, zone);
        float extra = 16 * (zp->bump_damping - 1) + 12 * (g_susp_bump_force - 1);
        float budget = clampf_s(extra, 0, 85) * w->damage;
        original_stop = stop = clampf_s(extra, 0, 85) * depth * depth * w->damage;
        if (g_susp_travel_brake && comp > .65f && zone > 0 && budget > 0) {
            float hi;
            float margin = ride_margin(w->wb, w->mount->body, w->constraint, &hi);
            /* Begin progressively earlier for a fast approach. Fade the
             * additional part at the stop; never stiffen an overrun. */
            if (margin > 0 && margin < zone && hi > 0) {
                float distance = 1 - level_smoothstep(margin, 0, zone);
                float imminent = 1 - level_smoothstep(margin / comp, .018f, .085f);
                float weight = level_smoothstep(comp, .65f, 2.0f) * imminent;
                float target = budget * distance * (2 - distance);
                stop += weight * fmaxf(0, target - stop);
            }
            /* m*v^2/2 over usable metres, divided by paired effective mass.
             * Use current relative velocity after previous solver work. */
            if (g_susp_energy_stop && margin > 0 && hi > 0) {
                /* Reserve half a step of travel. At 7 m/s a 240 Hz
                 * wheel can use 29 mm in the current tick alone. */
                float rapid = w->road_weight * level_smoothstep(comp, 1.5f, 5);
                float reach = minf_s((2 + .8f * rapid) * zone, (.6f + .14f * rapid) * w->travel);
                float left_now = fmaxf(.006f, margin - .5f * rapid * comp * dt);
                float fade = (1 - level_smoothstep(margin, zone * (1 + .35f * rapid), reach)) *
                             level_smoothstep(margin, 0, .012f - .006f * rapid) * level_smoothstep(comp, .65f, 2);
                request = fade * minf_s(.5f * comp * comp / left_now, (120 + 120 * rapid) * w->damage) * dt;
            }
            /* A fast wheel can cross the old zone in just a few ticks.
             * Spend the extra damping before the stop, tapering to zero
             * over the last 20 mm. Never rely on the stale contact bit. */
            if (g_susp_fast_compression && w->fast_weight > 0 && comp > 1.f && margin > 0 && hi > 0) {
                float reach = minf_s(2 * zone, .65f * w->travel);
                float risk = 1 - level_smoothstep(margin / comp, .025f, .085f);
                float band = (1 - level_smoothstep(margin, .5f * reach, reach)) *
                             level_smoothstep(margin, 0, minf_s(.020f, .25f * reach));
                float weight = w->fast_weight * level_smoothstep(comp, 1.f, 3) * risk * band;
                fast = weight * minf_s(.25f * comp, minf_s(budget, 48 * w->damage) * dt);
            }
        }
    }
    float total = rate + stop;
    if (!(total > 0 || fast > 0)) return;
    float base = hydraulic_dv(speed, rate, stop, dt);
    /* The earlier laws already pay base + fast. Only supply the shortfall. */
    if (request > base) fast = fmaxf(fast, request - base);
    fast = minf_s(fast, fmaxf(0, .75f * speed - base));
    float dv = base + fast;
    /* Release after a deep landing. The normal high-speed damper is often
     * already acceleration-limited. Blend toward a stronger dissipative
     * response only while the tire is supporting the frame. Fade before
     * mid travel so the wheel is free to follow the next depression. */
    if (w->grounded && comp < -1.f && w->u > .55f) {
        float mid = w->u + .5f * comp * dt / w->travel;
        float weight = level_smoothstep(mid, .55f, .92f) * level_smoothstep(speed, 1.f, 2.8f);
        float release = g_susp_split_damping ? level_smoothstep(mid, .55f, .92f) : 0;
        float road = release * w->road_weight;
        float limited = minf_s(speed * (1 - expf(-(1.45f + .45f * release + .85f * road) * rate * dt)),
                               (36 + (16 + 12 * release + 32 * road) * w->damage) * dt);
        float extra = weight * fmaxf(0, limited - dv);
        if (extra > 0) {
            dv += extra;
            report->rebound_j += w->mass * extra;
            if (w->sample) w->sample->extra_j = w->mass * extra;
            report->rebounds++;
        }
    }
    float j = w->mass * dv;
    if (!(isfinite(j) && j > 0)) return;
    float fast_j = w->mass * fast;
    float ordinary = fast > 0 ? w->mass * base : j;
    float stop_j = fast_j + (total > 0 ? ordinary * stop / total : 0);
    /* One vote per step, independent of wheel count and telemetry. */
    if (g_susp_energy_stop && stop_j > 0 && comp > 1.5f) {
        float severity = w->road_weight * level_smoothstep(w->u, .60f, .90f) * level_smoothstep(comp, 1.f, 3.5f);
        report->landing = fmaxf(report->landing, severity);
    }
    transfer(w, v > 0 ? j : -j);
    if (w->sample) {
        w->sample->transfer_j = j;
        if (stop > original_stop || fast > 0)
            w->sample->brake_j = w->mass * fmaxf(0, dv - hydraulic_dv(speed, rate, original_stop, dt));
        w->sample->fast_j = fast_j;
        w->sample->stop_j = stop_j;
        w->sample->post_comp = relative_speed(w) * w->sign;
    }
    if (total > 0) report->damper_j += ordinary * rate / total;
    report->stop_j += stop_j;
    report->damped++;
    if (stop > 0 || fast > 0) report->stops++;
}

static void antiroll(const RallyWheel *a, const RallyWheel *b, float dt, RallyReport *report)
{
    if (a->mount != b->mount || a->sign != b->sign || !a->grounded || !b->grounded) return;
    float va = relative_speed(a), vb = relative_speed(b);
    if (!(fabsf(va) < 100 && fabsf(vb) < 100)) return;
    float turn = minf_s(a->turn, b->turn);
    float terrain = minf_s(a->terrain, b->terrain);
    float twist = minf_s(a->articulation, b->articulation);
    float contact = level_smoothstep(minf_s(a->u, b->u), 0, 0.08f);
    float single = 1 - level_smoothstep(fabsf(va - vb), 0.4f, 1.5f);
    float support = contact * terrain * twist * single * minf_s(a->damage, b->damage);
    /* Reciprocal mates only. Equal and opposite mount forces create a
     * roll couple without adding heave, including on an articulated rear. */
    float travel = minf_s(a->travel, b->travel);
    float delta = (a->u - b->u) * travel * a->sign;
    float accel = 85 * delta * g_susp_sway_bar * (0.10f + 0.90f * turn);
    float j = clampf_s(accel, -8, 8) * minf_s(a->mass, b->mass) * support * dt;
    if (!(fabsf(j) > 1e-6f && isfinite(j))) return;
    transfer(a, j);
    transfer(b, -j);
    report->bar_j += fabsf(j);
    report->bars++;
}

void rally_apply(RallyStep *step, float dt, const TwkSuspDamperParams *dp, const TwkSuspZoneParams *zp,
                 RallyReport *report)
{
    if (!(dt >= 0.0005f && dt <= 0.025f) || !step || !report || !dp || !zp) return;
    report->wheels = step->count;
    for (unsigned i = 0; i < step->count; ++i)
        damp(&step->wheels[i], dt, dp, zp, report);
    if (!(g_susp_sway_bar > 0)) return;
    for (unsigned i = 0; i < step->count; ++i) {
        RallyWheel *a = &step->wheels[i];
        if (a->mate < 0) continue;
        for (unsigned j = i + 1; j < step->count; ++j) {
            RallyWheel *b = &step->wheels[j];
            if ((int)b->index != a->mate || b->mate != (int)a->index) continue;
            antiroll(a, b, dt, report);
            break;
        }
    }
}
