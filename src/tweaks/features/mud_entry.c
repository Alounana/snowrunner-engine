#include "../tweaks_internal.h"

/* The substance callbacks can arrive in either order. Close the entire batch
 * at the next player step. Never call into Havok from the sampling lock. */
typedef struct {
    uintptr_t body;
    float x, z, depth, radius;
} MudWheel;

typedef struct {
    uintptr_t body;
    float x, z, at[3];
} MudPoint;

typedef struct {
    uintptr_t body;
    uint32_t face, grid, wet;
} MudFace;

enum { MUD_WHEELS = 32, MUD_SKIM_POINTS = 16 };

typedef struct {
    MudWheel wheel[MUD_WHEELS];
    MudPoint point[MUD_SKIM_POINTS];
    MudFace face[32];
    uint32_t wheels, points, faces, cells;
    float area, cover, load_cover, depth;
    float body_x, body_z, wheel_x, wheel_z;
    int invalid, disabled;
} MudFrame;

typedef struct {
    uintptr_t body;
    float age, dry, paused;
} MudClock;

typedef struct {
    MudClock clock[MUD_WHEELS];
    float elapsed;
    uintptr_t truck, chassis, main_body;
    ULONGLONG ms;
    float fx, fz;
    int baseline;
    MudFrame frame;
    MudReport report;
} MudState;

static MudState g_mud;
static volatile LONG g_mud_lock;

static uint32_t word_at(const float *v)
{
    uint32_t value;
    memcpy(&value, v, sizeof(value));
    return value;
}

static float edge2(const float *p)
{
    return p[0] * p[0] + p[1] * p[1] + p[2] * p[2];
}

static int note_point(MudFrame *b, uintptr_t body, const float *v)
{
    uint32_t face = word_at(v + 20), a = word_at(v + 21), c = word_at(v + 22);
    if (face >= 6 || !a || !c || a > 256 || c > 256 || !(v[3] > 0 && v[3] < 100)) return 0;
    float area = sqrtf(edge2(v + 12) * edge2(v + 16));
    if (!(area > 0 && area < 10000 && edge2(v + 8) < 1e12f && absf_s(v[0]) < 1e6f && absf_s(v[2]) < 1e6f)) return 0;
    uint32_t i = 0;
    while (i < b->faces && (b->face[i].body != body || b->face[i].face != face))
        i++;
    if (i == b->faces) {
        if (i >= 32) return 0;
        b->face[b->faces++] = (MudFace){ body, face, a * c, 0 };
        b->cells += a * c;
    }
    MudFace *f = &b->face[i];
    if (f->grid != a * c || ++f->wet > f->grid) return 0;
    float fraction = (float)f->wet / (float)f->grid;
    b->cover = fmaxf(b->cover, fraction);
    /* A small bumper can have one cell. A full cell on a tiny piece is
     * not a full belly. Keep the true fraction for diagnostics. */
    b->load_cover = fmaxf(b->load_cover, fraction * minf_s(area / 3.0f, 1));
    b->area += area / (float)f->grid;
    b->depth = fmaxf(b->depth, v[3]);
    if (g_offroad_prof) {
        b->body_x += v[0];
        b->body_z += v[2];
    }
    if (b->points < MUD_SKIM_POINTS) b->point[b->points] = (MudPoint){ body, v[0], v[2], { v[8], v[9], v[10] } };
    b->points++;
    return 1;
}

/* Invert the projected rolling/axle basis, rather than treating those axes
 * as orthogonal after dropping Y. This retains the original vector cap. */
static int note_wheel(MudState *s, uintptr_t body, const float *v)
{
    MudFrame *b = &s->frame;
    float det = v[8] * v[14] - v[10] * v[12], d = v[16], r = v[17];
    if (!(absf_s(det) > 0.4f && absf_s(det) < 1.1f && edge2(v + 8) < 1.1f && edge2(v + 12) < 1.1f && d >= 0.025f &&
          d < 100 && r > 0.05f && r < 10 && absf_s(v[18]) < 1e5f && absf_s(v[19]) < 1000 && v[20] >= 0 &&
          v[20] < 1e6f && v[21] >= 0 && v[21] < 1e5f && v[3] > 0 && v[3] < 1e4f && absf_s(v[4]) < 1e6f &&
          absf_s(v[6]) < 1e6f) ||
        b->wheels >= MUD_WHEELS)
        return 0;
    float longitudinal = (v[4] * v[14] - v[6] * v[12]) / det;
    float lateral = (v[6] * v[8] - v[4] * v[10]) / det;
    float x = longitudinal * v[8], z = longitudinal * v[10];
    for (uint32_t i = 0; i < b->wheels; i++)
        if (b->wheel[i].body == body) return 0;
    b->wheel[b->wheels++] = (MudWheel){ body, x, z, d, r };
    if (g_offroad_prof) {
        b->wheel_x += x;
        b->wheel_z += z;
        MudReport *m = &s->report;
        float slip = r * absf_s(v[18]) - (v[18] < 0 ? -v[19] : v[19]);
        float k = 1 - clampf_s((d / r - 0.5f) / 1.5f, 0, 1);
        float unit = minf_s(v[20], 8) * v[21] * v[3];
        if (unit > 0.0001f) m->mult_pk = fmaxf(m->mult_pk, sqrtf(v[4] * v[4] + v[6] * v[6]) / unit);
        m->lin_pk = fmaxf(m->lin_pk, v[21]);
        m->depth_r_pk = fmaxf(m->depth_r_pk, d / r);
        m->slip_pk = fmaxf(m->slip_pk, slip);
        m->paddle_min = m->pure_n ? minf_s(m->paddle_min, k * k) : k * k;
        m->pure_j += x * s->fx + z * s->fz;
        m->lateral_abs_j += absf_s(lateral) * sqrtf(v[12] * v[12] + v[14] * v[14]);
        m->pure_n++;
        if (v[20] > 8) m->cap_n++;
    }
    return 1;
}

void mud_entry_sample(uintptr_t body, const float *v, uint32_t kind)
{
    spin_lock_acquire(&g_mud_lock);
    MudState *s = &g_mud;
    if (s->truck) {
        if (!word_at(v + 23)) s->frame.disabled = 1;
        if (!(kind == 5 ? note_point(&s->frame, body, v) : note_wheel(s, body, v))) s->frame.invalid = 1;
    }
    spin_lock_release(&g_mud_lock);
}

void mud_entry_reset(void)
{
    spin_lock_acquire(&g_mud_lock);
    memset(&g_mud, 0, sizeof(g_mud));
    spin_lock_release(&g_mud_lock);
}

void mud_entry_drain(MudReport *out)
{
    spin_lock_acquire(&g_mud_lock);
    if (out) *out = g_mud.report;
    memset(&g_mud.report, 0, sizeof(g_mud.report));
    spin_lock_release(&g_mud_lock);
}

static void report_frame(MudReport *m, const MudFrame *b)
{
    if (b->points > m->points_pk) m->points_pk = b->points;
    if (b->faces > m->faces_pk) m->faces_pk = b->faces;
    if (b->cells > m->cells_pk) m->cells_pk = b->cells;
    m->area_pk = fmaxf(m->area_pk, b->area);
    m->cover_pk = fmaxf(m->cover_pk, b->cover);
    if (b->invalid || b->disabled) m->invalid_n++;
}

/* Do not modify a point while the sampler is still traversing the truck.
 * A broad or deep hit late in the batch vetoes BOTH channels. */
typedef struct {
    float wheel, body;
} MudClearance;

static MudClearance clearance(const MudFrame *b)
{
    /* A partial set of application points would bias the moment. */
    if (b->invalid || b->disabled || b->points > MUD_SKIM_POINTS) return (MudClearance){ 0, 0 };
    if (!b->points) return (MudClearance){ 1, 1 };
    float cover = 1 - eb_smoothstep(0.25f, 0.65f, b->load_cover);
    /* Subdividing the same wet patch must not change wheel relief. */
    float wheel = (1 - eb_smoothstep(0.06f, 0.26f, b->depth)) * cover;
    wheel *= 1 - eb_smoothstep(1.5f, 4.5f, b->area);
    /* Area already counts each wet cell. Grid subdivision alone must not
     * attenuate all chassis corrections a second time. */
    float body = (1 - eb_smoothstep(0.08f, 0.26f, b->depth)) * cover;
    /* Fade by equivalent patch width. This tapers the last few cells
     * earlier while preserving the 5.5 m² broad-contact veto. */
    body *= 1 - eb_smoothstep(sqrtf(1.5f), sqrtf(5.5f), sqrtf(b->area));
    return (MudClearance){ wheel, body };
}

/* Wet time is local to each wheel. A short hole in the terrain samples
 * cannot restart the ramp, nor can changing modes while already submerged. */
static float wheel_entry(MudState *s, const MudWheel *w, float dt, int foot_brake)
{
    MudClock *slot = NULL;
    for (unsigned i = 0; i < MUD_WHEELS; ++i) {
        MudClock *c = &s->clock[i];
        if (c->body == w->body) {
            slot = c;
            break;
        }
        if (!c->body || c->dry >= 0.12f) slot = c;
    }
    if (!slot) return 0;
    if (slot->body != w->body || slot->dry >= 0.12f)
        *slot = (MudClock){ .body = w->body, .age = s->elapsed >= 0.12f ? 0 : 1 };
    slot->dry = 0;
    /* A single allowance per wet episode. Tapping the pedal cannot rearm it. */
    if (foot_brake) {
        float hold = minf_s(dt, fmaxf(0, .65f - slot->paused));
        slot->paused += hold;
        dt -= hold;
    }
    float age = slot->age + dt * 0.5f;
    slot->age = minf_s(slot->age + dt, 1);
    return (1 - eb_smoothstep(.12f, .65f, age)) * (1 - eb_smoothstep(0.65f, 1.45f, w->depth / w->radius));
}

typedef struct {
    uintptr_t body;
    float x, z, at[3];
    int point;
} MudCorrection;

static unsigned plan_corrections(MudState *st, const TruckFrameSnapshot *s, MudClearance gate, MudCorrection *out)
{
    const MudFrame *b = &st->frame;
    float dt = s->dt;
    for (unsigned i = 0; i < MUD_WHEELS; i++)
        if (st->clock[i].body) st->clock[i].dry = minf_s(1, st->clock[i].dry + dt);
    st->elapsed = minf_s(1, st->elapsed + dt);
    if (!b->points && !b->wheels) return 0;
    float speed = absf_s(s->v_fwd);
    int foot_brake = g_enabled && g_on[G_MUD_ENTRY] && !st->baseline && gate.wheel > 0 && !s->handbrake &&
                     s->brake > .02f && s->brake <= 1.01f && speed > .5f && speed < 100 && s->up[1] > .72f;
    if (!g_enabled || !g_on[G_MUD_ENTRY] || st->baseline || s->handbrake ||
        !(s->brake <= 0.02f && s->up[1] > 0.72f && absf_s(s->v_fwd) < 100 && absf_s(s->linvel[0]) < 120 &&
          absf_s(s->linvel[2]) < 120))
        gate = (MudClearance){ 0, 0 };
    float wheel = gate.wheel * g_mud_wheel_entry_relief * eb_smoothstep(.5f, 4, speed);
    float body = gate.body * g_mud_body_skim_relief * eb_smoothstep(0.25f, 1.5f, speed);
    unsigned n = 0;
    for (uint32_t i = 0; i < b->wheels; i++) {
        const MudWheel *w = &b->wheel[i];
        float k = wheel * wheel_entry(st, w, dt, foot_brake);
        if (k > 0 && w->x * s->linvel[0] + w->z * s->linvel[2] < 0)
            out[n++] = (MudCorrection){ w->body, -w->x * k, -w->z * k, { 0 }, 0 };
    }
    if (body > 0) {
        for (uint32_t i = 0; i < b->points; i++) {
            const MudPoint *p = &b->point[i];
            if (p->x * s->linvel[0] + p->z * s->linvel[2] < 0)
                out[n++] = (MudCorrection){ p->body, -p->x * body, -p->z * body, { p->at[0], p->at[1], p->at[2] }, 1 };
        }
    }
    return n;
}

/* Use the same motion methods as C5474C / C5564C, only for bodies still
 * present in the current snapshot. Keep the original moment arm for a
 * chassis contact. Reject reversals, stale points and implausible loads. */
static int apply_correction(const MudCorrection *c, float dt, float *scale)
{
    uintptr_t b = c->body;
    if (!(c->point ? offroad_prof_is_player_body(b) : offroad_prof_is_player_wheel(b))) return 0;
    uintptr_t motion = b + OFF_BODY_MOTION;
    uintptr_t vt = sr_rd_ptr(b, OFF_BODY_MOTION);
    if (!ptr_ok(vt)) return 0;
    uintptr_t fn = sr_rd_ptr(vt, c->point ? OFF_MOTION_VT_APPLY_POINT : OFF_MOTION_VT_APPLY_LIN);
    if (!ptr_ok(fn)) return 0;
    float inv = sr_rd_f32(b, OFF_BODY_INV_MASS);
    float mag = sqrtf(c->x * c->x + c->z * c->z);
    if (!(inv > 1e-7f && inv < 1 && mag > 1e-5f && mag < 1e5f)) return 0;
    const float *lv = (const float *)(b + OFF_BODY_LINVEL);
    float vx = lv[0], vz = lv[2];
    if (!(c->x * vx + c->z * vz > 0)) return 0;
    if (c->point) {
        const float *com = (const float *)(b + OFF_BODY_COM);
        const float *av = (const float *)(b + OFF_BODY_ANGVEL);
        float x = c->at[0] - com[0], y = c->at[1] - com[1], z = c->at[2] - com[2];
        if (!(x * x + y * y + z * z < 625)) return 0;
        vx += av[1] * z - av[2] * y;
        vz += av[0] * y - av[1] * x;
    }
    float along = (c->x * vx + c->z * vz) / mag;
    if (!(along > 0.1f && along < 150)) return 0;
    *scale = minf_s(1, minf_s(0.1f * along, 60 * dt) / (mag * inv));
    __attribute__((aligned(16))) float j[4] = { c->x * (*scale), 0, c->z * (*scale), 0 };
    if (c->point) {
        typedef void (*ApplyPoint)(void *, const float *, const float *);
        __attribute__((aligned(16))) float at[4] = { c->at[0], c->at[1], c->at[2], 0 };
        ((ApplyPoint)fn)((void *)motion, j, at);
    } else
        ((hk_apply_imp_fn)fn)((void *)motion, j);
    return 1;
}

void mud_entry_step(const TruckFrameSnapshot *s, MudStep *step)
{
    if (!s || !s->is_player || s->is_remote || s->is_trailer) return;
    MudCorrection out[MUD_WHEELS + MUD_SKIM_POINTS];
    unsigned n = 0;
    int baseline = twk_offroad_baseline_active();
    float norm = sqrtf(s->fwd[0] * s->fwd[0] + s->fwd[2] * s->fwd[2]);
    int valid =
        s->truck && s->main_body && s->has_body && norm > 0.1f && norm < 1.1f && s->dt >= 0.001f && s->dt < 0.025f;
    spin_lock_acquire(&g_mud_lock);
    MudState *st = &g_mud;
    if (!valid || st->truck != s->truck || st->main_body != s->main_body || st->chassis != s->chassis ||
        st->baseline != baseline || s->now_ms - st->ms > 250) {
        memset(st, 0, sizeof(*st));
    }
    if (valid) {
        const MudFrame *b = &st->frame;
        MudClearance gate = clearance(b);
        int blocked = b->points && !b->invalid && !b->disabled && !gate.body && !gate.wheel;
        if (g_offroad_prof) {
            report_frame(&st->report, b);
            if (blocked) st->report.blocked_n++;
        }
        n = plan_corrections(st, s, gate, out);
        if (step) {
            step->body_x = b->body_x;
            step->body_z = b->body_z;
            step->wheel_x = b->wheel_x;
            step->wheel_z = b->wheel_z;
            step->depth = b->depth;
            step->area = b->area;
            step->coverage = b->load_cover;
            step->points = b->points;
            step->wheels = b->wheels;
            step->invalid = b->disabled || b->invalid;
            step->blocked = blocked;
        }
        if (st->frame.wheels || st->frame.points || st->frame.invalid || st->frame.disabled)
            memset(&st->frame, 0, sizeof(st->frame));
        st->truck = s->truck;
        st->main_body = s->main_body;
        st->chassis = s->chassis;
        st->ms = s->now_ms;
        st->baseline = baseline;
        st->fx = s->fwd[0] / norm;
        st->fz = s->fwd[2] / norm;
    }
    spin_lock_release(&g_mud_lock);
    if (valid && !__atomic_load_n(&g_offroad_fluid_cb, __ATOMIC_RELAXED))
        __atomic_store_n(&g_offroad_fluid_cb, (uintptr_t)offroad_fluid_hook, __ATOMIC_RELEASE);
    if (!n || twk_offroad_baseline_active()) return;
    MudReport actual = { 0 };
    for (unsigned i = 0; i < n; ++i) {
        float scale;
        const MudCorrection *c = &out[i];
        if (!apply_correction(c, s->dt, &scale)) {
            actual.invalid_n++;
            continue;
        }
        float j = scale * (c->x * s->fwd[0] + c->z * s->fwd[2]) / norm;
        if (c->point) {
            actual.body_relief_j += j;
            actual.body_fix_n++;
        } else {
            actual.wheel_relief_j += j;
            actual.wheel_fix_n++;
        }
    }
    if (step) {
        step->wheel_return = actual.wheel_relief_j;
        step->body_return = actual.body_relief_j;
        step->rejected = actual.invalid_n;
    }
    if (g_offroad_prof) {
        spin_lock_acquire(&g_mud_lock);
        if (st->truck == s->truck && st->main_body == s->main_body) {
            st->report.body_relief_j += actual.body_relief_j;
            st->report.wheel_relief_j += actual.wheel_relief_j;
            st->report.body_fix_n += actual.body_fix_n;
            st->report.wheel_fix_n += actual.wheel_fix_n;
            st->report.invalid_n += actual.invalid_n;
        }
        spin_lock_release(&g_mud_lock);
    }
}
