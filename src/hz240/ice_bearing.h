#ifndef SR_ICE_BEARING_H
#define SR_ICE_BEARING_H
#include "../sr_core/sr_ice_frame.h"

/* All game pointers are equality tokens outside their native callback. */
static int ice_follow;
static inline int ice_diag_on(int channel)
{
    if (ice50_armed) return 0;
    int mode = g_ice_diagnostic;
    return mode == 4 || mode == channel;
}
#ifdef SR_ENGINE_MODULE
int sr_engine_local_trial_allowed(void);
int sr_engine_ice_allowed(void);
#endif
static int ice_local(void)
{
#ifdef SR_ENGINE_MODULE
    if (!g_enabled) return 0;
    if (!sr_engine_local_trial_allowed() && !(ice50_armed && sr_engine_ice_allowed())) return 0;
#endif
    return ice_solo && g_on[G_CORE];
}

#include "ice_load.h"

static inline int ice_support(uintptr_t body)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    int ok = 0;
    if (ice_local() && g_ice_bearing && g_on[G_BREAKABLE]) {
        IceIdentity id = ice_identity(body);
        ok = id.layer == 5 && !id.broken && !strcmp(id.type, "Ice");
        if (ok) {
            uintptr_t props = ice_ptr(body, 0xb8);
            unsigned count = *(const unsigned *)(body + 0xc0);
            for (unsigned i = 0; i < count; i++)
                if (*(const unsigned *)(props + 16 * i) == 120) ok = 0;
        }
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return ok;
}

/* Independent of logging. Do not extend this policy to the contact cap. */
static inline int ice_drive_support(uintptr_t body)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    int ok = g_ice_drive_assist && ice_support(body);
    if (ok) {
        uintptr_t props = ice_ptr(body, 0xb8);
        unsigned count = *(const unsigned *)(body + 0xc0);
        if (!ptr_ok(props) || count > 64) ok = 0;
        for (unsigned i = 0; ok && i < count; i++)
            if (*(const unsigned *)(props + 16 * i) == 119) ok = 0;
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return ok;
}

static int ice_manager(uintptr_t manager)
{
    if (!ptr_ok(manager)) return 0;
    /* BreakType is a short MSVC string. Match the entire inline value. */
    return ice_ptr(manager, 0x60) == 3 && ice_ptr(manager, 0x68) == 15 &&
           !memcmp((const void *)(manager + 0x50), "Ice", 4);
}

#include "ice_life.h"

static int ice_record(uintptr_t terrain, uintptr_t record, uintptr_t expected)
{
    if (!ptr_ok(terrain) || !ptr_ok(record)) return 0;
    unsigned idx = *(const uint16_t *)(record + 22);
    uintptr_t brands = ice_ptr(terrain, 640);
    if (!ptr_ok(brands) || idx >= *(const unsigned *)(terrain + 648)) return 0;
    uintptr_t brand = ice_ptr(brands, 8 * idx);
    if (!ptr_ok(brand) || !*(const unsigned char *)(brand + 413)) return 0;
    uintptr_t manager = ice_ptr(brand, 40);
    return (!expected || expected == manager) && ice_manager(manager) && ice_ptr(manager, 328) == terrain;
}

/* Before model publication, change only this instance's DeformTerrain
 * argument. Never edit the shared brand, texture, saved state or body. */
static unsigned ice_imprint_hook(uintptr_t manager, uintptr_t record, unsigned native)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (native == 1 && ice_local() && g_ice_refreeze && g_ice_no_imprint && ice_manager(manager) &&
        !*(const unsigned char *)(manager + 67) && ice_record(ice_ptr(manager, 328), record, manager) &&
        (*(const unsigned char *)(record + 2) & 8))
        native = 0;
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return native;
}

static void ice_rebuild_line(const char *tag, uintptr_t record)
{
    if (ice50_armed || !ice_enabled()) return;
    char line[160], *p = pu(ps(line, tag), ice_step());
    p = scene_id(ps(p, " record="), record);
    p = pf2(ps(p, " x="), *(const float *)(record + 24));
    p = pf2(ps(p, " z="), *(const float *)(record + 32));
    *p = 0;
    log_line(line);
}

/* Keep the canonical map pose and block membership through the native
 * overlap check. Physics-instanced managers require live poses. */
static int ice_distant(uintptr_t record, float *distance);
static void ice_near_note(uintptr_t record);

/* A06540 decodes position, packed rotation and scale only. Track other
 * bytes separately to distinguish a display transition from a moved pose. */
enum { ICE_POS = 1, ICE_ROT = 2, ICE_SCALE = 4, ICE_FADE = 8, ICE_OTHER = 16 };
static unsigned ice_transform_diff(uintptr_t initial, uintptr_t record)
{
    const unsigned char *a = (const unsigned char *)initial, *b = (const unsigned char *)(record + 24);
    return (memcmp(a, b, 12) ? ICE_POS : 0) | (memcmp(a + 16, b + 16, 4) ? ICE_ROT : 0) |
           (memcmp(a + 22, b + 22, 2) ? ICE_SCALE : 0) | (memcmp(a + 12, b + 12, 4) ? ICE_FADE : 0) |
           (memcmp(a + 20, b + 20, 2) ? ICE_OTHER : 0);
}

static char *ice_model_sample(char *line, uintptr_t record, uintptr_t plant, uintptr_t body);
/* Only inspect pointers from this live slot, never an earlier event. */
static void ice_slot_line(const char *tag, uintptr_t slot, uintptr_t actual, const char *reason, unsigned diff)
{
    uintptr_t record = ice_ptr(slot, 0), plant = ice_ptr(slot, 24);
    if (!ptr_ok(record)) return;
    char line[576], *p = pu(ps(line, tag), ice_step());
    p = scene_id(ps(p, " record="), record);
    p = scene_id(ps(p, " plant="), plant);
    p = pf2(ps(p, " x="), *(const float *)(record + 24));
    p = pf2(ps(p, " z="), *(const float *)(record + 32));
    if (reason) {
        p = ps(ps(p, " reason="), reason);
        p = pu(ps(p, " diff="), diff);
    }
    if (ptr_ok(actual)) {
        p = scene_id(ps(p, " body="), actual);
        p = ice_vec(ps(p, " pos="), (const void *)(actual + 0x1a0));
        if (ptr_ok(plant) && ice_diag_on(1)) p = ice_model_sample(p, record, plant, actual);
    }
    *p = 0;
    log_line(line);
}

/* D53569 after retirement, D524C4 after creation, D52765 after each
 * actual transform call. No saved pointers, no changes to native state. */
static void guard_note(uintptr_t manager, uintptr_t record);
static void ice_lifecycle_hook(uintptr_t slot, uintptr_t manager, unsigned phase, uintptr_t body)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (ice_life_on() && ptr_ok(slot)) {
        uintptr_t current = ice_ptr(slot, 24);
        const char *event = phase == 1   ? (current ? "create" : "failed")
                            : phase == 2 ? "replay"
                            : current    ? "pending"
                                         : "retire";
        ice_life_event(event, manager, ice_ptr(slot, 0), current, body, 0, 0);
    }
    if (ice_follow && phase == 1 && ice_local() && ice_manager(manager) && ptr_ok(slot))
        guard_note(manager, ice_ptr(slot, 0));
    if (ice_local() && g_ice_refreeze && ice_enabled() && ice_manager(manager) && ptr_ok(slot)) {
        uintptr_t plant = ice_ptr(slot, 24);
        const char *tag = "[IceRetired] step=";
        if (phase == 1) {
            tag = plant ? "[IceCreated] step=" : "[IceCreateFailed] step=";
            if (ptr_ok(plant) && ptr_ok(ice_ptr(plant, 0))) {
                guard_note(manager, ice_ptr(slot, 0));
                uintptr_t model = ice_ptr(plant, 0), bodies = ice_ptr(model, 584);
                if (ptr_ok(bodies) && ice_ptr(model, 592) - bodies == 8) body = ice_ptr(bodies, 0);
            }
        } else if (phase == 2) {
            tag = "[IceReplayed] step=";
        } else if (plant) {
            tag = "[IceRetirePending] step=";
        }
        ice_slot_line(tag, slot, body, NULL, 0);
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}

/* NULL accepts the newly built model. Both paths leave cache removal
 * to D52794. Never relax ownership, shape, layer or constraint checks. */
static const char *ice_replay_rejection(uintptr_t slot, uintptr_t manager, uintptr_t node, unsigned *diff)
{
    uintptr_t record = ice_ptr(slot, 0), plant = ice_ptr(slot, 24);
    const unsigned char *flags = (const unsigned char *)manager;
    if (flags[64] || flags[65] || flags[66] || flags[67] || flags[71] || flags[72]) return "manager";
    if (!ptr_ok(plant) || ice_ptr(plant, 16) != manager) return "owner";
    if (*(const unsigned char *)(plant + 25) || *(const unsigned char *)(plant + 26)) return "state";
    if (!ptr_ok(node) || ice_ptr(node, 32) != record) return "node";
    if (!ice_record(ice_ptr(manager, 328), record, manager) || !(*(const unsigned char *)(record + 2) & 8))
        return "record";
    uintptr_t initial = ice_ptr(record, 56), model = ice_ptr(plant, 0), saved = ice_ptr(node, 40);
    if (!ptr_ok(initial)) return "initial";
    *diff = ice_transform_diff(initial, record);
    if (!ptr_ok(model)) return "model";
    if (!ptr_ok(saved) || ice_ptr(node, 48) - saved != 64) return "matrix";
    if (*diff & (ICE_POS | ICE_ROT | ICE_SCALE)) return "pose";
    uintptr_t bodies = ice_ptr(model, 584), constraints = ice_ptr(model, 512);
    if (!ptr_ok(bodies) || ice_ptr(model, 592) - bodies != 8) return "bodies";
    if (!ptr_ok(constraints) || ice_ptr(model, 520) - constraints != 8 || !ptr_ok(ice_ptr(constraints, 0)))
        return "constraint";
    uintptr_t body = ice_ptr(bodies, 0);
    IceIdentity id = ice_identity(body);
    if (id.plant != plant || id.broken || id.layer != 5 || strcmp(id.type, "Ice")) return "identity";
    if (ice_enabled()) {
        char line[384], *p = pu(ps(line, "[IceFresh] step="), ice_step());
        p = scene_id(ps(p, " record="), record);
        p = scene_id(ps(p, " plant="), plant);
        p = scene_id(ps(p, " body="), body);
        p = scene_id(ps(p, " ci="), ice_ptr(constraints, 0));
        p = ice_vec(ps(p, " map="), (const void *)initial);
        p = ice_vec(ps(p, " new="), (const void *)(body + 0x1a0));
        p = ice_vec(ps(p, " saved="), (const void *)(saved + 48));
        p = pu(ps(p, " diff="), *diff);
        *p = 0;
        log_line(line);
    }
    return NULL;
}

static int ice50_active(void);
static int ice50_away(uintptr_t manager, uintptr_t record, int replay);
static int ice_replay_hook(uintptr_t slot, uintptr_t manager, uintptr_t node)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    int keep = 0;
    if (ice_life_on() && ptr_ok(slot))
        ice_life_event("before", manager, ice_ptr(slot, 0), ice_ptr(slot, 24), 0, node, 0);
    if (ice_local() && (g_ice_refreeze || ice50_active()) && ice_manager(manager) && ptr_ok(slot)) {
        unsigned diff = 0;
        const char *reason = ice_replay_rejection(slot, manager, node, &diff);
        keep = !reason && (!ice50_active() || ice50_away(manager, ice_ptr(slot, 0), 1));
        if (reason && !ice50_armed && ice_enabled()) ice_slot_line("[IceReplayNative] step=", slot, 0, reason, diff);
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return keep;
}
#include "ice_hold.h"
#include "ice_edge.h"

enum { ICE_POSE, ICE_LIST, ICE_UNLOAD, ICE_IDLE, ICE_MOTION, ICE_INTACT, ICE_BLOCK = 8 };
static void ice_exit_sample(uintptr_t plant, uintptr_t manager, uintptr_t record, unsigned phase, uintptr_t slot);
static int ice_restore_hook(uintptr_t plant, uintptr_t manager, uintptr_t record, unsigned phase)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    uintptr_t slot = phase >= ICE_BLOCK ? plant : 0;
    if (slot) plant = ice_ptr(slot, 24);
    if (ice_follow && (phase == ICE_IDLE || phase == ICE_INTACT || phase == ICE_POSE) && ice_local() &&
        ice_manager(manager))
        guard_note(manager, record);
    if (phase == ICE_IDLE && ice_hold_idle(plant, manager, record)) {
        if (ice_life_on()) ice_life_event("hold", manager, record, plant, 0, 0, 8);
        __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
        return -1;
    }
    if (ice_life_on() && ptr_ok(plant)) {
        if (phase == ICE_IDLE || phase == ICE_INTACT)
            ice_life_event("idle", manager, record, plant, 0, 0, 0);
        else if (phase >= ICE_BLOCK || phase == ICE_UNLOAD)
            ice_life_event("unload", manager, record, plant, 0, 0, 0);
        else if (phase == ICE_POSE)
            ice_life_event("pose", manager, record, plant, 0, 0, *(const unsigned char *)(plant + 25) ? 2u : 1u);
    }
    if (phase >= ICE_INTACT && ice_diag_on(1) && ice_local() && ice_enabled())
        ice_exit_sample(plant, manager, record, phase, slot);
    /* Preserve the original direct pass for intact bodies and skip any
     * gameplay decision for serialization or an already clear R12B. */
    if (phase == ICE_INTACT || phase >= ICE_BLOCK) {
        if (phase != ICE_BLOCK + 1) {
            __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
            return phase == ICE_INTACT;
        }
        phase = ICE_UNLOAD;
    }
    int rebuild = ice_local() && (g_ice_refreeze || ice50_active()) && ptr_ok(plant) && ice_ptr(plant, 16) == manager &&
                  ice_manager(manager) && !*(const unsigned char *)(manager + 67) &&
                  (*(const unsigned char *)(plant + 25) == 1 ||
                   (phase == ICE_POSE && !*(const unsigned char *)(plant + 25) &&
                    !*(const unsigned char *)(manager + 71) && !*(const unsigned char *)(manager + 72) &&
                    ptr_ok(record) && ptr_ok(ice_ptr(record, 56)) && (*(const unsigned char *)(record + 2) & 8))) &&
                  !*(const unsigned char *)(plant + 26) && ice_record(ice_ptr(manager, 328), record, manager);
    if (rebuild && phase == ICE_POSE && !*(const unsigned char *)(plant + 25) && ice_diag_on(1) && ice_enabled())
        ice_model_sample(NULL, record, plant, 0);
    if (rebuild && phase == ICE_POSE && g_ice_near_guard && *(const unsigned char *)(plant + 25) == 1 &&
        !*(const unsigned char *)(manager + 64) && !*(const unsigned char *)(manager + 66) &&
        !*(const unsigned char *)(manager + 72) && (*(const unsigned char *)(record + 2) & 8))
        ice_near_note(record);
    if (rebuild && ice50_active()) {
        /* Preserve the map pose/list during play. Do not retire a nearby
         * broken fragment or force an occupied slot to unload. */
        if (phase == ICE_IDLE && !ice50_away(manager, record, 0)) rebuild = -1;
        if (phase == ICE_MOTION) rebuild = 0;
        if (phase == ICE_UNLOAD && !ice50_away(manager, record, 0)) rebuild = 0;
    } else if (rebuild && phase == ICE_IDLE) {
        float distance = -1;
        if (!ice_distant(record, &distance)) {
            /* Keep the empty phantom and retry. Native removal would lose the slot. */
            rebuild = -1;
        } else if (ice_enabled()) {
            char line[224], *p = pu(ps(line, "[IceRearm] step="), ice_step());
            p = scene_id(ps(p, " record="), record);
            p = pf2(ps(p, " x="), *(const float *)(record + 24));
            p = pf2(ps(p, " z="), *(const float *)(record + 32));
            p = pf2(ps(p, " distance="), distance);
            p = scene_id(ps(p, " plant="), plant);
            *p = 0;
            log_line(line);
        }
    }
    if (phase == ICE_IDLE && rebuild >= 0 && ice_diag_on(1) && ice_local() && ice_enabled())
        ice_exit_sample(plant, manager, record, phase, 0);
    if (rebuild && phase == ICE_LIST) ice_rebuild_line("[IceKeepRecord] step=", record);
    if (rebuild && phase == ICE_UNLOAD) ice_rebuild_line("[IceUnload] step=", record);
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return rebuild;
}

typedef struct {
    uintptr_t world, truck, chassis;
    unsigned step;
    float x, z, fx, fz, rear, front, width, speed;
} IcePose;

typedef struct {
    uintptr_t body, plant;
    float x, z;
    unsigned step, wheel;
    float depth, load;
    uintptr_t wheel_body;
} IceFoot;

typedef struct {
    uintptr_t key, ci, a, b, body, plant;
    unsigned generation, first, last, hz;
    float x, z, fatigue;
} IcePending;

static struct {
    LONG lock;
    IcePose pose;
    unsigned deep_step, drag_step;
    uintptr_t drag_world;
    unsigned generation;
    IceFoot feet[1024], tracks[64];
    IcePending pending[2048];
} ice_bridge;

static unsigned ice_hash(uintptr_t id)
{
    return (unsigned)((id >> 4) ^ (id >> 15) ^ (id >> 24));
}

static void ice_wheel_sample(const SrIceFrame *frame, IcePose pose, unsigned generation);
#include "ice_active.h"
static void rut_publish(const SrIceFrame *f, unsigned gen, unsigned step);

#include "ice50_distance.h"

static inline float ice_publish(const SrIceFrame *frame)
{
    float refund = 0, jf = 0;
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (ice_active_on()) ice_active_publish(frame);
    if (ice_hold_armed) ice_hold_publish(frame);
    if (ice_edge_armed) ice_edge_publish(frame);
    if (ice_local() && g_phys_step_ptr && (g_ice_bearing || g_ice_refreeze || (ice_diag_on(2) && ice_enabled()))) {
        const volatile RuntimeState *runtime = (const volatile RuntimeState *)g_phys_step_ptr;
        IcePose now = { __atomic_load_n(&runtime->world_ptr, __ATOMIC_ACQUIRE),
                        frame->truck,
                        frame->chassis,
                        ice_step(),
                        frame->x,
                        frame->z,
                        frame->fx,
                        frame->fz,
                        frame->rear,
                        frame->front,
                        frame->width,
                        frame->speed };
        if (frame->invalid) now.world = 0;
        IceFoot contacts[64] = { 0 };
        unsigned count = 0;
        for (unsigned i = 0; g_ice_bearing && i < frame->count && i < 64; ++i) {
            const SrIceTouch *p = &frame->touches[i];
            IceIdentity id = ice_identity(p->body);
            if (id.layer == 5 && !strcmp(id.type, "Ice") && g_ice_cancel_drag && frame->drag_limit > 0 &&
                g_on[G_BREAKABLE]) {
                uintptr_t props = ice_ptr(p->body, 0xb8);
                unsigned n = *(const unsigned *)(p->body + 0xc0);
                int ordinary = ptr_ok(props) && n <= 64;
                for (unsigned k = 0; ordinary && k < n; ++k) {
                    unsigned key = *(const unsigned *)(props + 16 * k);
                    if (key == 119 || key == 120) ordinary = 0;
                }
                if (ordinary) jf += p->normal_jf;
            }
            if (id.layer == 5 && !id.broken && !strcmp(id.type, "Ice") && isfinite(p->point[0]) &&
                isfinite(p->point[2]))
                contacts[count++] = (IceFoot){ p->body,  id.plant, p->point[0], p->point[2],  now.step,
                                               p->wheel, p->depth, p->load,     p->wheel_body };
        }
        spin_lock_acquire(&ice_bridge.lock);
        IcePose prev = ice_bridge.pose;
        if (now.world != prev.world || now.truck != prev.truck || now.chassis != prev.chassis ||
            now.step - prev.step > 2 || fabsf(now.x - prev.x) > 3 || fabsf(now.z - prev.z) > 3) {
            ++ice_bridge.generation;
            memset(ice_bridge.tracks, 0, sizeof ice_bridge.tracks);
            memset(ice_bridge.feet, 0, sizeof ice_bridge.feet);
        }
        if (now.world && now.truck && now.chassis && isfinite(jf) && isfinite(frame->drag_limit) &&
            frame->drag_limit > 0 && (ice_bridge.drag_world != now.world || ice_bridge.drag_step != now.step)) {
            ice_bridge.drag_world = now.world;
            ice_bridge.drag_step = now.step;
            float opposing = now.speed > 0 ? -jf : jf;
            if (opposing > 0) refund = fminf(opposing, frame->drag_limit);
        }
        ice_bridge.pose = now;
        unsigned generation = ice_bridge.generation;
        for (unsigned i = 0; i < count; i++) {
            ice_bridge.tracks[ice_hash(contacts[i].wheel_body) & 63] = contacts[i];
            IceFoot *slot = &ice_bridge.feet[ice_hash(contacts[i].body) & 1023];
            if (slot->step == now.step && slot->body == contacts[i].body && slot->depth > contacts[i].depth) continue;
            *slot = contacts[i];
            if (now.world && fabsf(now.speed) <= 2 && slot->depth >= .06f && slot->load > 0)
                __atomic_store_n(&ice_bridge.deep_step, now.step, __ATOMIC_RELEASE);
        }
        spin_lock_release(&ice_bridge.lock);
        if (ice_follow) rut_publish(frame, generation, now.step);
        if (refund > 0 && ice_diag_on(2) && ice_enabled()) {
            char line[160], *p = pu(ps(line, "[IceDrag] step="), now.step);
            p = pf2(ps(p, " net="), jf);
            p = pf2(ps(p, " refund="), refund);
            *p = 0;
            log_line(line);
        }
        if (frame->wheels && ice_diag_on(2) && ice_enabled()) ice_wheel_sample(frame, now, generation);
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return refund;
}

/* Correlation only, after the native terrain lock has been released. */
static inline void ice_soil(const SrIceSoil *q)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (ice_local() && g_ice_bearing && ice_enabled()) {
        unsigned step = ice_step();
        spin_lock_acquire(&ice_bridge.lock);
        IceFoot f = ice_bridge.tracks[ice_hash(q->wheel) & 63];
        IcePose pose = ice_bridge.pose;
        spin_lock_release(&ice_bridge.lock);
        float dx = f.x - q->x, dz = f.z - q->z;
        if (pose.world && step - pose.step <= 2 && f.wheel_body == q->wheel &&
            step - f.step <= (unsigned)g_physics_hz && dx * dx + dz * dz < 2.25f && (q->delta || !(step % 60))) {
            char line[384], *p = pu(ps(line, "[IceSoil] step="), step);
            p = scene_id(ps(p, " body="), f.body);
            p = pu(ps(p, " wheel="), f.wheel);
            p = pu(ps(p, " age="), step - f.step);
            p = pf2(ps(p, " x="), f.x);
            p = pf2(ps(p, " z="), f.z);
            p = pu(ps(p, " bx="), q->bx);
            p = pu(ps(p, " bz="), q->bz);
            p = pu(ps(p, " nx="), q->nx);
            p = pu(ps(p, " nz="), q->nz);
            p = pf2(ps(p, " mudMm="), (float)q->mud);
            p = pf2(ps(p, " waterMm="), (float)q->water);
            p = pu(ps(p, " q="), q->q);
            p = pu(ps(p, " delta="), q->delta);
            *p = 0;
            log_line(line);
        }
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}

#include "ice_near.h"

/* Both the moving exception and the final idle exit require separation.
 * Even a stationary fragment can be next to a wheel or between axles. */
static int ice_distant(uintptr_t record, float *distance)
{
    if (!g_phys_step_ptr) return 0;
    spin_lock_acquire(&ice_bridge.lock);
    IcePose pose = ice_bridge.pose;
    spin_lock_release(&ice_bridge.lock);
    const volatile RuntimeState *rt = (const volatile RuntimeState *)g_phys_step_ptr;
    float dx = pose.x - *(const float *)(record + 24), dz = pose.z - *(const float *)(record + 32);
    float radius = ice_near_radius(pose);
    if (!pose.world || pose.world != __atomic_load_n(&rt->world_ptr, __ATOMIC_ACQUIRE) || ice_step() - pose.step > 2 ||
        !(pose.front - pose.rear > .5f) || !(fabsf(dx) < 1e5f && fabsf(dz) < 1e5f && radius >= 12 && radius <= 42))
        return 0;
    float d2 = dx * dx + dz * dz;
    if (distance) *distance = sqrtf(d2);
    return d2 > radius * radius;
}

static int ice_motion_hook(uintptr_t plant, uintptr_t manager, uintptr_t record)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    int distant = ice_restore_hook(plant, manager, record, ICE_MOTION) && ice_distant(record, NULL);
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
    return distant;
}

enum { ICE_ORIGINAL, ICE_HOLD, ICE_LEAVE, ICE_PRESS, ICE_LIMIT, ICE_UNKNOWN };
/* Wheel extrema plus overhang allowance. A direct manifold touch is
 * mandatory to start. The fixed contact stays inside between axles. */
static int ice_rule(IcePending *s, const IcePose *p, unsigned step, float ratio, int start)
{
    unsigned hz = s->hz;
    if (!hz || !p->world || !isfinite(p->x) || !isfinite(p->z) || step - p->step > 2 || !(p->front - p->rear > .5f) ||
        !isfinite(p->speed))
        return ICE_UNKNOWN;
    float dx = s->x - p->x, dz = s->z - p->z;
    float along = dx * p->fx + dz * p->fz;
    float side = dx * p->fz - dz * p->fx;
    if (step - s->first >= 3 * hz) return ICE_LIMIT;
    if (along < p->rear - 2.5f || along > p->front + 2.5f || fabsf(side) > p->width + 1.5f)
        return start ? ICE_UNKNOWN : ICE_LEAVE;
    if (start || step != s->last) {
        /* Only this step's impulse, normalized by the original 60 Hz
         * budget. No summation of overlapping window totals. */
        float rate = fminf(8, ratio * (hz / 60.f));
        float travel = fabsf(p->speed);
        float exposure = 1.f / (1.f + travel * travel * .25f);
        s->fatigue += (1.f + rate) * exposure / hz;
        s->last = step;
    }
    return s->fatigue >= .55f * fminf(1, fmaxf(0, (fabsf(p->speed) - 2) / 3)) ? ICE_PRESS : ICE_HOLD;
}

typedef __int64 (*IceNativeBreak)(uintptr_t, uintptr_t, unsigned char, float);
static IceNativeBreak ice_native_break;

#include "ice_diagnostic.h"
#include "ice_mud_trace.h"
#include "ice50_phys.h"
#include "ice50_scene.h"
#include "ice_mud_gpu.h"

/* Called only inside postSolve, outside the impulse window lock. */
static int ice_decide(uintptr_t key, uintptr_t ci, unsigned step, unsigned hz, float j, float threshold, int over)
{
    if (!ice_local() || !g_ice_bearing || !ice_native_break || !ptr_ok(ci) || !(threshold > 0)) return ICE_ORIGINAL;
    IcePending *s = &ice_bridge.pending[ice_hash(ci) & 2047];
    int probe = !over && __atomic_load_n(&s->ci, __ATOMIC_ACQUIRE) != ci;
    if (probe && step - __atomic_load_n(&ice_bridge.deep_step, __ATOMIC_ACQUIRE) > 1) return ICE_ORIGINAL;
    uintptr_t a = ice_ptr(ci, 40), b = ice_ptr(ci, 48);
    if (!ptr_ok(a) || !ptr_ok(b) || ice_ptr(ci, 24) != key) return ICE_ORIGINAL;
    IceIdentity id = ice_identity(a);
    uintptr_t body = a;
    if (strcmp(id.type, "Ice")) {
        body = b;
        id = ice_identity(b);
    }
    if (id.layer != 5 || id.broken || strcmp(id.type, "Ice")) return ICE_ORIGINAL;
    spin_lock_acquire(&ice_bridge.lock);
    IcePose pose = ice_bridge.pose;
    IceFoot foot = ice_bridge.feet[ice_hash(body) & 1023];
    /* Keep a short approach history through solver/action phase skew.
     * A fresh pose and coverage are still required on the decision step. */
    int fresh = foot.body == body && foot.plant == id.plant && step - foot.step <= hz / 10;
    uintptr_t owner = __atomic_load_n(&s->ci, __ATOMIC_RELAXED);
    int active = owner == ci && key == s->key && a == s->a && b == s->b && s->body == body && s->plant == id.plant &&
                 s->generation == ice_bridge.generation && s->hz == hz && step - s->last <= 2;
    int result = ICE_UNKNOWN;
    int sink = fresh && step - foot.step <= 1 && foot.depth >= .06f && foot.load > 0 && fabsf(pose.speed) <= 2 &&
               pose.world && hz && foot.load * hz >= threshold * 3.f;
    if (probe && !active && !sink) {
        spin_lock_release(&ice_bridge.lock);
        return ICE_ORIGINAL;
    }
    int trace = ice_diag_on(3) && ice_enabled();
    unsigned generation = ice_bridge.generation, last = s->last, priorGen = s->generation;
    int started = 0;
    if (!active && (over || sink) && fresh &&
        (!owner || step - s->last > 2 || s->generation != ice_bridge.generation)) {
        started = 1;
        s->key = key;
        s->a = a;
        s->b = b;
        s->body = body;
        s->plant = id.plant;
        s->generation = ice_bridge.generation;
        s->first = s->last = step;
        s->hz = hz;
        s->fatigue = 0;
        s->x = foot.x;
        s->z = foot.z;
        __atomic_store_n(&s->ci, ci, __ATOMIC_RELEASE);
        result = ice_rule(s, &pose, step, j / threshold, 1);
    } else if (active) {
        result = ice_rule(s, &pose, step, j / threshold, 0);
        if (result == ICE_LEAVE && fresh && step - foot.step <= 2) {
            s->last = step;
            result = ICE_HOLD;
        }
    }
    if (result != ICE_HOLD && __atomic_load_n(&s->ci, __ATOMIC_RELAXED) == ci)
        __atomic_store_n(&s->ci, 0, __ATOMIC_RELEASE);
    float x = active || started ? s->x : foot.x, z = active || started ? s->z : foot.z;
    unsigned age = step - s->first;
    spin_lock_release(&ice_bridge.lock);
    if (ice_enabled() && (result != ICE_HOLD || !active || !(age % 60))) {
        if (trace)
            ice_decision_sample(ci, body, step, owner, last, priorGen, generation, active, started, fresh, foot, pose,
                                x, z, result, j, threshold);
        char line[320], *p = pu(ps(line, "[IceBearing] step="), step);
        p = scene_id(ps(p, " ci="), ci);
        p = scene_id(ps(p, " body="), body);
        p = pu(ps(p, " over="), over);
        p = pu(ps(p, " rule="), result);
        p = pu(ps(p, " age="), active ? age : 0);
        p = pu(ps(p, " touch="), fresh);
        p = pu(ps(p, " wheel="), fresh ? foot.wheel : 99);
        p = pu(ps(p, " footAge="), fresh ? step - foot.step : 0);
        p = pu(ps(p, " poseAge="), step - pose.step);
        p = pu(ps(p, " sink="), sink);
        p = pf2(ps(p, " depthMm="), fresh ? foot.depth * 1000 : 0);
        p = pf2(ps(p, " load="), fresh ? foot.load : 0);
        p = pf2(ps(p, " speed="), pose.speed);
        *p = 0;
        log_line(line);
    }
    return result;
}
#endif
