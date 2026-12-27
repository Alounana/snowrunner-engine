/* Local single-player experiment. Only geometry crosses the callback boundary. */
static int ice_edge_armed;
typedef struct {
    uintptr_t world;
    unsigned step, count;
    float centers[32][2];
} IceEdgeFrame;
static IceEdgeFrame ice_edge_frame;
static volatile LONG ice_edge_lock;

static void ice_edge_publish(const SrIceFrame *frame)
{
    const volatile RuntimeState *rt = (const volatile RuntimeState *)g_phys_step_ptr;
    IceEdgeFrame next = { 0 };
    if (rt && ice_local() && !g_ice_bearing && ptr_ok(frame->truck) && ptr_ok(frame->chassis) && frame->center_count &&
        frame->center_count <= 32) {
        next.world = __atomic_load_n(&rt->world_ptr, __ATOMIC_ACQUIRE);
        next.step = ice_step();
        next.count = frame->center_count;
        memcpy(next.centers, frame->centers, next.count * sizeof(next.centers[0]));
    }
    spin_lock_acquire(&ice_edge_lock);
    ice_edge_frame = next;
    spin_lock_release(&ice_edge_lock);
}

static int ice_edge_nearest(const IceEdgeFrame *f, uintptr_t world, unsigned step, float x, float z)
{
    if (!world || f->world != world || step - f->step > 2 || f->count > 32) return -1;
    int result = -1;
    float best = 3.0f * 3.0f;
    for (unsigned i = 0; i < f->count; i++) {
        float dx = x - f->centers[i][0], dz = z - f->centers[i][1];
        float d2 = dx * dx + dz * dz;
        if (d2 <= best) {
            best = d2;
            result = (int)i;
        }
    }
    return result;
}

static int ice_edge_wheel(uintptr_t key, uintptr_t ci, unsigned step, float *distance)
{
    if (!ice_local() || g_ice_bearing || !ptr_ok(ci) || ice_ptr(ci, 24) != key) return -1;
    uintptr_t a = ice_ptr(ci, 40), b = ice_ptr(ci, 48);
    if (!ptr_ok(a) || !ptr_ok(b)) return -1;
    uintptr_t body = (*(const unsigned *)(a + 76) & 31) == 5 ? a : b;
    if ((*(const unsigned *)(body + 76) & 31) != 5 || !ice_life_fixed(body, ci)) return -1;
    IceIdentity id = ice_identity(body);
    if (id.broken || strcmp(id.type, "Ice")) return -1;
    spin_lock_acquire(&ice_edge_lock);
    IceEdgeFrame f = ice_edge_frame;
    spin_lock_release(&ice_edge_lock);
    const float *pos = (const float *)(body + 0x1a0);
    int wheel = ice_edge_nearest(&f, ice_ptr(body, 16), step, pos[0], pos[2]);
    if (wheel >= 0 && distance) {
        float dx = pos[0] - f.centers[wheel][0], dz = pos[2] - f.centers[wheel][1];
        *distance = dx * dx + dz * dz;
    }
    return wheel;
}

static void ice_edge_sample(uintptr_t ci, unsigned step, int wheel, float sum, float base, float threshold, float d2)
{
    char line[256], *p = pu(ps(line, "[IceEdgeHit] step="), step);
    p = scene_id(ps(p, " ci="), ci);
    p = pu(ps(p, " wheel="), (unsigned)wheel);
    p = pf2(ps(p, " xz_m="), sqrtf(d2));
    p = pf2(ps(p, " sum="), sum);
    p = pf2(ps(p, " base="), base);
    p = pf2(ps(p, " threshold="), threshold);
    p = pu(ps(p, " early="), sum <= base);
    *p = 0;
    log_line(line);
}
