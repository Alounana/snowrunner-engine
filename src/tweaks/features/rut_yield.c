#include "../tweaks_internal.h"

/* One atomic snapshot for the local player. Read only values on Havok workers,
 * never an action pointer. A new driver or a baseline interval ages out all
 * previous footprints without clearing a live table under a reader. */
typedef struct {
    int16_t fx, fz, steer;
    uint16_t epoch;
} RutDriver;

static uint64_t g_driver;
static uintptr_t g_owner;
static uint16_t g_epoch;
static uint32_t g_pairs, g_drops, g_drop_um, g_lips, g_yields, g_follows, g_relief;

void rut_publish(const TruckFrameSnapshot *s)
{
    RutDriver d = { 0 };
    uintptr_t owner = s && s->is_player && !s->is_remote && !s->is_trailer && s->has_body &&
                              !twk_offroad_baseline_active() && g_on[G_TERRAIN_SMOOTH]
                          ? s->truck
                          : 0;
    uint16_t epoch = __atomic_load_n(&g_epoch, __ATOMIC_ACQUIRE);
    if (owner != __atomic_exchange_n(&g_owner, owner, __ATOMIC_ACQ_REL))
        epoch = __atomic_add_fetch(&g_epoch, 1, __ATOMIC_ACQ_REL);
    if (owner && ptr_ok(s->action) && s->gear > 0 && !s->handbrake && s->up[1] > .85f && s->v_fwd > .08f) {
        float x = s->fwd[0], z = s->fwd[2], len = sqrtf(x * x + z * z);
        float steer = sr_rd_f32(s->action, OFF_ACT_STEER_IN);
        if (len > .8f && len < 1.1f && fabsf(steer) <= 1.1f) {
            d.fx = (int16_t)(x * 30000 / len);
            d.fz = (int16_t)(z * 30000 / len);
            d.steer = (int16_t)copysignf(10000 * level_smoothstep(fabsf(steer), .03f, .18f), steer);
            d.epoch = epoch;
        }
    }
    uint64_t bits;
    _Static_assert(sizeof(d) == sizeof(bits), "driver snapshot");
    memcpy(&bits, &d, sizeof(bits));
    __atomic_store_n(&g_driver, bits, __ATOMIC_RELEASE);
}

void rut_heading(int *x, int *z)
{
    uint64_t bits = __atomic_load_n(&g_driver, __ATOMIC_ACQUIRE);
    RutDriver d;
    memcpy(&d, &bits, sizeof(d));
    *x = d.fx;
    *z = d.fz;
}

static void peak(uint32_t *p, uint32_t v)
{
    uint32_t old = __atomic_load_n(p, __ATOMIC_RELAXED);
    while (v > old && !__atomic_compare_exchange_n(p, &old, v, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
    }
}

void rut_note_applied(float relief, int following)
{
    __atomic_fetch_add(&g_yields, 1u, __ATOMIC_RELAXED);
    if (following) __atomic_fetch_add(&g_follows, 1u, __ATOMIC_RELAXED);
    peak(&g_relief, (uint32_t)(relief * 10000 + .5f));
}

void rut_drain(RutReport *out)
{
    RutReport r;
    r.pairs = __atomic_exchange_n(&g_pairs, 0, __ATOMIC_RELAXED);
    r.drops = __atomic_exchange_n(&g_drops, 0, __ATOMIC_RELAXED);
    r.drop_mm = .001f * __atomic_exchange_n(&g_drop_um, 0, __ATOMIC_RELAXED);
    r.lips = __atomic_exchange_n(&g_lips, 0, __ATOMIC_RELAXED);
    r.yields = __atomic_exchange_n(&g_yields, 0, __ATOMIC_RELAXED);
    r.follows = __atomic_exchange_n(&g_follows, 0, __ATOMIC_RELAXED);
    r.relief_pct = .01f * __atomic_exchange_n(&g_relief, 0, __ATOMIC_RELAXED);
    if (out) *out = r;
}

/* Tokens are identity only. Revisit the exact same lattice vertex through
 * the current verified reader, never compare moving, interpolated samples.
 * Collisions and contention may lose observations, never stall the solver. */
typedef struct {
    LONG busy;
    unsigned epoch, index;
    uintptr_t terrain, first, pressing;
    ULONGLONG seen, pressed;
    float height, px, pz, from_x, from_z, weight;
} RutNode;

static RutNode g_nodes[2048];

/* Copy the winning stamp before replacement. No extra node lookups or
 * wheel dereferences. Distance and alternative weights are diagnostic only. */
typedef struct {
    uintptr_t body;
    unsigned age;
    float x, z, weight;
} RutStamp;

static float visit_node(const RutContact *c, unsigned epoch, int x, int z, ULONGLONG now, int measure, float dx,
                        float dz, float pressure, float weight, RutStamp *stamp)
{
    unsigned index = (unsigned)(49 * z + x);
    unsigned hash = index * 2654435761u ^ (unsigned)(c->hf >> 4);
    RutNode *n = &g_nodes[(hash ^ (hash >> 16)) & 2047u];
    float h = measure ? c->height(c->hf, x, z) * c->scale[1] : 0;
    if (!isfinite(h) || InterlockedCompareExchange(&n->busy, 1, 0)) return 0;
    if (n->terrain != c->hf || n->index != index || n->epoch != epoch) {
        n->terrain = c->hf;
        n->index = index;
        n->epoch = epoch;
        n->first = n->pressing = 0;
    }
    if (measure) {
        ULONGLONG age = now - n->seen;
        if (!n->first || age > 3500 || (n->first != c->wb && age >= 60)) {
            if (n->first && age <= 3500) {
                float drop = n->height - h;
                if (fabsf(drop) <= .25f) {
                    __atomic_fetch_add(&g_pairs, 1u, __ATOMIC_RELAXED);
                    if (drop >= .002f) {
                        __atomic_fetch_add(&g_drops, 1u, __ATOMIC_RELAXED);
                        peak(&g_drop_um, (uint32_t)(drop * 1000000 + .5f));
                    }
                }
            }
            n->first = c->wb;
            n->height = h;
            n->seen = now;
        }
    }
    float age = (float)(now - n->pressed);
    float prior = n->pressing ? fmaxf(0, n->px * dx + n->pz * dz) * (1 - level_smoothstep(age, 900, 3000)) : 0;
    float memory = n->pressing == c->wb ? 0 : prior * level_smoothstep(age, 25, 70);
    if (stamp && memory > 0) *stamp = (RutStamp){ n->pressing, (unsigned)age, n->from_x, n->from_z, n->weight };
    /* Peak shear, never a sum over callbacks or a change to the game's height map. */
    if (pressure > .001f && pressure >= prior) {
        n->pressing = c->wb;
        n->pressed = now;
        n->px = pressure * dx;
        n->pz = pressure * dz;
        n->from_x = c->x;
        n->from_z = c->z;
        n->weight = weight;
    }
    InterlockedExchange(&n->busy, 0);
    return memory;
}

static float profile(const RutContact *c, float x, float z)
{
    if (!(x >= 0 && x < 48 && z >= 0 && z < 48)) return NAN;
    int i = (int)x, j = (int)z;
    float u = x - i, v = z - j;
    float a = c->height(c->hf, i, j), b = c->height(c->hf, i + 1, j);
    float d = c->height(c->hf, i, j + 1), e = c->height(c->hf, i + 1, j + 1);
    return ((a + (b - a) * u) * (1 - v) + (d + (e - d) * u) * v) * c->scale[1];
}

/* Look across the vehicle towards the rising side, not along the turned
 * tire. The low shoulder must sit below BOTH ends of the cross-section.
 * Subtract the road camber and retain the entire longitudinal gradient. */
float rut_adjust(const RutContact *c, float grad[2], ULONGLONG now, int *following)
{
    uint64_t bits = __atomic_load_n(&g_driver, __ATOMIC_ACQUIRE);
    RutDriver d;
    memcpy(&d, &bits, sizeof(d));
    *following = 0;
    if (c->probe) *c->probe = (RutProbe){ 0 };
    if ((!d.fx && !d.fz) || !(c->depth >= 0 && c->depth < .10f && c->up > .78f) ||
        sr_rd_u8(c->wheel, OFF_WHEEL_ASPHALT) || sr_rd_u8(c->wheel, OFF_WHEEL_ON_ICE))
        return 0;
    float mud = sr_rd_f32(c->wheel, OFF_WHEEL_MUD_DEPTH), water = sr_rd_f32(c->wheel, OFF_WHEEL_WATER_DEPTH);
    if (!(fabsf(mud) < .15f && fabsf(water) < .09f)) return 0;
    const float *v = (const float *)(c->wb + OFF_BODY_LINVEL);
    const float *f = (const float *)(c->wheel + OFF_WHEEL_FORWARD);
    float fx = d.fx / 30000.f, fz = d.fz / 30000.f;
    float speed = v[0] * fx + v[2] * fz;
    float side = v[2] * fx - v[0] * fz;
    if (!(speed > .08f && speed < 100 && fabsf(v[1]) < 3 && fabsf(side) < .55f * speed)) return 0;

    float x = c->x / c->scale[0], z = c->z / c->scale[2];
    if (!(x >= 0 && x < 48 && z >= 0 && z < 48)) return 0;
    int i = (int)x, j = (int)z;
    if (g_offroad_prof) visit_node(c, d.epoch, (int)(x + .5f), (int)(z + .5f), now, 1, 0, 0, 0, 0, NULL);

    RutProbe *p = c->probe;
    float steer = fabsf((float)d.steer) * .0001f;
    if (p) {
        p->reason = d.steer ? RUT_SLOPE : RUT_ROLL;
        p->steer = steer;
        p->steer_dir = (d.steer > 0) - (d.steer < 0);
    }
    if (!d.steer || !(grad[0] * grad[0] + grad[1] * grad[1] < .25f)) return 0;
    float dx = fx * c->c0[2] - fz * c->c0[0], dz = fx * c->c2[2] - fz * c->c2[0];
    float len = sqrtf(dx * dx + dz * dz);
    if (!(len > .95f && len < 1.05f)) return 0;
    float sign = dx * grad[0] + dz * grad[1] < 0 ? -1.f : 1.f;
    dx *= sign / len;
    dz *= sign / len;
    float across = dx * grad[0] + dz * grad[1];
    float along = dz * grad[0] - dx * grad[1];
    float turn = (fx * f[2] - fz * f[0]) * sign;
    if (!(across > .018f && across < .38f && fabsf(along) < .30f && fabsf(turn) < .9f && fx * f[0] + fz * f[2] > .45f))
        return 0;

    float sx = dx / c->scale[0], sz = dz / c->scale[2];
    if (p) {
        p->reason = RUT_EDGE;
        p->turn = turn;
        p->sign = sign < 0 ? -1 : 1;
        p->sx = sx;
        p->sz = sz;
    }
    float left = profile(c, x - 1.25f * sx, z - 1.25f * sz);
    float low = profile(c, x - .45f * sx, z - .45f * sz);
    float high = profile(c, x + .45f * sx, z + .45f * sz);
    float right = profile(c, x + 1.25f * sx, z + 1.25f * sz);
    if (!isfinite(left) || !isfinite(low) || !isfinite(high) || !isfinite(right)) return 0;
    float camber = (right - left) / 2.5f;
    float trough = left + .80f * camber - low;
    float rise = high - low - .90f * camber;
    float excess = across - fmaxf(0, camber);
    if (p) {
        p->reason = RUT_SHAPE;
        p->trough = trough;
        p->rise = rise;
    }
    if (!(trough > .006f && trough < .38f && rise > .009f && rise < .44f && left > low && right > low &&
          excess > .006f && fabsf(camber) < .18f))
        return 0;
    if (g_offroad_prof) __atomic_fetch_add(&g_lips, 1u, __ATOMIC_RELAXED);
    if (p) p->reason = RUT_OFF;
    if (!g_on[G_RUT_YIELD]) return 0;

    float shape = level_smoothstep(trough, .006f, .05f) * (1 - level_smoothstep(trough, .24f, .38f)) *
                  level_smoothstep(rise, .009f, .045f) * (1 - level_smoothstep(rise, .28f, .44f)) *
                  level_smoothstep(fminf(left, right) - low, 0, .03f) * level_smoothstep(excess, .006f, .055f);
    shape = sqrtf(shape);
    shape *= (1 - level_smoothstep(fabsf(camber), .075f, .18f)) * (1 - level_smoothstep(fabsf(along), .12f, .30f)) *
             (1 - level_smoothstep(across, .22f, .38f));
    float roll = level_smoothstep(speed, .08f, .75f) * level_smoothstep(c->up, .78f, .94f) *
                 (1 - level_smoothstep(c->depth, .04f, .10f)) * (1 - level_smoothstep(fabsf(v[1]), .9f, 3)) *
                 (1 - level_smoothstep(fabsf(side) / speed, .18f, .55f)) *
                 (1 - level_smoothstep(fabsf(mud), .04f, .15f)) * (1 - level_smoothstep(fabsf(water), .025f, .09f));
    float effort = level_smoothstep(turn, .003f, .055f);
    float memory = 0, trial = 0, lateral_trial = 0, strongest = 0;
    for (int b = 0; b < 2; b++) {
        for (int a = 0; a < 2; a++) {
            float w = (a ? x - i : 1 - (x - i)) * (b ? z - j : 1 - (z - j));
            if (w <= 0) continue;
            RutStamp stamp = { 0 };
            float part = w * visit_node(c, d.epoch, i + a, j + b, now, 0, dx, dz, effort * steer * shape * roll * w, w,
                                        p ? &stamp : NULL);
            memory += part;
            if (p && part > 0) {
                float ox = c->x - stamp.x, oz = c->z - stamp.z;
                float dist = sqrtf(ox * ox + oz * oz), lateral = fabsf(ox * dx + oz * dz);
                float boosted = part * (2 - stamp.weight);
                trial += boosted * (1 - level_smoothstep(dist, .125f, .50f));
                lateral_trial += boosted * (1 - level_smoothstep(lateral, .125f, .50f));
                if (part > strongest) {
                    strongest = part;
                    p->source = stamp.body;
                    p->age_ms = stamp.age;
                    p->distance = dist;
                    p->lateral = lateral;
                }
            }
        }
    }
    /* The existing input envelope fades to zero around center. Only the
     * inherited component needs driver agreement. Keep the actual wheel
     * response, including counter-steering axles, independent of that sign. */
    int aligned = d.steer * sign > 0;
    float accept = level_smoothstep(turn, -.09f, 0);
    float prior_trail = .72f * memory * accept;
    float trail = aligned ? prior_trail : 0;
    float gain = .52f * excess * shape * roll * steer;
    float cut = fminf(.075f, gain * fmaxf(effort, trail));
    if (p) {
        p->shape = shape;
        p->roll = roll;
        p->trail = trail;
        float old = fminf(.075f, gain * fmaxf(effort, prior_trail));
        float alt = fminf(.075f, gain * fmaxf(effort, aligned ? .72f * trial * accept : 0));
        float lat = fminf(.075f, gain * fmaxf(effort, aligned ? .72f * lateral_trial * accept : 0));
        p->trial = alt > .0000001f ? alt / across : 0;
        p->lateral_trial = lat > .0000001f ? lat / across : 0;
        if (old > .0000001f && old > cut) p->blocked_relief = (old - (cut > .0000001f ? cut : 0)) / across;
        p->reason = (effort > 0 || trail > 0) ? RUT_FADE : (turn < -.015f ? RUT_AWAY : RUT_PASSIVE);
    }
    if (!(cut > .0000001f)) return 0;
    *following = trail > effort;
    grad[0] -= cut * dx;
    grad[1] -= cut * dz;
    return cut / across;
}
