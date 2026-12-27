/* Single-player ICE-56. ice_life_lock owns these generation-bound tokens.
 * Only live callback arguments are dereferenced. */
static int ice_crush, ice_push, ice_sink, ice_wide;
typedef struct {
    uintptr_t body, plant, ci, truck, world;
    unsigned gen, step, layer, ticks, part, fired, writes, last, mode, hz;
    float dx, dz, x, y, z, vx, vy, vz;
} IceActive;
static IceActive ice_active_slots[8192];
static uintptr_t ice_action_truck, ice_action_world;

static int ice_active_on(void)
{
    return (ice_crush || ice_push || ice_sink) && ice_life_on() && ice_diag_on(2) && !g_ice_bearing &&
           !g_ice_refreeze && !g_ice_keep_horizontal && g_on[G_BREAKABLE];
}

static IceActive *ice_action_slot(uintptr_t body)
{
    return &ice_active_slots[ice_hash(body) & 8191];
}

/* Caller owns life lock. A hash collision drops the older candidate. */
static void ice_active_create(IceLifeKey key)
{
    if (!(ice_crush || ice_push || ice_sink) || !key.body) return;
    *ice_action_slot(key.body) = (IceActive){ .body = key.body, .plant = key.plant, .ci = key.ci, .gen = key.gen };
}

static void ice_action_log(IceActive s, const char *event, unsigned step)
{
    char line[256], *p = pu(ps(line, "[IceActive] step="), step);
    p = ps(ps(p, " event="), event);
    p = scene_id(ps(p, " body="), s.body);
    p = pu(ps(p, " gen="), s.gen);
    p = pu(ps(p, " part="), s.part);
    p = pu(ps(p, " ticks="), s.ticks);
    p = pu(ps(p, " writes="), s.writes);
    *p = 0;
    log_line(line);
}

/* Wide mode uses geometry only. A full or partial contact list does not
 * invalidate the independently collected wheel positions. Life lock held. */
typedef struct {
    unsigned count, step, hz;
    float centers[32][2], y[32], x, z, fx, fz;
} IceWidePose;
static IceWidePose ice_wide_pose;

static int ice_wide_target(IceActive *s, uintptr_t body, uintptr_t plant, uintptr_t world, unsigned step,
                           unsigned layer, const float *pos)
{
    const IceWidePose *p = &ice_wide_pose;
    if (!world || world != ice_action_world || !ice_action_truck || step - p->step > 2 || !s->gen || s->body != body ||
        s->plant != plant || !p->hz || p->count > 32)
        return 0;
    float best = layer == 5 ? 49.f : 16.f;
    unsigned wheel = 32;
    for (unsigned i = 0; i < p->count; i++) {
        float dx = pos[0] - p->centers[i][0], dz = pos[2] - p->centers[i][1];
        float d = dx * dx + dz * dz;
        if (d <= best && fabsf(pos[1] - p->y[i]) <= 2.5f) {
            wheel = i;
            best = d;
        }
    }
    if (wheel == 32) return 0;
    float side = (pos[0] - p->x) * p->fz - (pos[2] - p->z) * p->fx;
    if (!isfinite(side)) return 0;
    float sign = side < 0 ? -1.f : 1.f;
    if (s->writes) {
        if (s->truck != ice_action_truck || s->world != world || s->hz != p->hz || step - s->last > 2 ||
            sign * (s->dx * p->fz - s->dz * p->fx) < .5f)
            return 0;
    } else {
        s->dx = sign * p->fz;
        s->dz = -sign * p->fx;
    }
    s->truck = ice_action_truck;
    s->world = world;
    s->hz = p->hz;
    s->part = wheel;
    s->step = step;
    s->layer = layer;
    return 1;
}

static void ice_active_publish(const SrIceFrame *f)
{
    unsigned step = ice_step(), hz = 60 * active_substeps();
    const volatile RuntimeState *rt = (const volatile RuntimeState *)g_phys_step_ptr;
    uintptr_t world = rt ? __atomic_load_n(&rt->world_ptr, __ATOMIC_ACQUIRE) : 0;
    if (ice_wide) {
        IceWidePose next = { .step = step, .hz = hz, .x = f->x, .z = f->z, .fx = f->fx, .fz = f->fz };
        if (ptr_ok(f->truck) && ptr_ok(f->chassis) && f->center_count && f->center_count <= 32 &&
            fabsf(f->fx * f->fx + f->fz * f->fz - 1.f) < .01f) {
            next.count = f->center_count;
            memcpy(next.centers, f->centers, sizeof next.centers);
            memcpy(next.y, f->wheel_y, sizeof next.y);
        }
        spin_lock_acquire(&ice_life_lock);
        ice_action_world = world;
        ice_action_truck = f->truck;
        ice_wide_pose = next;
        spin_lock_release(&ice_life_lock);
        return;
    }
    if (f->active != 1 || f->invalid || !f->center_count || f->center_count > 32 || f->used > 64 || !ptr_ok(f->truck) ||
        !ptr_ok(f->chassis) || !(fabsf(f->speed) <= 2.f) || !hz)
        world = 0;
    spin_lock_acquire(&ice_life_lock);
    ice_action_world = world;
    ice_action_truck = f->truck;
    spin_lock_release(&ice_life_lock);
    if (!world) return;
    for (unsigned i = 0; i < f->used; i++) {
        uintptr_t body = f->pressure[i].body;
        unsigned layer = f->pressure[i].layer, part = f->pressure[i].part;
        const float *cp = f->pressure[i].point;
        float side = (cp[0] - f->x) * f->fz - (cp[2] - f->z) * f->fx;
        if (!(fabsf(side) < 6 && isfinite(cp[1]))) continue;
        if (layer == 6) {
            float best = 1e6f, height = 0;
            for (unsigned k = 0; k < f->center_count; k++) {
                float x = cp[0] - f->centers[k][0], z = cp[2] - f->centers[k][1];
                float d = x * x + z * z;
                if (d < best) {
                    best = d;
                    height = cp[1] - f->wheel_y[k];
                }
            }
            /* Leave low tread supports alone. */
            if (!(best < 16 && height > -.55f && height < 1.5f)) continue;
        }
        spin_lock_acquire(&ice_life_lock);
        IceActive *s = ice_action_slot(body);
        IceActive sample = { 0 };
        if (s->gen && s->body == body) {
            int same = s->truck == f->truck && s->world == world && s->layer == layer && s->hz == hz;
            if (s->writes && (!same || step - s->step > 1)) {
                /* A later return from the other side cannot reuse an old direction. */
                s->gen = 0;
                spin_lock_release(&ice_life_lock);
                continue;
            }
            if (!same || step - s->step > 1) {
                s->ticks = 0;
                if (!s->writes) {
                    float sign = side < 0 ? -1.f : 1.f;
                    s->dx = sign * f->fz;
                    s->dz = -sign * f->fx;
                }
            }
            if (!s->ticks || step != s->step) ++s->ticks;
            s->truck = f->truck;
            s->world = world;
            s->layer = layer;
            s->part = part;
            s->step = step;
            s->hz = hz;
            if (s->ticks == hz / 10) sample = *s;
        }
        spin_lock_release(&ice_life_lock);
        if (sample.gen) ice_action_log(sample, layer == 5 ? "pressure" : "high", step);
    }
}

static int ice_action_match(const IceActive *s, uintptr_t body, uintptr_t plant, uintptr_t world, unsigned layer,
                            unsigned step)
{
    return s->gen && s->body == body && s->plant == plant && s->world == world && world && world == ice_action_world &&
           s->truck == ice_action_truck && s->layer == layer && s->hz && step - s->step <= 1;
}

static int ice_active_break(uintptr_t key, uintptr_t ci, unsigned step, unsigned hz)
{
    if (!ice_active_on() || !ptr_ok(ci) || ice_ptr(ci, 24) != key) return 0;
    uintptr_t a = ice_ptr(ci, 40), b = ice_ptr(ci, 48);
    if (!ptr_ok(a) || !ptr_ok(b)) return 0;
    uintptr_t body = (*(const unsigned *)(a + 76) & 31) == 5 ? a : b;
    if ((*(const unsigned *)(body + 76) & 31) != 5 || !ice_life_fixed(body, ci)) return 0;
    IceIdentity id = ice_identity(body);
    if (id.broken || strcmp(id.type, "Ice")) return 0;
    uintptr_t world = ice_ptr(body, 16);
    spin_lock_acquire(&ice_life_lock);
    IceActive *s = ice_action_slot(body);
    IceActive hit = { 0 };
    int ready = ice_wide ? ice_wide_target(s, body, id.plant, world, step, 5, (const float *)(body + 0x1a0))
                         : ice_action_match(s, body, id.plant, world, 5, step) && s->ticks >= hz / 2;
    if (ready && (s->ci == ci || (ice_wide && !s->ci)) && s->hz == hz && !s->fired) {
        s->fired = 1;
        hit = *s;
    }
    spin_lock_release(&ice_life_lock);
    if (hit.gen) ice_action_log(hit, "crush", step);
    return hit.gen != 0;
}

/* Request an absolute velocity in place of the native zero. No additive
 * impulse, no second charge on duplicate actions, no angular override. */
static int ice_action_plan(IceActive *s, unsigned step, const float *pos, float *out)
{
    if (s->writes && s->last == step) {
        out[0] = s->vx;
        out[1] = s->vy;
        out[2] = s->vz;
        return 1;
    }
    if ((!ice_wide && s->ticks < s->hz / 10) || s->writes >= s->hz || !isfinite(pos[0]) || !isfinite(pos[1]) ||
        !isfinite(pos[2]))
        return 0;
    if (!s->writes) {
        s->x = pos[0];
        s->y = pos[1];
        s->z = pos[2];
    }
    float x = pos[0] - s->x, z = pos[2] - s->z;
    if (!(x * x + z * z < (ice_wide ? 9.f : .81f) && fabsf(pos[1] - s->y) < (ice_wide ? 1.2f : .45f))) return 0;
    float progress = x * s->dx + z * s->dz;
    int stuck = ice_push ? s->writes >= s->hz / 3 && progress < .12f : s->ticks >= s->hz / 2;
    if (ice_wide) stuck = !ice_push || (s->writes >= s->hz / 8 && progress < .18f);
    if (ice_sink && (stuck || s->mode == 2)) {
        s->mode = 2;
        s->vx = s->vz = 0;
        s->vy = ice_wide ? -1.8f : -.55f;
    } else if (ice_push && progress < (ice_wide ? 2.8f : .75f)) {
        s->mode = 1;
        float speed = ice_wide ? 3.f : .85f;
        s->vx = speed * s->dx;
        s->vz = speed * s->dz;
        s->vy = 0;
    } else
        return 0;
    ++s->writes;
    s->last = step;
    out[0] = s->vx;
    out[1] = s->vy;
    out[2] = s->vz;
    return 1;
}

static int ice_active_velocity(uintptr_t body, float *out)
{
    if (!(ice_push || ice_sink) || !ice_active_on() || !ptr_ok(body)) return 0;
    IceIdentity id = ice_identity(body);
    if (id.layer != 6 || id.broken != 1 || strcmp(id.type, "Ice")) return 0;
    unsigned step = ice_step();
    uintptr_t world = ice_ptr(body, 16);
    spin_lock_acquire(&ice_life_lock);
    IceActive *s = ice_action_slot(body);
    unsigned before = s->mode;
    int ready = ice_wide ? ice_wide_target(s, body, id.plant, world, step, 6, (const float *)(body + 0x1a0))
                         : ice_action_match(s, body, id.plant, world, 6, step);
    int ok = ready && ice_action_plan(s, step, (const float *)(body + 0x1a0), out);
    IceActive hit = *s;
    spin_lock_release(&ice_life_lock);
    if (ok && before != hit.mode) ice_action_log(hit, hit.mode == 1 ? "push" : "sink", step);
    return ok;
}
