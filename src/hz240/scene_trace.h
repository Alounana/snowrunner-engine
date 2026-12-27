#ifndef HZ_SCENE_TRACE_H
#define HZ_SCENE_TRACE_H

/* No retained game memory. Keep separate budgets for repeated polls, plant
 * contributions and constraint checks. Never wait for another reporter. */
typedef struct {
    LONG busy;
    uintptr_t key;
    uint64_t ms;
    unsigned suppressed;
    float value;
} SceneGate;

static SceneGate g_scene_gates[3][256];

static int scene_take(unsigned kind, uintptr_t id, float value, unsigned period, unsigned *missed)
{
    SceneGate *s = &g_scene_gates[kind][((id >> 4) ^ (id >> 12)) & 255];
    if (InterlockedCompareExchange(&s->busy, 1, 0)) return 0;
    uint64_t t = GetTickCount64();
    int take = s->key != id || t - s->ms >= period || (kind == 1 && value != s->value);
    if (take) {
        *missed = s->key == id ? s->suppressed : 0;
        s->key = id;
        s->ms = t;
        s->value = value;
        s->suppressed = 0;
    } else
        s->suppressed++;
    InterlockedExchange(&s->busy, 0);
    return take;
}

static char *scene_id(char *p, uintptr_t id)
{
    return px(px(p, (unsigned)(id >> 32), 8), (unsigned)id, 8);
}

static char *scene_head(char *p, const char *tag, unsigned missed, unsigned step)
{
    p = hz_pu64(ps(p, tag), GetTickCount64());
    p = pu(ps(p, " step="), step);
    return pu(ps(p, " skipped="), missed);
}

#include "ice_trace.h"

static void plant_observe_hook(uintptr_t plant, uintptr_t body, float value, float stored)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    unsigned missed = 0;
    int pass = !body && stored > value;
    if (g_event_log && g_trace_log && g_log_on &&
        scene_take(body ? 0 : 1, plant, stored,
                   body   ? 16
                   : pass ? 0
                          : 500,
                   &missed)) {
        char line[384];
        char *p = scene_head(line, body ? "[PlantAdd] t_ms=" : "[PlantCheck] t_ms=", missed,
                             g_phys_step_ptr ? *g_phys_step_ptr : 0);
        p = scene_id(ps(p, " plant="), plant);
        p = pf2(ps(p, " stored="), stored);
        if (body) {
            p = scene_id(ps(p, " body="), body);
            p = pf2(ps(p, " add="), value);
            p = pf2(ps(p, " next="), stored + value);
        } else {
            p = pf2(ps(p, " threshold="), value);
            p = pu(ps(p, " over="), pass);
        }
        *p = 0;
        log_line(line);
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}

/* postSolve query+70h is the live constraint instance. Match both endpoints
 * to contacts. This is the threshold decision, not removal confirmation. */
static void scene_constraint(uintptr_t key, uintptr_t instance, uint32_t step, unsigned n, float j, float sum,
                             float threshold, int over)
{
    unsigned missed = 0;
    if (over && ice_enabled()) ice_endpoints(instance, key, 0);
    if (!g_event_log || !g_trace_log || !g_log_on || !instance || !(threshold > 0) ||
        (!over && sum < threshold * .01f) || !scene_take(2, key, sum, over ? 0 : 32, &missed))
        return;
    char line[384];
    char *p = scene_head(line, "[SceneConstraint] t_ms=", missed, step);
    p = scene_id(ps(p, " key="), key);
    p = scene_id(ps(p, " a="), *(const uintptr_t *)(instance + 0x28));
    p = scene_id(ps(p, " b="), *(const uintptr_t *)(instance + 0x30));
    p = pu(ps(p, " steps="), n);
    p = pf2(ps(p, " j="), j);
    p = pf2(ps(p, " sum="), sum);
    p = pf2(ps(p, " threshold="), threshold);
    p = pu(ps(p, " over="), over);
    *p = 0;
    log_line(line);
}
#endif
