#include "../tweaks_internal.h"

/* Mud wheels and chassis time their own contacts. Water shares the chassis clock.
 * Callbacks mark contact, only the physics step advances simulation time. */
typedef struct {
    double age, dry;
    uintptr_t wheel;
    int enabled, wet, armed, initial, used;
} EntryClock;

static struct {
    uintptr_t truck, body, chassis;
    ULONGLONG ms;
    float vx, vz;
    int upright;
    EntryClock clock[RAMP_WATER_BODY + 1], wheels[32];
} entry;
static volatile LONG entry_lock;

void fluid_ramp_step(const TruckFrameSnapshot *s)
{
    int valid = s && s->truck && s->main_body && s->has_body && s->is_player && !s->is_remote && !s->is_trailer &&
                s->dt >= .001f && s->dt < .025f && absf_s(s->linvel[0]) < 150 && absf_s(s->linvel[2]) < 150;
    int enabled = valid && g_enabled && !twk_offroad_baseline_active();
    spin_lock_acquire(&entry_lock);
    if (!valid || entry.truck != s->truck || entry.body != s->main_body || entry.chassis != s->chassis ||
        s->now_ms - entry.ms > 250)
        memset(&entry, 0, sizeof(entry));
    if (valid) {
        entry.truck = s->truck;
        entry.body = s->main_body;
        entry.chassis = s->chassis;
        entry.ms = s->now_ms;
        entry.vx = s->linvel[0];
        entry.vz = s->linvel[2];
        entry.upright = s->up[1] > .72f;
        for (int slot = 0; slot < 34; slot++) {
            int i = slot < 32 ? RAMP_MUD_WHEEL : slot == 32 ? RAMP_MUD_BODY : RAMP_WATER_BODY;
            EntryClock *c = slot < 32 ? &entry.wheels[slot] : &entry.clock[i];
            int water = i == RAMP_WATER_BODY;
            float relief = i == RAMP_MUD_WHEEL ? g_mud_wheel_entry_relief : g_mud_body_skim_relief;
            int on =
                enabled && (water ? g_on[G_WATER_ENTRY] && g_water_entry_relief > 0 : g_on[G_MUD_ENTRY] && relief > 0);
            /* Loading a save or switching modes in deep water is not an entry. */
            if (!on || !c->enabled) {
                *c = (EntryClock){ .age = 2, .enabled = on, .initial = water };
                continue;
            }
            if (c->wet)
                c->dry = 0;
            else if (c->dry < .20)
                c->dry += s->dt;
            if (c->dry >= .20 || (c->initial && !c->wet)) c->armed = 1;
            c->initial = 0;
            if (c->armed) c->wheel = 0;
            if (water && c->armed)
                c->age = 0;
            else if (c->used && c->age < 2)
                c->age += s->dt;
            c->wet = c->used = 0;
        }
    }
    spin_lock_release(&entry_lock);
}

float fluid_ramp_sample(FluidRampSource source, uintptr_t wheel, float depth, float x, float z)
{
    int water = source == RAMP_WATER_BODY || source == RAMP_WATER_WHEEL;
    if (!(depth > .001f && depth < 100 && absf_s(x) < 1e7f && absf_s(z) < 1e7f) || !g_enabled ||
        twk_offroad_baseline_active() || !g_on[water ? G_WATER_ENTRY : G_MUD_ENTRY])
        return 1;
    float factor = 1;
    spin_lock_acquire(&entry_lock);
    EntryClock *c = &entry.clock[water ? RAMP_WATER_BODY : source];
    if (source == RAMP_MUD_WHEEL) {
        c = NULL;
        for (int i = 0; wheel && i < 32; ++i) {
            EntryClock *slot = &entry.wheels[i];
            if (slot->wheel == wheel) {
                c = slot;
                break;
            }
            if (!slot->wheel && !c) c = slot;
        }
        if (c && c->enabled) c->wheel = wheel;
    }
    if (c && c->enabled) {
        /* Wheels read the water clock without starting it or keeping it wet. */
        if (source != RAMP_WATER_WHEEL) {
            c->wet = 1;
            if (c->armed) {
                c->armed = 0;
                c->age = 0;
            }
        }
        double age = c->initial && !c->wet ? 0 : c->age;
        if (entry.upright && age < 2 && x * entry.vx + z * entry.vz < 0) {
            /* Count a physics step once, only when opposing drag is relieved.
             * Wheel-only water never consumes the chassis window. */
            if (source != RAMP_WATER_WHEEL) c->used = 1;
            /* Smooth endpoints, 25.25% at one second, no step at two. */
            float t = (float)(age * .5);
            factor = clampf_s(.08f + .92f * t * t * t * t * (5 - 4 * t), .08f, 1);
        }
    }
    spin_lock_release(&entry_lock);
    return factor;
}
