/* Hold only native idle retirement. No saved game pointers are dereferenced. */
static int ice_hold_armed;
typedef struct {
    uintptr_t world, truck, chassis;
    unsigned step;
    float x, z;
} IceHoldPose;
static IceHoldPose ice_hold_pose;
static volatile LONG ice_hold_lock;

/* ride_ice_sample validates the player and all wheel coordinates before
 * publication. Partial contact data does not invalidate geometry. */
static void ice_hold_publish(const SrIceFrame *f)
{
    const volatile RuntimeState *rt = (const volatile RuntimeState *)g_phys_step_ptr;
    IceHoldPose next = { 0 };
    if (rt && ice_local() && !g_ice_refreeze && ptr_ok(f->truck) && ptr_ok(f->chassis) && isfinite(f->x) &&
        isfinite(f->z) && f->front - f->rear > .5f && f->front < 30 && f->rear > -30 && f->front >= 0 && f->rear <= 0) {
        next = (IceHoldPose){
            __atomic_load_n(&rt->world_ptr, __ATOMIC_ACQUIRE), f->truck, f->chassis, ice_step(), f->x, f->z
        };
    }
    spin_lock_acquire(&ice_hold_lock);
    ice_hold_pose = next;
    spin_lock_release(&ice_hold_lock);
}

static int ice_hold_idle(uintptr_t plant, uintptr_t manager, uintptr_t record)
{
    const volatile RuntimeState *rt = (const volatile RuntimeState *)g_phys_step_ptr;
    if (!ice_hold_armed || !rt || !ice_local() || g_ice_refreeze || !ptr_ok(plant) || ice_ptr(plant, 16) != manager ||
        !ice_manager(manager) || !ptr_ok(record))
        return 0;
    const unsigned char *flags = (const unsigned char *)manager, *state = (const unsigned char *)plant;
    if (state[25] != 1 || state[26] || flags[64] || flags[65] || flags[66] || flags[67] || flags[71] || flags[72] ||
        !(*(const unsigned char *)(record + 2) & 8) || !ice_record(ice_ptr(manager, 328), record, manager))
        return 0;
    spin_lock_acquire(&ice_hold_lock);
    IceHoldPose p = ice_hold_pose;
    spin_lock_release(&ice_hold_lock);
    if (!p.world || p.world != __atomic_load_n(&rt->world_ptr, __ATOMIC_ACQUIRE) || ice_step() - p.step > 2) return 0;
    float dx = p.x - *(const float *)(record + 24), dz = p.z - *(const float *)(record + 32);
    return dx * dx + dz * dz <= 256.0f;
}
