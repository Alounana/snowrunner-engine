#ifndef HZ_ICE_TRACE_H
#define HZ_ICE_TRACE_H

static int ice_solo, ice50_armed;

/* All game reads are from live callbacks. Frame keys only match phases
 * within one invocation. Never dereference an address from an earlier step. */
typedef struct {
    uintptr_t plant;
    const char *type;
    unsigned layer, broken;
} IceIdentity;

static uintptr_t ice_ptr(uintptr_t p, unsigned off)
{
    return *(const uintptr_t *)(p + off);
}

static IceIdentity ice_identity(uintptr_t body)
{
    IceIdentity id = { 0, "unknown", 0, 2 };
    if (!ptr_ok(body)) return id;
    id.layer = *(const unsigned *)(body + 0x4c) & 31;
    unsigned count = *(const unsigned *)(body + 0xc0);
    uintptr_t props = ice_ptr(body, 0xb8);
    if (!ptr_ok(props) || count > 64) return id;
    for (unsigned i = 0; i < count; ++i, props += 16) {
        if (*(const unsigned *)props != 112) continue;
        uintptr_t plant = ice_ptr(props, 8);
        if (!ptr_ok(plant)) break;
        id.plant = plant;
        id.broken = *(const unsigned char *)(plant + 0x19);
        uintptr_t desc = ice_ptr(plant, 0x10);
        if (!ptr_ok(desc)) break;
        size_t len = ice_ptr(desc, 0x60), cap = ice_ptr(desc, 0x68);
        if (!len || cap < 15 || len > cap || cap > 4096) break;
        uintptr_t str = cap < 16 ? desc + 0x50 : ice_ptr(desc, 0x50);
        if (!ptr_ok(str)) break;
        id.type = len == 3 && !memcmp((const void *)str, "Ice", 4) ? "Ice" : "other";
        break;
    }
    return id;
}

/* D33D6A is reached only after the active flag, successful sample and
 * depth tests. Physics never depends on the trace slot, budget or logger. */
/* One charge per body/instance per physics tick, even for multiple actions.
 * No catch-up for ticks outside the medium. Contention/full buckets keep XZ. */
typedef struct {
    uintptr_t body, plant;
    unsigned mask;
} IceKey;
typedef struct {
    LONG busy;
    unsigned step, count;
    IceKey keys[8];
} IceBucket;
static IceBucket ice_steps[1024];
typedef struct {
    float xz, y;
} IceScale;
typedef struct {
    unsigned horizontal, down, up, tilt, yaw;
} IceRates;
static IceRates ice_rates;

static void ice_rate(unsigned *dst, unsigned hz, float half)
{
    if (half > 0 && half < 0.01f) half = 0.01f;
    float scale = hz && isfinite(half) && half > 0 ? powf(0.5f, 1.0f / (hz * half)) : 1.0f;
    unsigned bits;
    memcpy(&bits, &scale, 4);
    __atomic_store_n(dst, bits, __ATOMIC_RELEASE);
}

static void ice_set_rate(unsigned hz, float half)
{
    ice_rate(&ice_rates.horizontal, hz, half);
    ice_rate(&ice_rates.down, hz, 0.15f);
    ice_rate(&ice_rates.up, hz, 0.08f);
    ice_rate(&ice_rates.tilt, hz, 0.20f);
    ice_rate(&ice_rates.yaw, hz, 0.40f);
}

static float ice_factor(unsigned *src)
{
    unsigned bits = __atomic_load_n(src, __ATOMIC_ACQUIRE);
    float scale;
    memcpy(&scale, &bits, 4);
    return scale;
}

static int ice_charge(uintptr_t body, uintptr_t plant, unsigned bit)
{
    if (!g_phys_step_ptr) return 0;
    int apply = 0;
    IceBucket *b = &ice_steps[((body >> 5) ^ (plant >> 8) ^ (body >> 15)) & 1023];
    if (InterlockedExchange(&b->busy, 1)) {
        InterlockedIncrement(&ice_skipped);
        return 0;
    }
    unsigned step = *g_phys_step_ptr;
    if (step != b->step) {
        b->step = step;
        b->count = 0;
    }
    unsigned i = 0;
    while (i < 8 && i < b->count && (b->keys[i].body != body || b->keys[i].plant != plant))
        ++i;
    if (i == 8) {
        InterlockedIncrement(&ice_skipped);
    } else {
        if (i == b->count) {
            b->keys[i] = (IceKey){ body, plant, 0 };
            b->count = i + 1;
        }
        apply = !(b->keys[i].mask & bit);
        b->keys[i].mask |= bit;
        if (!apply) InterlockedIncrement(&ice_repeat);
    }
    InterlockedExchange(&b->busy, 0);
    return apply;
}

static IceScale ice_motion_scale(uintptr_t body, unsigned medium, int angular)
{
    IceScale vanilla = { 0 };
    int full = g_ice_vertical_rotation;
    if (!g_on[G_CORE] || !g_ice_keep_horizontal || medium != 104 || !ptr_ok(body) || (angular && !full)) return vanilla;
    IceIdentity id = ice_identity(body);
    if (id.layer != 6 || id.broken != 1 || strcmp(id.type, "Ice")) return vanilla;
    float v[3];
    memcpy(v, (const void *)(body + (angular ? 0x240 : 0x230)), sizeof v);
    if (!isfinite(v[0]) || !isfinite(v[2]) || (full && !isfinite(v[1]))) return vanilla;
    if (!ice_charge(body, id.plant, angular ? 2u : 1u)) return (IceScale){ 1, full ? 1 : 0 };
    if (angular) return (IceScale){ ice_factor(&ice_rates.tilt), ice_factor(&ice_rates.yaw) };
    return (IceScale){ ice_factor(&ice_rates.horizontal),
                       full ? ice_factor(v[1] < 0 ? &ice_rates.down : &ice_rates.up) : 0 };
}

/* Observation only. A collision evicts a sample, never an identity used
 * for gameplay. No pointer here is dereferenced on a subsequent call. */
typedef struct {
    LONG busy;
    uintptr_t body, plant, truck;
    unsigned channel, step, state, strong;
} IceGate;
static IceGate ice_gates[8192];

static int ice_take(uintptr_t body, uintptr_t plant, uintptr_t truck, unsigned channel, unsigned state, unsigned strong,
                    unsigned step)
{
    uintptr_t hash = (body >> 4) ^ (body >> 18) ^ (plant >> 7) ^ (channel * 2654435761u);
    IceGate *g = &ice_gates[hash & 8191];
    if (InterlockedCompareExchange(&g->busy, 1, 0)) {
        InterlockedIncrement(&ice_busy);
        return 0;
    }
    int fresh = g->body != body || g->plant != plant || g->truck != truck || g->channel != channel ||
                g->state != state || step - g->step >= (channel ? 24u : 120u);
    int take = fresh || (strong && !g->strong);
    if (take) {
        g->body = body;
        g->plant = plant;
        g->truck = truck;
        g->channel = channel;
        g->state = state;
        g->step = step;
        g->strong = strong;
    }
    InterlockedExchange(&g->busy, 0);
    if (!take) InterlockedIncrement(&ice_thinned);
    return take;
}

static unsigned ice_step(void)
{
    return g_phys_step_ptr ? *g_phys_step_ptr : 0;
}

static int ice_enabled(void)
{
    return g_log_on && g_event_log && g_trace_log && g_on[G_CORE] && g_phys_step_ptr;
}

/* Hex float bits preserve signed zero and tiny nonzero velocities. */
static char *ice_vec(char *p, const void *v)
{
    unsigned bits[3];
    memcpy(bits, v, sizeof bits);
    for (unsigned i = 0; i < 3; i++)
        p = px(p, bits[i], 8);
    return p;
}

static char *ice_head(char *p, const char *tag, uintptr_t body, IceIdentity id)
{
    p = hz_pu64(ps(p, tag), GetTickCount64());
    p = pu(ps(p, " step="), ice_step());
    p = pu(ps(p, " seq="), (unsigned)InterlockedIncrement(&ice_seq));
    p = pu(ps(p, " tid="), GetCurrentThreadId());
    p = scene_id(ps(p, " body="), body);
    p = scene_id(ps(p, " plant="), id.plant);
    p = ps(ps(p, " type="), id.type);
    p = pu(ps(p, " layer="), id.layer);
    p = pu(ps(p, " b19="), id.broken);
    return ice_vec(ps(p, " pos="), (const void *)(body + 0x1a0));
}

static void ice_life_endpoint(uintptr_t plant, uintptr_t body, uintptr_t ci, int callback);
static void ice_endpoints(uintptr_t instance, uintptr_t key, int callback)
{
    if (!ptr_ok(instance)) return;
    uintptr_t a = ice_ptr(instance, 0x28), b = ice_ptr(instance, 0x30);
    for (unsigned i = 0; i < 2; i++) {
        uintptr_t body = i ? b : a;
        if (!ptr_ok(body)) continue;
        IceIdentity id = ice_identity(body);
        if (strcmp(id.type, "Ice")) continue;
        ice_life_endpoint(id.plant, body, instance, callback);
        char line[512], *p = ice_head(line, callback ? "[IceBreak] t_ms=" : "[IceOver] t_ms=", body, id);
        p = scene_id(ps(p, " ci="), instance);
        p = scene_id(ps(p, " key="), key);
        p = scene_id(ps(p, " a="), a);
        p = scene_id(ps(p, " b="), b);
        *p = 0;
        log_line(line);
    }
}

#ifdef SR_ENGINE_MODULE
static void ice_contact_impl(uintptr_t truck, unsigned wheel, uintptr_t body, const float *cp, float jf)
{
    if (!ice_enabled() || wheel >= 32 || !ptr_ok(body)) return;
    IceIdentity id = ice_identity(body);
    if (strcmp(id.type, "Ice") || !ice_take(body, id.plant, truck, wheel + 1, id.layer, jf < -10, ice_step())) return;
    char line[512], *p = ice_head(line, "[IceWheel] t_ms=", body, id);
    p = scene_id(ps(p, " truck="), truck);
    p = pu(ps(p, " wheel="), wheel);
    p = ice_vec(ps(p, " cp="), cp);
    p = pf2(ps(p, " jf="), jf);
    p = ice_vec(ps(p, " v="), (const void *)(body + 0x230));
    p = ice_vec(ps(p, " w="), (const void *)(body + 0x240));
    *p = 0;
    log_line(line);
}
static void ice_contact(uintptr_t truck, unsigned wheel, uintptr_t body, const float *cp, float jf)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    ice_contact_impl(truck, wheel, body, cp, jf);
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}
#endif

typedef struct {
    uintptr_t body, action;
    unsigned step, medium, flag, mask, ok, keep;
    float h, g, y, ymin, d;
    IceScale linear, angular;
    float velocity[4][3];
} IceAction;

typedef struct {
    uintptr_t owner;
    IceAction data;
} IceSlot;
static IceSlot ice_slots[1024];

static float ice_depth(const IceAction *s)
{
    float d = s->h - (s->y + s->ymin) * 0.5f;
    return d > 0 ? d : 0;
}

static int ice_pass(const IceAction *s)
{
    return s->flag && s->ok && s->d >= 0.0001f && (s->g >= 0.0001f || s->d >= 0.04f);
}

static unsigned ice_bits(float f)
{
    unsigned bits;
    memcpy(&bits, &f, 4);
    return bits;
}

/* Classify only complete finite snapshots. 0 = already still, 1 = cleared,
 * 2 = nonzero result, 3 = incomplete or invalid. */
static unsigned ice_reset(const IceAction *s, unsigned first)
{
    if (s->mask != 63) return 3;
    unsigned moved = 0, remains = 0;
    for (unsigned i = 0; i < 3; i++) {
        float a = s->velocity[first][i], b = s->velocity[first + 1][i];
        if (!isfinite(a) || !isfinite(b)) return 3;
        moved |= a != 0;
        remains |= b != 0;
    }
    return remains ? 2 : moved;
}

/* No formatting in the original medium critical section. */
static void ice_report(const IceAction *s, uintptr_t body)
{
    IceIdentity id = ice_identity(body);
    if (strcmp(id.type, "Ice")) return;
    unsigned mismatch = 0;
    if (s->keep || s->angular.xz) {
        mismatch = s->mask != 63;
        for (unsigned i = 0; i < 3; ++i) {
            float k = i == 1 ? s->linear.y : s->linear.xz;
            float w = i == 1 ? s->angular.y : s->angular.xz;
            mismatch |= s->velocity[1][i] != (k ? s->velocity[0][i] * k : 0);
            mismatch |= s->velocity[3][i] != (w ? s->velocity[2][i] * w : 0);
        }
    }
    if (mismatch) InterlockedIncrement(&ice_mismatch);
    unsigned state = id.layer | (s->keep << 5) | (mismatch << 6) | (s->mask << 7) | (s->ok << 13);
    unsigned strong = fabsf(s->velocity[0][0]) >= 0.1f || fabsf(s->velocity[0][2]) >= 0.1f;
    if (!ice_take(body, id.plant, 0, 0, state, strong, ice_step())) return;
    char line[704], *p = ice_head(line, "[IceAction] t_ms=", body, id);
    p = scene_id(ps(p, " act="), s->action);
    p = pu(ps(p, " start="), s->step);
    p = pu(ps(p, " med="), s->medium);
    p = pu(ps(p, " f="), s->flag);
    p = pu(ps(p, " mask="), s->mask);
    p = pu(ps(p, " ok="), s->ok);
    p = pu(ps(p, " pass="), ice_pass(s));
    p = pu(ps(p, " xz="), s->keep);
    if (s->keep) p = px(ps(p, " scale="), ice_bits(s->linear.xz), 8);
    if (s->ok) {
        p = px(ps(p, " h="), ice_bits(s->h), 8);
        p = px(ps(p, " g="), ice_bits(s->g), 8);
        p = px(ps(p, " d="), ice_bits(s->d), 8);
    }
    if (s->mask & 0x3c) {
        p = pu(ps(p, " rv="), ice_reset(s, 0));
        p = pu(ps(p, " rw="), ice_reset(s, 2));
        p = ice_vec(ps(p, " v0="), s->velocity[0]);
        p = ice_vec(ps(p, " v1="), s->velocity[1]);
        p = ice_vec(ps(p, " w0="), s->velocity[2]);
        p = ice_vec(ps(p, " w1="), s->velocity[3]);
        p = ice_vec(ps(p, " endV="), (const void *)(body + 0x230));
    }
    *p = 0;
    InterlockedIncrement(&ice_lines);
    log_line(line);
}

static IceSlot *ice_slot(uintptr_t frame)
{
    return &ice_slots[((frame >> 4) ^ (frame >> 14) ^ (frame >> 24)) & 1023];
}

static void ice_phase(unsigned phase, uintptr_t body, uintptr_t frame, uintptr_t value, IceScale scale)
{
    if (phase == 7) {
        if (ice_enabled()) ice_endpoints(value, 0, 1);
        return;
    }
    IceSlot *slot = ice_slot(frame);
    IceAction *s = &slot->data;
    if (!phase) {
        if (!ice_enabled() || !ptr_ok(body)) return;
        InterlockedIncrement(&ice_actions);
        uintptr_t empty = 0;
        if (!__atomic_compare_exchange_n(&slot->owner, &empty, frame, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
            InterlockedIncrement(&ice_lost);
            return;
        }
        uintptr_t medium = ice_ptr(value, 0x38);
        *s = (IceAction){ .body = body,
                          .action = value,
                          .step = ice_step(),
                          .mask = 1,
                          .medium = ptr_ok(medium) ? *(const unsigned *)(medium + 0x3c) : 0,
                          .flag = *(const unsigned char *)(value + 0x48) };
        return;
    }
    if (__atomic_load_n(&slot->owner, __ATOMIC_ACQUIRE) != frame) return;
    if (phase == 6) {
        if (s->body != body || s->step != ice_step() || s->mask != (s->flag ? (ice_pass(s) ? 63u : 3u) : 1u))
            InterlockedIncrement(&ice_lost);
        if (s->body == body && ice_enabled()) ice_report(s, body);
        __atomic_store_n(&slot->owner, 0, __ATOMIC_RELEASE);
        return;
    }
    if (s->body != body || phase > 5) return;
    s->mask |= 1u << phase;
    if (phase == 1) {
        s->ok = (value & 255) != 0;
        if (s->ok) {
            s->h = *(const float *)(frame + 0xe0);
            s->g = *(const float *)(frame + 0xd0);
            unsigned y = (unsigned)(value >> 32);
            memcpy(&s->y, &y, 4);
            s->ymin = *(const float *)(frame + 0x54);
            s->d = ice_depth(s);
        }
    } else {
        if (phase == 2) {
            s->keep = scale.xz > 0;
            s->linear = scale;
            unsigned bits = (unsigned)value;
            memcpy(&s->d, &bits, 4);
        }
        if (phase == 4) s->angular = scale;
        memcpy(s->velocity[phase - 2], (const void *)(body + (phase < 4 ? 0x230 : 0x240)), 12);
    }
}

/* Win64 RAX carries the XZ factor in the low word pair and Y in the high pair. */
static int ice_active_velocity(uintptr_t body, float *out);
static uint64_t ice_hook(unsigned phase, uintptr_t body, uintptr_t frame, uintptr_t value)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    int custom = phase == 8;
    if (custom) phase = 2;
    IceScale keep = { 0 };
    if (phase == 2 || phase == 4) keep = ice_motion_scale(body, (unsigned)(value >> 32), phase == 4);
    if (phase == 2 && keep.xz) InterlockedIncrement(&ice_kept);
    if (ice_solo && !ice50_armed) ice_phase(phase, body, frame, value, keep);
    if (custom && (unsigned)(value >> 32) == 104 && ice_active_velocity(body, (float *)(frame - 16))) {
        __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
        return 0xffffffffu;
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return ((uint64_t)ice_bits(keep.y) << 32) | ice_bits(keep.xz);
}
#endif
