#ifndef SR_ICE_NEAR_H
#define SR_ICE_NEAR_H

/* D52350 publishes original XZ coordinates for the next C13250 pass.
 * No record, model or block pointer survives the callback. Protected by
 * ice_bridge.lock. Discard the batch on player/world discontinuities. */
typedef struct {
    float x, z;
} IceNearPoint;
static struct {
    unsigned generation, count, step;
    IceNearPoint points[1024];
} ice_near;

static float ice_near_radius(IcePose pose)
{
    float reach = fmaxf(pose.front, -pose.rear);
    return g_ice_near_guard && reach <= 30 ? fminf(42, 30 + reach) : 12 + reach;
}

static int ice_near_valid(IcePose pose)
{
    const volatile RuntimeState *rt = (const volatile RuntimeState *)g_phys_step_ptr;
    float radius = ice_near_radius(pose);
    return rt && pose.world && pose.truck && pose.world == __atomic_load_n(&rt->world_ptr, __ATOMIC_ACQUIRE) &&
           ice_step() - pose.step <= 2 && pose.front - pose.rear > .5f && radius >= 12 && radius <= 42;
}

static int ice_near_inside(IcePose pose, IceNearPoint pt)
{
    float dx = pt.x - pose.x, dz = pt.z - pose.z, r = ice_near_radius(pose);
    return dx * dx + dz * dz <= r * r;
}

static void ice_near_note(uintptr_t record)
{
    IceNearPoint pt = { *(const float *)(record + 24), *(const float *)(record + 32) };
    spin_lock_acquire(&ice_bridge.lock);
    IcePose pose = ice_bridge.pose;
    if (ice_near_valid(pose) && ice_near_inside(pose, pt)) {
        if (ice_near.generation != ice_bridge.generation || pose.step - ice_near.step > 120) ice_near.count = 0;
        ice_near.generation = ice_bridge.generation;
        ice_near.step = pose.step;
        if (ice_near.count < sizeof ice_near.points / sizeof ice_near.points[0]) ice_near.points[ice_near.count++] = pt;
    }
    spin_lock_release(&ice_bridge.lock);
}

/* Output only. C133B9 has no initialized rectangle for the player. */
static int ice_near_hook(float *box, uintptr_t truck)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    unsigned extended = 0;
    spin_lock_acquire(&ice_bridge.lock);
    IcePose pose = ice_bridge.pose;
    if (!ice_local() || !g_ice_refreeze || !g_ice_near_guard || !ice_near_valid(pose) ||
        ice_near.generation != ice_bridge.generation || pose.step - ice_near.step > 120)
        ice_near.count = 0;
    if (ice_near.count && truck == pose.truck) {
        for (unsigned i = 0; i < ice_near.count; ++i) {
            IceNearPoint pt = ice_near.points[i];
            if (!ice_near_inside(pose, pt)) continue;
            box[0] = extended ? fminf(box[0], pt.x - .5f) : pt.x - .5f;
            box[1] = extended ? fminf(box[1], pt.z - .5f) : pt.z - .5f;
            box[2] = extended ? fmaxf(box[2], pt.x + .5f) : pt.x + .5f;
            box[3] = extended ? fmaxf(box[3], pt.z + .5f) : pt.z + .5f;
            ++extended;
        }
        ice_near.count = 0;
    }
    spin_lock_release(&ice_bridge.lock);
    if (extended && ice_diag_on(1) && ice_enabled()) {
        char line[224], *p = pu(ps(line, "[IceNear] step="), pose.step);
        p = pu(ps(p, " points="), extended);
        p = pf2(ps(p, " minX="), box[0]);
        p = pf2(ps(p, " minZ="), box[1]);
        p = pf2(ps(p, " maxX="), box[2]);
        p = pf2(ps(p, " maxZ="), box[3]);
        *p = 0;
        log_line(line);
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return extended != 0;
}
#endif
