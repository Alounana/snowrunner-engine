#include "../tweaks_internal.h"

/* The engine's existing 240Hz caves read this atomically. The standalone
 * build has no sink and keeps its own null slot. */
volatile uintptr_t g_offroad_fluid_cb;

typedef struct {
    volatile int64_t milli_ns;
    volatile uint32_t hits;
} Impulse;

typedef struct {
    Impulse channel[3]; /* body, wheel net, wheel paddle */
    volatile int64_t relief, lift, hold;
    volatile int64_t vertical[3], buoy[2], drag_y[2];
    volatile uint32_t split_n[2], down_mm_s, depth_mm;
} FluidAccum;

static FluidAccum g_fluid[2];
static volatile uint64_t g_heading;

typedef struct {
    double when;
    float kmh;
} SpeedPeak;

static struct {
    SpeedPeak peaks[256];
    uint32_t head, count, segment;
    double time, next_event;
    uint32_t seq;
} g_drag;

static void add_impulse(volatile int64_t *dst, float j)
{
    if (isfinite(j) && twk_absf(j) < 1e7f)
        __atomic_fetch_add(dst, (int64_t)(j * 1000.0f + (j >= 0 ? 0.5f : -0.5f)), __ATOMIC_RELAXED);
}

static float drain_j(volatile int64_t *src)
{
    return (float)__atomic_exchange_n(src, 0, __ATOMIC_RELAXED) * 0.001f;
}

static void peak_milli(volatile uint32_t *dst, float x)
{
    if (!(x > 0 && x < 150)) return;
    uint32_t val = (uint32_t)(x * 1000.0f + 0.5f);
    uint32_t old = __atomic_load_n(dst, __ATOMIC_RELAXED);
    while (old < val && !__atomic_compare_exchange_n(dst, &old, val, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
    }
}

/* kind 0: body XYZ, depth, world point Vy, Y scale. 1/2: wheel net/paddle XYZ.
 * 3/4: body/wheel support and signed drag before the nonnegative clamp.
 * 5/6: mud extensions of 0/4. 7: water pre-flow drag. Wheel output is sample[2]. */
static void offroad_fluid_hook_impl(uintptr_t body, uint32_t substance, float *sample, uint32_t kind)
{
    float dir[2], proj;
    uint64_t heading;
    /* Kind 8 extends the body split with a multiplier output and point depth.
     * Report the modified support even when the final sum clamps to zero. */
    if (kind == 8u) {
        if (!sample || substance != 0x68u || !offroad_prof_is_player_body(body)) return;
        float shallow = g_mud_body_shallow_support;
        float h = sample[3];
        if (g_enabled && g_on[G_MUD_ENTRY] && !twk_offroad_baseline_active() && shallow >= 0.1f && shallow < 1.0f &&
            h > 0 && h < 0.60f) {
            float k = shallow + (1.0f - shallow) * eb_smoothstep(0.10f, 0.60f, h);
            sample[2] = k;
            sample[0] *= k;
        }
        kind = 3u;
    }
    if (kind == 5 || kind == 6 || kind == 7) {
        if (substance != (kind == 7 ? 0x69u : 0x68u) || !sample ||
            !(kind == 5 ? offroad_prof_is_player_body(body) : offroad_prof_is_player_wheel(body)))
            return;
        uint32_t active;
        memcpy(&active, sample + 23, sizeof(active));
        if (active && kind == 5 && g_mud_body_skim_relief > 0) {
            float k = fluid_ramp_sample(RAMP_MUD_BODY, 0, sample[3], sample[0], sample[2]);
            sample[6] = k;
            sample[0] *= k;
            sample[2] *= k;
        } else if (active && kind != 5 && (kind == 7 || g_mud_wheel_entry_relief > 0)) {
            FluidRampSource source = kind == 7 ? RAMP_WATER_WHEEL : RAMP_MUD_WHEEL;
            float k = fluid_ramp_sample(source, body, sample[16], sample[4], sample[6]);
            sample[2] = k;
            sample[4] *= k;
            sample[6] *= k;
        }
        if (kind != 7) mud_entry_sample(body, sample, kind);
        if (!g_offroad_prof) return;
        kind = kind == 5 ? 0 : 4;
    }
    int body_water = kind == 0 && substance == 0x69u;
    if ((!g_offroad_prof && !body_water) || !sample || kind > 4u || (substance != 0x68u && substance != 0x69u)) return;
    if ((kind == 0u || kind == 3u) ? !offroad_prof_is_player_body(body) : !offroad_prof_is_player_wheel(body)) return;
    float extra = body_water ? water_entry_point(sample) : 0;
    if (body_water && sample[5] > 0 && g_water_entry_relief > 0)
        sample[6] *= fluid_ramp_sample(RAMP_WATER_BODY, 0, sample[3], sample[0], sample[2]);
    if (!g_offroad_prof) return;
    FluidAccum *m = &g_fluid[substance - 0x68u];
    if (kind >= 3u) {
        unsigned int i = kind - 3u;
        add_impulse(&m->buoy[i], sample[0]);
        add_impulse(&m->drag_y[i], sample[1]);
        __atomic_fetch_add(&m->split_n[i], 1u, __ATOMIC_RELAXED);
        return;
    }
    heading = __atomic_load_n(&g_heading, __ATOMIC_ACQUIRE);
    memcpy(dir, &heading, sizeof(dir));
    proj = sample[0] * dir[0] + sample[2] * dir[1];
    if (!isfinite(proj) || twk_absf(proj) > 1e7f) return;
    float y = sample[1];
    if (body_water) {
        float lift = sample[7] * sample[5];
        add_impulse(&m->relief, proj * (sample[6] - 1));
        add_impulse(&m->lift, lift);
        add_impulse(&m->hold, -proj * extra);
        proj *= sample[6];
        y += lift;
    }
    add_impulse(&m->channel[kind].milli_ns, proj);
    __atomic_fetch_add(&m->channel[kind].hits, 1u, __ATOMIC_RELAXED);
    add_impulse(&m->vertical[kind], y);
    if (kind == 0u) {
        peak_milli(&m->depth_mm, sample[3]);
        peak_milli(&m->down_mm_s, -sample[4]);
    }
}

TWK_HOOK_WRAP_VOID(offroad_fluid_hook, (uintptr_t body, uint32_t substance, float *sample, uint32_t kind),
                   (body, substance, sample, kind))

static float drain_impulse(Impulse *src, uint32_t *n)
{
    *n = __atomic_exchange_n(&src->hits, 0u, __ATOMIC_RELAXED);
    return (float)__atomic_exchange_n(&src->milli_ns, 0, __ATOMIC_RELAXED) * 0.001f;
}

static void drain_media(OffroadMedium *out)
{
    for (unsigned int i = 0; i < 2; i++) {
        FluidAccum *m = &g_fluid[i];
        OffroadMedium *r = &out[i];
        r->depth_pk = (float)__atomic_exchange_n(&m->depth_mm, 0u, __ATOMIC_RELAXED) * 0.001f;
        r->body_j = drain_impulse(&m->channel[0], &r->body_n);
        float net = drain_impulse(&m->channel[1], &r->wheel_n);
        r->thrust_j = drain_impulse(&m->channel[2], &r->thrust_n);
        r->wheel_j = net - r->thrust_j;
        r->relief_j = drain_j(&m->relief);
        r->lift_j = drain_j(&m->lift);
        r->hold_j = drain_j(&m->hold);
        r->down_pk = (float)__atomic_exchange_n(&m->down_mm_s, 0u, __ATOMIC_RELAXED) * 0.001f;
        for (unsigned k = 0; k < 3; ++k)
            r->y_j[k] = drain_j(&m->vertical[k]);
        for (unsigned k = 0; k < 2; ++k) {
            r->buoy_j[k] = drain_j(&m->buoy[k]);
            r->drag_y_j[k] = drain_j(&m->drag_y[k]);
            r->split_n[k] = __atomic_exchange_n(&m->split_n[k], 0u, __ATOMIC_RELAXED);
        }
    }
}

void offroad_drag_reset(void)
{
    fluid_ramp_step(NULL);
    OffroadMedium discard[2];
    __atomic_store_n(&g_offroad_fluid_cb, 0u, __ATOMIC_RELEASE);
    drain_media(discard);
    memset(&g_drag, 0, sizeof(g_drag));
}

/* Monotone deque over simulation time. One missed input sample invalidates
 * the entire run-up. Never span trucks, baseline switches or pauses. */
int offroad_drag_step(const TruckFrameSnapshot *snap, int continuous, OffroadDragRow *row)
{
    float dir[2] = { snap->fwd[0], snap->fwd[2] };
    float horizontal = sqrtf(dir[0] * dir[0] + dir[1] * dir[1]);
    if (horizontal > 0.001f) {
        dir[0] /= horizontal;
        dir[1] /= horizontal;
    } else {
        dir[0] = dir[1] = 0;
    }
    uint64_t packed;
    float speed = snap->v_fwd * 3.6f;
    double dt = snap->dt;
    if (!continuous) {
        OffroadMedium discard[2];
        drain_media(discard);
        mud_entry_drain(NULL);
        g_drag.head = g_drag.count = 0u;
        g_drag.next_event = g_drag.time = 0;
        g_drag.segment++;
    }
    memcpy(&packed, dir, sizeof(packed));
    __atomic_store_n(&g_heading, packed, __ATOMIC_RELEASE);
    if (!__atomic_load_n(&g_offroad_fluid_cb, __ATOMIC_RELAXED))
        __atomic_store_n(&g_offroad_fluid_cb, (uintptr_t)offroad_fluid_hook, __ATOMIC_RELEASE);
    if (!row->steps || snap->throttle < row->throttle_min) row->throttle_min = snap->throttle;
    if (snap->brake > row->brake_max) row->brake_max = snap->brake;
    row->handbrake |= snap->handbrake != 0;
    row->steps++;
    row->segment = g_drag.segment;
    row->vfwd = speed;
    row->gear = snap->gear;
    row->awd = snap->awd;
    row->difflock = snap->difflock;
    if (dt > 0.0001 && dt < 0.08) g_drag.time += dt;
    row->sim_ms = (uint32_t)(g_drag.time * 1000.0 + 0.5);
    if (!(dt > 0.0001 && dt < 0.08 && snap->throttle >= 0.95f && snap->brake <= 0.02f && !snap->handbrake &&
          speed >= 0.0f && speed < 360.0f)) {
        g_drag.count = 0;
        return 0;
    }
    while (g_drag.count && (g_drag.count == 256u || g_drag.time - g_drag.peaks[g_drag.head].when > 0.500001)) {
        g_drag.head = (g_drag.head + 1u) % 256u;
        g_drag.count--;
    }
    while (g_drag.count && g_drag.peaks[(g_drag.head + g_drag.count - 1u) % 256u].kmh <= speed)
        g_drag.count--;
    g_drag.peaks[(g_drag.head + g_drag.count++) % 256u] = (SpeedPeak){ g_drag.time, speed };
    SpeedPeak peak = g_drag.peaks[g_drag.head];
    if (g_drag.time < g_drag.next_event || peak.kmh < 15.0f || peak.kmh - speed < 10.0f) return 0;
    row->drop_from = peak.kmh;
    row->drop_ms = (float)((g_drag.time - peak.when) * 1000.0);
    g_drag.next_event = g_drag.time + 1.5;
    return 1;
}

/* Same MSVC string as query_truck_is_scout. Keep a CSV-safe model key. */
static void model_key(uintptr_t chassis, char *dst)
{
    if (!ptr_ok(chassis)) return;
    uintptr_t key = chassis + OFF_CHASSIS_MODEL_KEY;
    uint64_t size = *(const uint64_t *)(key + 0x10u);
    uint64_t cap = *(const uint64_t *)(key + 0x18u);
    if (!size || size >= 128u || size > cap || cap < 15u) return;
    const char *src = cap < 16u ? (const char *)key : *(const char *const *)key;
    if (!ptr_ok_byte((uintptr_t)src)) return;
    for (size_t i = 0; i < size; i++) {
        char c = src[i];
        dst[i] = ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
                  (i && (c == '-' || c == '.')))
                     ? c
                     : '_';
    }
    dst[size] = 0;
}

static float depth_m(float d)
{
    return d >= 0.0f && d < 50.0f ? d : 0.0f;
}

void offroad_drag_finish(const TruckFrameSnapshot *snap, OffroadDragRow *row)
{
    drain_media(row->medium);
    mud_entry_drain(&row->mud);
    model_key(snap->chassis, row->model);
    char *p = row->wheels;
    if (!ptr_ok(snap->wheels_beg) || snap->n_wheels > 32u || snap->wheels_end - snap->wheels_beg != snap->n_wheels * 8u)
        return;
    for (size_t i = 0; i < snap->n_wheels; i++) {
        uintptr_t wm = sr_rd_ptr(snap->wheels_beg, i * 8u);
        uintptr_t wh = ptr_ok(wm) ? sr_rd_ptr(wm, OFF_WMODEL_WHEEL) : 0u;
        if (i) *p++ = '|';
        if (!ptr_ok(wh)) {
            *p++ = '?';
            continue;
        }
        float mud = depth_m(sr_rd_f32(wh, OFF_WHEEL_MUD_DEPTH));
        float water = depth_m(sr_rd_f32(wh, OFF_WHEEL_WATER_DEPTH));
        float radius = depth_m(sr_rd_f32(wh, OFF_WHEEL_RADIUS));
        float mass = sr_rd_f32(wh, OFF_WHEEL_AVG_MASS);
        if (mass > 0.0f && mass < 1e6f) row->mass_kg += mass;
        row->wheel_count++;
        row->water_avg += water;
        if (water >= 0.05f) row->wet++;
        if (radius > 0.0f && water >= 2.0f * radius) row->sunk++;
        /* 3 x 5 decimal digits + two separators + one delimiter, max 18 bytes per wheel. */
        p = pu(p, (unsigned int)(radius * 1000.0f + 0.5f));
        *p++ = '/';
        p = pu(p, (unsigned int)(mud * 1000.0f + 0.5f));
        *p++ = '/';
        p = pu(p, (unsigned int)(water * 1000.0f + 0.5f));
    }
    *p = 0;
    if (row->wheel_count) row->water_avg /= (float)row->wheel_count;
}

/* CSV is sparse. Sequence numbers count active rows only, so a missing row
 * can be distinguished from coasting. Keep the 50 ms drain independent. */
static char *force_value(char *p, float value)
{
    *p++ = ',';
    if (!isfinite(value) || absf_s(value) >= 1e9f) return p;
    if (value < 0) {
        *p++ = '-';
        value = -value;
    }
    unsigned whole = (unsigned)value;
    unsigned frac = (unsigned)((value - (float)whole) * 1000 + 0.5f);
    p = pu(p, whole + frac / 1000);
    *p++ = '.';
    return pud(p, frac % 1000, 3);
}

/* Each token belongs to one original wheel-vector slot. Bit 1 is a link
 * to the previous physics step, never permission to bridge a missing row.
 * Preserve both travel thresholds before rounding to per-mille. */
static char *ride_tokens(char *p, const RideSample *samples, RideLinks links)
{
    *p++ = ',';
    int first = 1;
    for (unsigned i = 0; i < 32; ++i) {
        const RideSample *r = &samples[i];
        if (!r->wheel_body || !r->constraint || !(r->u >= 0 && r->u <= 1)) continue;
        if (!first) *p++ = '|';
        first = 0;
        unsigned flags = !!r->grounded | (((links.linked >> i) & 1u) << 1) | (!!r->measured << 2) |
                         ((r->u >= .90f) << 3) | ((r->u <= .10f) << 4) | ((r->extra_j > 0) << 5) |
                         (((links.terrain >> i) & 1u) << 6);
        p = pu(p, i);
        *p++ = '/';
        p = pu(p, flags);
        *p++ = '/';
        p = pu(p, (unsigned)(1000 * r->u + .5f));
        if (!r->measured) continue;
        *p++ = '/';
        if (r->comp < 0) *p++ = '-';
        p = pu(p, (unsigned)(fabsf(r->comp) * 1000 + .5f));
        *p++ = '/';
        p = pu(p, (unsigned)(r->transfer_j * 1000 + .5f));
        *p++ = '/';
        p = pu(p, (unsigned)(r->extra_j * 1000 + .5f));
    }
    return p;
}

void offroad_forces_log(const TruckFrameSnapshot *s, const SuspTraceInfo *tr, const OffroadDragRow *row, unsigned mode,
                        RideLinks links)
{
    const OffroadForces *a = &tr->forces;
    const MudStep *m = &a->mud;
    const ShiftObservation *q = &a->shift;
    unsigned epoch = curb_first_orig ? curb_interval() : 0;
    int moving = q->active && (s->gear > 1 || fabsf(s->v_fwd) > 0.1f || s->throttle > 0.05f || q->cut > 0);
    if (!(moving || (links.linked && (fabsf(s->v_fwd) > .1f || fabsf(s->linvel[1]) > .1f)) || m->points || m->wheels ||
          m->invalid || a->flow_candidate || a->flow_up_j || a->nose_dw || a->flow_side_j || a->flow_yaw ||
          a->slope_dv || a->impact_x || a->impact_y || a->impact_z || a->impact_dw[0] || a->impact_dw[1] ||
          a->impact_dw[2]))
        return;

    float x = s->fwd[0], z = s->fwd[2];
    float norm = sqrtf(x * x + z * z);
    if (norm > 0.001f && isfinite(norm)) {
        x /= norm;
        z /= norm;
    } else {
        x = z = NAN;
    }
    /* Peak compression transfer <= 3000 kg * 128 m/s^2 * .025 s. */
    /* Per load: index + separator (3), skip (5), slot (2), contacts (2*4),
     * events (5), geometry (2), state (4), 19 other signed numbers (10 each).
     * Includes the three optional pre-restore SMAX readings. */
    _Static_assert(SR_STEP_LINE_CAP > 65 * 15 + 32 * 40 + 260 + 32 * 230 + 4 * 220 + 180, "step buffer");
    char line[SR_STEP_LINE_CAP], *p = pu(line, ++g_drag.seq);
    if (curb_first_orig) curb_flush(s, tr, g_drag.seq, row->segment, row->sim_ms, epoch, links.linked);
    *p++ = ',';
    p = pu(p, row->segment);
    *p++ = ',';
    p = pu(p, row->sim_ms);
    *p++ = ',';
    p = px(p, (uint32_t)s->truck, 8);
    *p++ = ',';
    p = pu(p, mode);
    *p++ = ',';
    p = pu(p, !!a->forward);
    p = force_value(p, s->dt * 1000);
    p = force_value(p, s->v_fwd);
    *p++ = ',';
    p = pu(p, m->points);
    *p++ = ',';
    p = pu(p, m->wheels);
    p = force_value(p, m->depth * 1000);
    p = force_value(p, m->area);
    p = force_value(p, m->coverage);
    *p++ = ',';
    p = pu(p, m->blocked);
    *p++ = ',';
    p = pu(p, m->invalid);
    *p++ = ',';
    p = pu(p, m->rejected);
    p = force_value(p, m->body_x * x + m->body_z * z);
    p = force_value(p, m->wheel_x * x + m->wheel_z * z);
    p = force_value(p, m->body_return);
    p = force_value(p, m->wheel_return);
    p = force_value(p, a->flow_candidate);
    p = force_value(p, a->flow_j);
    p = force_value(p, a->flow_up_j);
    p = force_value(p, a->nose_dw);
    p = force_value(p, a->impact_x * x + a->impact_z * z);
    p = force_value(p, a->impact_z * x - a->impact_x * z);
    p = force_value(p, a->impact_y);
    for (unsigned i = 0; i < 3; ++i)
        p = force_value(p, a->impact_dw[i]);
    if (q->active) {
        p = force_value(p, (float)s->gear);
        p = force_value(p, (float)q->pending);
        p = force_value(p, q->delay * 1000);
        p = force_value(p, q->base * 1000);
        p = force_value(p, q->cut * 1000);
        p = force_value(p, q->load);
        p = force_value(p, q->torque);
        p = force_value(p, (float)q->sampled);
        p = force_value(p, s->throttle);
        p = force_value(p, s->brake);
        p = force_value(p, (float)s->handbrake);
        p = force_value(p, s->fwd[1]);
        p = force_value(p, (float)q->driven);
        p = force_value(p, (float)q->grounded);
        p = force_value(p, q->rim);
        p = force_value(p, q->mud);
        p = force_value(p, q->up);
        p = force_value(p, q->floor);
        p = force_value(p, q->accel);
        p = force_value(p, q->wait * 1000);
        p = force_value(p, q->pedal_delta);
        p = force_value(p, (float)q->reason);
        p = force_value(p, (float)q->suggested);
        p = force_value(p, q->cut > 0);
        p = force_value(p, (float)q->handover);
    } else {
        p = ps(p, ",,,,,,,,,,,,,,,,,,,,,,,,,");
    }
    p = force_value(p, a->flow_side_j);
    p = force_value(p, a->flow_yaw);
    p = force_value(p, a->flow_error);
    p = force_value(p, a->flow_steer);
    p = force_value(p, a->slope_dv);
    p = force_value(p, s->linvel[1]);
    p = ride_tokens(p, tr->ride, links);
    p = ride_diagnostics(p, s, tr, links);
    twk_offroad_step_line(line, (unsigned)(p - line));
}
