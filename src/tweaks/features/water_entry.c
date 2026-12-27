#include "../tweaks_internal.h"

/* Single local driver. All immersed chassis pieces share one vertical impulse
 * budget per simulation step. No allocations or game calls under this lock. */
typedef struct {
    uintptr_t truck, chassis, main_body;
    ULONGLONG ms;
    float depth, last_depth, rise, mass, speed, vx, vz;
    float drag_j, previous_dt, filtered_drag, hold, light;
    float requested, share, remaining, pulse, cooldown, trough, crest, age, dry;
    int armed, enabled;
} WaterState;

static volatile LONG g_water_lock;
static WaterState g_entry;

void water_entry_reset(void)
{
    spin_lock_acquire(&g_water_lock);
    memset(&g_entry, 0, sizeof(g_entry));
    spin_lock_release(&g_water_lock);
}

static float distributed_mass(const TruckFrameSnapshot *s)
{
    if (!ptr_ok(s->wheels_beg) || !ptr_ok(s->wheels_end) || s->n_wheels < 1 || s->n_wheels > 32 ||
        s->wheels_end - s->wheels_beg != s->n_wheels * 8u)
        return 0;
    float kg = 0;
    for (size_t i = 0; i < s->n_wheels; i++) {
        uintptr_t wm = sr_rd_ptr(s->wheels_beg, i * 8u);
        uintptr_t w = ptr_ok(wm) ? sr_rd_ptr(wm, OFF_WMODEL_WHEEL) : 0;
        if (!ptr_ok(w)) return 0;
        float share = sr_rd_f32(w, OFF_WHEEL_AVG_MASS);
        if (!(share > 0 && share < 1e6f)) return 0;
        kg += share;
    }
    return kg;
}

/* Use the preceding step's deepest body sample. Differences include motion
 * across the shoreline as well as changes of surface height. A fresh trough
 * is required before another pulse can start in the same pool. */
static void update_entry(WaterState *w, float dt)
{
    float depth = w->depth;
    float delta = depth - w->last_depth;
    w->last_depth = depth;
    w->depth = 0;
    w->dry = depth > 0 ? 0 : w->dry + dt;
    if (w->dry > 0.12f) {
        w->armed = 1;
        w->crest = w->trough = w->age = w->rise = w->pulse = 0;
    }
    if (depth > w->crest) w->crest = depth;
    if (!w->armed && depth < w->crest - 0.16f) {
        w->armed = 1;
        w->trough = depth;
    }
    w->trough = minf_s(w->trough, depth);
    w->cooldown = w->cooldown > dt ? w->cooldown - dt : 0;
    /* Filter depth change before limiting the rate. A shoreline step must
     * not lose most of its depth at high physics rates. */
    w->rise = clampf_s((.025f * w->rise + delta) / (.025f + dt), -8, 8);
    if (w->armed && w->cooldown <= 0 && depth > w->trough + 0.015f && w->rise > 0.18f) {
        w->armed = 0;
        w->age = 0;
        w->crest = depth;
        w->cooldown = 0.45f;
    }
    if (depth > 0) w->age = minf_s(1, w->age + dt);
    float window = 1 - eb_smoothstep(0.20f, 0.45f, w->age);
    w->pulse = (!w->armed && depth >= w->crest - .015f && depth > 0 && depth < 1.6f)
                   ? window * eb_smoothstep(0.08f, 1.2f, w->rise) * eb_smoothstep(0.0f, 0.035f, w->age)
                   : 0;
    /* Distribute over all contact points using the preceding step's total
     * demand. Keep a hard cap if more points enter during the current step. */
    /* Estimate the original opposing load BEFORE relief, using all points
     * from a completed step. Do not feed the reduced impulse back into the gate. */
    w->light = 1 - eb_smoothstep(10000, 23000, w->mass);
    float drag = w->previous_dt > 0 ? w->drag_j / (w->mass * w->previous_dt) : 0;
    w->previous_dt = dt;
    w->drag_j = 0;
    if (w->dry > 0.12f) w->filtered_drag = 0;
    w->filtered_drag += dt / (0.05f + dt) * (minf_s(50, drag) - w->filtered_drag);
    w->hold = 0.8f * eb_smoothstep(10, 24, w->filtered_drag) * (1 - eb_smoothstep(0.42f, 0.90f, w->age));
    /* The light truck's measured lift peaks often occur before wheel contact.
     * Keep the damping window, reduce the shared budget and local demand equally. */
    float cap = w->mass * dt * g_water_entry_lift * (1 - 0.22f * w->light);
    w->share = w->requested > cap ? cap / w->requested : 1;
    w->requested = 0;
    w->remaining = cap * w->pulse;
}

void water_entry_step(const TruckFrameSnapshot *s)
{
    if (!s || !s->is_player || s->is_remote || s->is_trailer) return;
    int active = g_enabled && g_on[G_WATER_ENTRY] && !twk_offroad_baseline_active() &&
                 (g_water_entry_relief > 0 || g_water_entry_lift > 0) && s->has_body && s->main_body && s->truck &&
                 s->dt >= 0.001f && s->dt < 0.025f && s->up[1] > 0.72f && isfinite(s->v_fwd) &&
                 isfinite(s->linvel[0]) && isfinite(s->linvel[2]);
    float mass = active ? distributed_mass(s) : 0;
    active = active && mass >= 500 && mass <= 200000;
    spin_lock_acquire(&g_water_lock);
    WaterState *w = &g_entry;
    if (!active || w->truck != s->truck || w->main_body != s->main_body || w->chassis != s->chassis ||
        s->now_ms - w->ms > 250) {
        memset(w, 0, sizeof(*w));
        w->age = 1; /* Starting submerged must not cause an entry kick. */
    }
    if (active) {
        w->enabled = 1;
        w->truck = s->truck;
        w->chassis = s->chassis;
        w->main_body = s->main_body;
        w->ms = s->now_ms;
        w->mass = mass;
        w->speed = absf_s(s->v_fwd);
        w->vx = s->linvel[0];
        w->vz = s->linvel[2];
        update_entry(w, s->dt);
    }
    spin_lock_release(&g_water_lock);
    if (active && !__atomic_load_n(&g_offroad_fluid_cb, __ATOMIC_RELAXED))
        __atomic_store_n(&g_offroad_fluid_cb, (uintptr_t)offroad_fluid_hook, __ATOMIC_RELEASE);
}

/* Input is the post-normalization impulse. Return only an XZ multiplier
 * and a pre-normalization Y increment to the body cave. The return value
 * isolates the additional load-dependent relief for telemetry. */
float water_entry_point(float *v)
{
    if (!g_enabled || !g_on[G_WATER_ENTRY] || twk_offroad_baseline_active() ||
        !(v[5] > 0.001f && v[5] < 10000 && v[3] > 0 && v[3] < 100 && absf_s(v[4]) < 150 && absf_s(v[0]) < 1e7f &&
          absf_s(v[1]) < 1e7f && absf_s(v[2]) < 1e7f))
        return 0;
    float extra = 0;
    spin_lock_acquire(&g_water_lock);
    WaterState *w = &g_entry;
    if (w->enabled) {
        if (v[3] > w->depth) w->depth = v[3];
        float speed = eb_smoothstep(3, 10, w->speed);
        float work = -(v[0] * w->vx + v[2] * w->vz);
        if (speed > 0 && work > 0 && isfinite(work)) {
            float horizontal = sqrtf(w->vx * w->vx + w->vz * w->vz);
            if (horizontal > 0.1f) w->drag_j += work / horizontal;
            float shallow = 1 - eb_smoothstep(0.12f, 1.25f, v[3]);
            float early = 1 - eb_smoothstep(0.09f, 0.52f, w->age);
            float limit = clampf_s(g_water_entry_relief * w->light * speed, 0, 0.60f);
            float base = limit * (0.55f * shallow + 0.45f * early);
            extra = (limit - base) * w->hold;
            v[6] = 1 - (base + extra);
            /* Damping only on descending points. Bound local lift by the
             * opposing impulse, then debit the shared per-step mass budget. */
            float down = eb_smoothstep(0.12f, 1.65f, -v[4]);
            float local = 0.18f * work / w->speed * down * speed * eb_smoothstep(0, 0.10f, v[3]) *
                          (1 - eb_smoothstep(0.55f, 1.45f, v[3]));
            local *= minf_s(1, g_water_entry_lift / 1.35f) * (1 - 0.22f * w->light);
            w->requested += local;
            float lift = minf_s(w->remaining, local * w->share * w->pulse);
            if (lift > 0) {
                w->remaining -= lift;
                v[7] = lift / v[5];
            }
        }
    }
    spin_lock_release(&g_water_lock);
    return extra;
}
