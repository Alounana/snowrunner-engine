#ifndef SR_ICE_DIAGNOSTIC_H
#define SR_ICE_DIAGNOSTIC_H

/* Only copy current native objects. The generation counts continuity of
 * the vehicle pose stream, not map loads or model incarnations. */
static volatile LONG ice_view_seq;
static char *ice_probe_head(char *p, const char *tag, unsigned step, unsigned generation)
{
    p = pu(ps(p, tag), step);
    p = pu(ps(p, " gen="), generation);
    p = pu(ps(p, " view="), (unsigned)ice_view_seq);
    return hz_pu64(ps(p, " ms="), GetTickCount64());
}

static char *ice_projection(char *p, IcePose pose, unsigned step, float x, float z)
{
    p = scene_id(ps(p, " world="), pose.world);
    p = pu(ps(p, " lag="), step - pose.step);
    float dx = x - pose.x, dz = z - pose.z;
    float along = dx * pose.fx + dz * pose.fz;
    float side = dx * pose.fz - dz * pose.fx;
    if (!pose.world || step - pose.step > 2 || !(pose.front - pose.rear > .5f) ||
        !(fabsf(along) < 1e5f && fabsf(side) < 1e5f))
        return p;
    p = pf2(ps(p, " along="), along);
    p = pf2(ps(p, " side="), side);
    p = pf2(ps(p, " rearGap="), pose.rear - along);
    p = pf2(ps(p, " frontGap="), along - pose.front);
    return pf2(ps(p, " width="), pose.width);
}

/* DED4D0 links one body to one model node. DC7470 writes its four rows
 * at +80. Compare only copied data. Tokens are never dereferenced later. */
typedef struct {
    uintptr_t record, plant, body;
    float rows[16], pos[3];
    unsigned mask, special, updates;
} IceModelSample;

static int ice_model_changed(const IceModelSample *a, const IceModelSample *b)
{
    if (a->mask != b->mask || a->special != b->special) return 1;
    for (unsigned i = 0; i < 3; i++) {
        if (fabsf(a->pos[i] - b->pos[i]) > .02f) return 1;
        for (unsigned j = i; j < 16; j += 4)
            if (fabsf(a->rows[j] - b->rows[j]) > .02f) return 1;
    }
    return 0;
}

static int ice_model_update(IceModelSample *last, IceModelSample *now, int start)
{
    if (!start) {
        if (last->plant != now->plant || last->body != now->body || last->record != now->record || last->updates >= 5 ||
            (last->updates && !ice_model_changed(last, now)))
            return 0;
        now->updates = last->updates + 1;
    }
    *last = *now;
    return 1;
}

static char *ice_model_sample(char *line, uintptr_t record, uintptr_t plant, uintptr_t body)
{
    static IceModelSample recent[1024];
    static LONG lock;
    uintptr_t model = ice_ptr(plant, 0);
    if (!ptr_ok(model)) return line;
    uintptr_t links = ice_ptr(model, 608), bodies = ice_ptr(model, 584);
    if (!ptr_ok(links) || ice_ptr(model, 616) - links != 32 || !ptr_ok(bodies) || ice_ptr(model, 592) - bodies != 8)
        return line;
    uintptr_t node = ice_ptr(links, 0), actual = ice_ptr(links, 8);
    if (!ptr_ok(node) || !ptr_ok(actual) || actual != ice_ptr(bodies, 0) || (body && actual != body) ||
        ice_ptr(node, 208) != model)
        return line;
    IceModelSample now = { .record = record, .plant = plant, .body = actual };
    memcpy(now.rows, (const void *)(node + 80), sizeof now.rows);
    memcpy(now.pos, (const void *)(actual + 0x1a0), sizeof now.pos);
    uintptr_t mask = ice_ptr(model, 408), asset = ice_ptr(model, 96);
    if (!ptr_ok(asset) || !ptr_ok(mask) || !ptr_ok(ice_ptr(asset, 144)) || ice_ptr(asset, 152) <= ice_ptr(asset, 144))
        return line;
    memcpy(&now.mask, (const void *)mask, 4);
    memcpy(&now.special, (const void *)(model + 400), 4);
    spin_lock_acquire(&lock);
    int emit = ice_model_update(&recent[ice_hash(plant) & 1023], &now, line != NULL);
    spin_lock_release(&lock);
    if (!emit) return line;
    char buf[512], *p = line;
    if (!line) {
        p = pu(ps(buf, "[IceModel] step="), ice_step());
        p = pu(ps(p, " view="), (unsigned)ice_view_seq);
        p = pu(ps(p, " sample="), now.updates);
        p = scene_id(ps(p, " record="), record);
        p = scene_id(ps(p, " plant="), plant);
        p = scene_id(ps(p, " body="), actual);
        p = ice_vec(ps(p, " pos="), now.pos);
    }
    if (line) {
        uintptr_t brand = ice_ptr(model, 256);
        if (ptr_ok(brand)) p = pu(ps(p, " deformBrand="), *(const unsigned char *)(brand + 412));
        p = pu(ps(p, " deformModel="), (*(const unsigned *)(model + 228) >> 17) & 1);
    }
    p = ice_vec(ps(p, " nodePos="), now.rows + 12);
    p = ice_vec(ps(p, " nodeX="), now.rows);
    p = ice_vec(ps(p, " nodeY="), now.rows + 4);
    p = ice_vec(ps(p, " nodeZ="), now.rows + 8);
    p = px(ps(p, " mask0="), now.mask, 8);
    p = px(ps(p, " special="), now.special, 8);
    p = pu(ps(p, " sync="), *(const unsigned char *)(links + 28));
    if (line) return p;
    *p = 0;
    log_line(buf);
    return NULL;
}

static void ice_exit_sample(uintptr_t plant, uintptr_t manager, uintptr_t record, unsigned phase, uintptr_t slot)
{
    if (!ice_manager(manager) || !ptr_ok(record) || !ptr_ok(plant) || ice_ptr(plant, 16) != manager) return;
    unsigned step = ice_step();
    spin_lock_acquire(&ice_bridge.lock);
    IcePose pose = ice_bridge.pose;
    unsigned generation = ice_bridge.generation;
    spin_lock_release(&ice_bridge.lock);
    /* Repeated empty checks for nearby fragments are not exits. */
    char line[640], *p = ice_probe_head(line, "[IceExitCheck] step=", step, generation);
    p = pu(ps(p, " phase="), phase);
    p = scene_id(ps(p, " terrain="), ice_ptr(manager, 328));
    p = scene_id(ps(p, " record="), record);
    p = scene_id(ps(p, " plant="), plant);
    p = pu(ps(p, " broken="), *(const unsigned char *)(plant + 25));
    if (slot) p = pu(ps(p, " refs="), *(const unsigned *)(slot + 96));
    p = ice_vec(ps(p, " map="), (const void *)(record + 24));
    uintptr_t model = ice_ptr(plant, 0);
    if (ptr_ok(model)) {
        uintptr_t bodies = ice_ptr(model, 584);
        if (ptr_ok(bodies) && ice_ptr(model, 592) - bodies == 8) {
            uintptr_t body = ice_ptr(bodies, 0);
            if (ptr_ok(body)) {
                p = scene_id(ps(p, " body="), body);
                p = ice_vec(ps(p, " pos="), (const void *)(body + 0x1a0));
            }
        }
    }
    p = ice_projection(p, pose, step, *(const float *)(record + 24), *(const float *)(record + 32));
    *p = 0;
    log_line(line);
}

static const char *ice_reason(int result, int active, int started, int fresh, uintptr_t owner, uintptr_t ci,
                              IceFoot foot, uintptr_t body, IcePose pose, unsigned step)
{
    if (result != ICE_UNKNOWN) return active ? "continued" : "started";
    if (active || started) {
        if (!pose.world || step - pose.step > 2 || !isfinite(pose.speed) || !isfinite(pose.x) || !isfinite(pose.z) ||
            !(pose.front - pose.rear > .5f))
            return "pose";
        return "outside";
    }
    if (!fresh) return foot.body != body ? "footBody" : "footPlantOrAge";
    if (owner && owner != ci) return "occupied";
    return owner ? "identity" : "inactive";
}

static void ice_decision_sample(uintptr_t ci, uintptr_t body, unsigned step, uintptr_t owner, unsigned last,
                                unsigned priorGen, unsigned generation, int active, int started, int fresh,
                                IceFoot foot, IcePose pose, float x, float z, int result, float j, float threshold)
{
    char line[640], *p = ice_probe_head(line, "[IceDecision] step=", step, generation);
    p = scene_id(ps(p, " ci="), ci);
    p = scene_id(ps(p, " body="), body);
    p = pu(ps(p, " slot="), ice_hash(ci) & 2047);
    p = scene_id(ps(p, " owner="), owner);
    p = pu(ps(p, " last="), last);
    p = pu(ps(p, " priorGen="), priorGen);
    p = ps(ps(p, " reason="), ice_reason(result, active, started, fresh, owner, ci, foot, body, pose, step));
    p = scene_id(ps(p, " footBody="), foot.body);
    p = pu(ps(p, " footStep="), foot.step);
    p = px(ps(p, " j="), ice_bits(j), 8);
    p = px(ps(p, " threshold="), ice_bits(threshold), 8);
    if (active || started || fresh) {
        p = px(ps(p, active || started ? " firstXZ=" : " candidateXZ="), ice_bits(x), 8);
        p = px(p, ice_bits(z), 8);
        p = ice_projection(p, pose, step, x, z);
    }
    *p = 0;
    log_line(line);
}

static inline int ice_probe(uintptr_t wheel, uintptr_t other, const float *cp, unsigned before, unsigned after)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    int enabled = ice_diag_on(2) && ice_local() && ice_enabled();
    if (enabled && wheel && cp) {
        char line[256], *p = pu(ps(line, "[IceCap] step="), ice_step());
        p = scene_id(ps(p, " wheelBody="), wheel);
        p = scene_id(ps(p, " body="), other);
        p = ice_vec(ps(p, " cp="), cp);
        p = pu(ps(p, " input="), before >> 8);
        p = pu(ps(p, " native="), before & 255);
        p = pu(ps(p, " after="), after);
        *p = 0;
        log_line(line);
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return !wheel && before == 56 ? enabled && !ice_wide && ice_active_on() : enabled;
}

static void ice_wheel_sample(const SrIceFrame *frame, IcePose pose, unsigned generation)
{
    char summary[384], *q = ice_probe_head(summary, "[IceInput] step=", pose.step, generation);
    q = scene_id(ps(q, " truck="), pose.truck);
    q = scene_id(ps(q, " world="), pose.world);
    q = ice_vec(ps(q, " fwd="), frame->fwd);
    q = px(ps(q, " throttle="), ice_bits(frame->throttle), 8);
    q = px(ps(q, " brake="), ice_bits(frame->brake), 8);
    q = px(ps(q, " rear="), ice_bits(pose.rear), 8);
    q = px(ps(q, " front="), ice_bits(pose.front), 8);
    if (ice_load_test) {
        q = pu(ps(q, " icePsi="), __atomic_load_n(&ice_load_psi, __ATOMIC_RELAXED));
        q = pu(ps(q, " icePositive="), __atomic_load_n(&ice_load_impulse, __ATOMIC_RELAXED));
        q = pu(ps(q, " iceCountTotal="), __atomic_load_n(&ice_load_total, __ATOMIC_RELAXED));
    }
    *q = 0;
    log_line(summary);
    for (unsigned i = 0; i < frame->wheel_count && i < 32; ++i) {
        const SrIceWheel *w = &frame->wheels[i];
        char line[512], *p = ice_probe_head(line, "[IceDrive] step=", pose.step, generation);
        p = scene_id(ps(p, " truck="), pose.truck);
        p = pu(ps(p, " valid="), pose.world != 0);
        p = px(ps(p, " speed="), ice_bits(pose.speed), 8);
        p = pu(ps(p, " n="), frame->wheel_count);
        p = pu(ps(p, " wheel="), i);
        p = scene_id(ps(p, " wheelBody="), w->body);
        p = pu(ps(p, " ground="), w->grounded);
        p = px(ps(p, " share="), ice_bits(w->share), 8);
        p = px(ps(p, " omega="), ice_bits(w->omega), 8);
        p = px(ps(p, " layers="), w->layers, 8);
        p = px(ps(p, " p119="), w->prop119, 8);
        p = pu(ps(p, " solved="), w->solved);
        p = pu(ps(p, " skipped="), w->skipped);
        p = ps(p, " jfJy=");
        for (unsigned k = 0; k < 7; k++) {
            p = px(p, ice_bits(w->forward[k]), 8);
            p = px(p, ice_bits(w->up[k]), 8);
        }
        *p = 0;
        log_line(line);
    }
}

static void ice_visual_hook(uintptr_t manager, uintptr_t record, uintptr_t plant, unsigned result)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (ice_diag_on(1) && ice_local() && ice_enabled() && ice_manager(manager) && ptr_ok(record)) {
        spin_lock_acquire(&ice_bridge.lock);
        IcePose pose = ice_bridge.pose;
        unsigned gen = ice_bridge.generation;
        spin_lock_release(&ice_bridge.lock);
        unsigned step = ice_step();
        char line[576], *p = ice_probe_head(line, "[IceStatic] step=", step, gen);
        p = scene_id(ps(p, " terrain="), ice_ptr(manager, 328));
        p = scene_id(ps(p, " record="), record);
        if (result == 256)
            p = scene_id(ps(p, " hidePlant="), plant);
        else
            p = pu(ps(p, " showResult="), result);
        p = ice_vec(ps(p, " map="), (const void *)(record + 24));
        p = ps(p, " slots=");
        for (unsigned i = 3; i <= 8; i++)
            p = px(p, *(const unsigned char *)(record + i), 2);
        p = ice_projection(p, pose, step, *(const float *)(record + 24), *(const float *)(record + 32));
        *p = 0;
        log_line(line);
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}

static void ice_block_hook(uintptr_t manager, uintptr_t record, uintptr_t slot, uintptr_t output)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (ice_diag_on(1) && ice_local() && ice_enabled() && ice_manager(manager) && ptr_ok(record) && ptr_ok(slot)) {
        char line[384], *p = pu(ps(line, "[IceBlock] step="), ice_step());
        p = pu(ps(p, " view="), (unsigned)ice_view_seq);
        p = scene_id(ps(p, " terrain="), ice_ptr(manager, 328));
        p = scene_id(ps(p, " record="), record);
        p = scene_id(ps(p, " tree="), output);
        p = scene_id(ps(p, " plant="), ice_ptr(slot, 24));
        p = scene_id(ps(p, " activator="), ice_ptr(slot, 16));
        p = pu(ps(p, " refs="), *(const unsigned *)(slot + 96));
        p = ice_vec(ps(p, " map="), (const void *)(record + 24));
        *p = 0;
        log_line(line);
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}

/* End of A91CB0. This is a scene-update boundary, not Present. */
static void ice_view_hook(uintptr_t view)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (ice_diag_on(1) && ice_local() && ice_enabled() && ptr_ok(view)) {
        unsigned seq = (unsigned)InterlockedIncrement(&ice_view_seq);
        char line[384], *p = pu(ps(line, "[IceView] step="), ice_step());
        p = pu(ps(p, " closed="), seq - 1);
        p = hz_pu64(ps(p, " ms="), GetTickCount64());
        p = ice_vec(ps(p, " invPos="), (const void *)(view + 0xb0));
        p = scene_id(ps(p, " invTag="), ice_ptr(view, 0x80));
        p = ps(p, " axis=");
        for (unsigned i = 0; i < 3; i++)
            p = px(p, *(const unsigned *)(view + 8 + 16 * i), 8);
        *p = 0;
        log_line(line);
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}

/* Main call only. vectors = RBP-70h = original RSP+90h. The wheel
 * projection at +174h is updated earlier, unless action+E4h skips it.
 * Reading the live body here precedes extra angular and solver work. */
static char *ice_axle_fields(char *p, uintptr_t action, uintptr_t wheel, uintptr_t vectors, unsigned command)
{
    uintptr_t body = ice_ptr(wheel, 0x18);
    p = px(ps(p, " x10="), command, 8);
    p = px(ps(p, " input="), *(const unsigned *)(vectors - 0x14), 8);
    p = px(ps(p, " special="), *(const unsigned *)(vectors - 0x40), 8);
    p = px(ps(p, " blend="), *(const unsigned *)(vectors - 0x1c), 8);
    p = px(ps(p, " drive="), *(const unsigned *)(action + 0xb4), 8);
    p = px(ps(p, " share="), *(const unsigned *)(wheel + 0x110), 8);
    p = px(ps(p, " load="), *(const unsigned *)(wheel + 0x128), 8);
    p = px(ps(p, " mud="), *(const unsigned *)(wheel + 0x178), 8);
    p = pu(ps(p, " skip="), *(const unsigned char *)(action + 0xe4));
    p = px(ps(p, " raw="), *(const unsigned *)(wheel + 0x174), 8);
    p = ice_vec(ps(p, " axis="), (const void *)(wheel + 0x154));
    if (ptr_ok(body)) p = ice_vec(ps(p, " after="), (const void *)(body + 0x240));
    return p;
}

/* Wheel and chassis arguments are adjacent locals in the live drive loop.
 * The optional second angular call reuses only the first local. */
static void ice_apply_hook(uintptr_t action, uintptr_t wheel, uintptr_t packed, uintptr_t vectors)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (ice_diag_on(2) && ice_local() && ice_enabled() && ptr_ok(action) && ptr_ok(wheel)) {
        uintptr_t truck = ice_ptr(action, 0x30);
        spin_lock_acquire(&ice_bridge.lock);
        IcePose pose = ice_bridge.pose;
        unsigned gen = ice_bridge.generation;
        spin_lock_release(&ice_bridge.lock);
        if (truck && truck == pose.truck) {
            unsigned index = (unsigned)packed, step = ice_step();
            char line[512], *p = ice_probe_head(line, "[IceApplied] step=", step, gen);
            p = scene_id(ps(p, " truck="), truck);
            p = pu(ps(p, " wheel="), index & 65535);
            p = scene_id(ps(p, " wheelBody="), ice_ptr(wheel, 0x18));
            p = scene_id(ps(p, " chassis="), ice_ptr(wheel, 0x10));
            p = pu(ps(p, " ground="), *(const unsigned char *)(wheel + 0x1a4));
            p = px(ps(p, " gear="), *(const unsigned *)(action + 0x74), 8);
            p = ice_vec(ps(p, index & 65536 ? " extra=" : " angular="), (const void *)vectors);
            if (!(index & 65536)) {
                p = ice_vec(ps(p, " linear="), (const void *)(vectors + 0x60));
                p = ice_vec(ps(p, " point="), (const void *)(vectors + 0xa0));
            }
            *p = 0;
            log_line(line);
            if (!(index & 65536)) {
                p = ice_probe_head(line, "[IceAxle] step=", step, gen);
                p = scene_id(ps(p, " truck="), truck);
                p = pu(ps(p, " wheel="), index);
                p = scene_id(ps(p, " wheelBody="), ice_ptr(wheel, 0x18));
                p = pu(ps(p, " poseStep="), pose.step);
                p = ice_axle_fields(p, action, wheel, vectors, (unsigned)(packed >> 32));
                *p = 0;
                log_line(line);
            }
        }
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}

/* Observe only state transitions and a sparse heartbeat for occupied plants.
 * The sampling table contains numeric identities only. */
static void ice_occ_hook(uintptr_t manager, uintptr_t record, uintptr_t plant, uintptr_t phantom)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (ice_life_on() && ptr_ok(plant) && ptr_ok(phantom) && *(const unsigned char *)(plant + 25))
        ice_life_check(manager, record, plant, phantom, *(const unsigned *)(phantom + 0x118));
    if (ice_diag_on(1) && ice_local() && ice_enabled() && ice_manager(manager) && ptr_ok(record) && ptr_ok(phantom) &&
        ptr_ok(plant)) {
        unsigned n = *(const unsigned *)(phantom + 0x118);
        unsigned broken = *(const unsigned char *)(plant + 25);
        if (ice_take(plant, record, 0, 128, n, broken, ice_step())) {
            char line[256], *p = pu(ps(line, "[IceOccupancy] step="), ice_step());
            p = pu(ps(p, " view="), (unsigned)ice_view_seq);
            p = scene_id(ps(p, " record="), record);
            p = scene_id(ps(p, " plant="), plant);
            p = pu(ps(p, " count="), n);
            p = pu(ps(p, " broken="), broken);
            *p = 0;
            log_line(line);
        }
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}

static void ice_removed_hook(uintptr_t manager, uintptr_t record, uintptr_t block, unsigned result)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (ice_life_on()) ice_life_check(manager, record, 0, block, result);
    if (ice_diag_on(1) && ice_local() && ice_enabled() && ice_manager(manager)) {
        char line[256], *p = pu(ps(line, "[IceBlockResult] step="), ice_step());
        p = pu(ps(p, " view="), (unsigned)ice_view_seq);
        p = scene_id(ps(p, " record="), record);
        p = scene_id(ps(p, " block="), block);
        p = pu(ps(p, " result="), result);
        *p = 0;
        log_line(line);
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}
#endif
