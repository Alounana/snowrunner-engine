#include "../tweaks_internal.h"

/* Scalar history and identity tokens, never live pointers.
 * One serialized world writer, consumed at most once by the next local action. */
static int (*network_quiet)(void);
static volatile LONG enabled, epoch;
static int armed;
enum { LOAD_HISTORY = 20 }; /* 50 ms at the shortest accepted step (2.5 ms). */
typedef struct {
    float time, front, rear;
} Load;
static struct {
    SaddleKey key;
    LONG epoch;
    Load history[LOAD_HISTORY];
    unsigned count, next;
    float normal[3], force, drop, dt, ramp;
    float reversal, restart;
    int predicted;
} trial;

void saddle_trial_init(int (*quiet)(void))
{
    network_quiet = quiet;
    armed = g_saddle_assist;
    InterlockedExchange(&enabled, armed);
    InterlockedIncrement(&epoch);
}

int saddle_trial_armed(void)
{
    return armed;
}

int saddle_trial_enabled(void)
{
    return __atomic_load_n(&enabled, __ATOMIC_ACQUIRE) && network_quiet && network_quiet();
}

static float product(const float *x, const float *y)
{
    return x[0] * y[0] + x[1] * y[1] + x[2] * y[2];
}

static int continuous(SaddleKey k, float dt)
{
    SaddleKey p = trial.key;
    return k.seq && p.seq && k.seq == p.seq + 1 && k.world == p.world && k.truck == p.truck && k.trailer == p.trailer &&
           k.inst == p.inst && k.a == p.a && k.b == p.b && k.base == p.base && fabsf(dt - trial.dt) <= .01f * dt &&
           trial.epoch == __atomic_load_n(&epoch, __ATOMIC_ACQUIRE);
}

static int tangent(float *t, const float *f, const float *n)
{
    float slope = product(f, n);
    for (unsigned i = 0; i < 3; i++)
        t[i] = f[i] - n[i] * slope;
    float len = sqrtf(product(t, t));
    if (!(len > .5f && len < 1.01f)) return 0;
    for (unsigned i = 0; i < 3; i++)
        t[i] /= len;
    return 1;
}

unsigned saddle_trial_record(SaddleKey key, float dt, float front, float rear, const float *normal, const float *fwd,
                             const float *slots, float height)
{
    if (!continuous(key, dt)) memset(&trial, 0, sizeof trial);
    trial.key = key;
    trial.dt = dt;
    trial.epoch = __atomic_load_n(&epoch, __ATOMIC_ACQUIRE);
    trial.force = 0;
    if (!(dt >= .0025f && dt <= .017f && front >= 0 && rear > 0 && height > .1f && height < 5 && normal[1] >= .7f &&
          fabsf(product(normal, normal) - 1) < .001f)) {
        trial.key.seq = 0;
        return SADDLE_GEOMETRY;
    }
    trial.history[trial.next] = (Load){ dt, front, rear };
    trial.next = (trial.next + 1) % LOAD_HISTORY;
    if (trial.count < LOAD_HISTORY) trial.count++;
    float time = 0, f = 0, r = 0, recent = 0, span = 0;
    for (unsigned i = 0; i < trial.count && time < .0499f; i++) {
        Load x = trial.history[(trial.next + LOAD_HISTORY - 1 - i) % LOAD_HISTORY];
        time += x.time;
        f += x.front;
        r += x.rear;
        if (time <= .0251f) {
            recent = f;
            span = time;
        }
    }
    float t[3];
    int unloaded = f < 8000 * time && front < 14000 * dt;
    /* Extrapolate between the two window centres only on an uphill pull.
     * Keep the original path independent of noisy load derivatives. */
    trial.predicted = 0;
    if (!unloaded && time >= .0499f && span > 0 && span < time && fwd[1] > .06f && front < 15000 * dt &&
        f < 15000 * time && f < .25f * r) {
        float now = recent / span, before = (f - recent) / (time - span);
        float rate = (now - before) / (.5f * time);
        trial.predicted = rate < 0 && now + .5f * rate < 5000;
    }
    if (!(time >= .0499f && (unloaded || trial.predicted) && r > 35000 * time && rear > 20000 * dt)) {
        trial.ramp = 0;
        return time < .0499f ? SADDLE_WARMUP : SADDLE_LOAD;
    }
    if (!tangent(t, fwd, normal)) {
        trial.ramp = 0;
        return SADDLE_AXIS;
    }
    /* B receives minus the three exported slots. A positive slot projection is pull. */
    float pull = product(slots, t);
    if (!(pull > 0 && pull < 500000 * dt)) {
        trial.ramp = 0;
        return SADDLE_PULL;
    }
    memcpy(trial.normal, normal, sizeof trial.normal);
    trial.drop = fminf(1.f, height);
    trial.force = pull / dt;
    return SADDLE_READY;
}

/* MT 194BD85..194BDA2 builds hkStepInfo::delta as float(start + dt) - start.
 * Use nominal world steps for continuity. Check action duration separately. */
int saddle_step_matches(float world_dt, float action_dt, float start)
{
    if (!(isfinite(world_dt) && world_dt > 0 && isfinite(action_dt) && action_dt > 0)) return 0;
    if (fabsf(action_dt - world_dt) <= 1e-5f) return 1;
    float end = start + world_dt;
    return fabsf(action_dt - world_dt) <= world_dt * .05f && action_dt == end - start;
}

static float reject_trial(unsigned *status, unsigned reason)
{
    trial.ramp = 0;
    *status = reason;
    return 0;
}

float saddle_trial_apply(SaddleKey key, const TruckFrameSnapshot *s, float world_dt, unsigned *status)
{
    float force = trial.force;
    trial.force = 0;
    int same = continuous(key, world_dt);
    trial.reversal = same ? fmaxf(0, trial.reversal - world_dt) : 0;
    trial.restart = same ? fmaxf(0, trial.restart - world_dt) : 0;
    if (same && s->is_player && !s->is_remote && !s->is_trailer && s->truck == key.truck && !s->handbrake &&
        s->v_fwd < -.1f && s->brake > .5f && s->throttle < .05f)
        trial.reversal = .5f;
    if (!(force > 0)) return reject_trial(status, SADDLE_EMPTY);
    if (!same) return reject_trial(status, SADDLE_GAP);
    if (!(s->is_player && !s->is_remote && !s->is_trailer && s->truck == key.truck && ptr_ok(key.b) &&
          sr_rd_ptr(key.b, 0x10) == key.world))
        return reject_trial(status, SADDLE_OWNER);
    if (!saddle_step_matches(world_dt, s->dt, sr_rd_f32(key.world, 0x2a0))) return reject_trial(status, SADDLE_DT);
    if (s->handbrake) return reject_trial(status, SADDLE_BRAKE);
    float pitch = s->angvel[2] * s->fwd[0] - s->angvel[0] * s->fwd[2];
    int stopping = trial.reversal > 0 && !trial.predicted && s->brake > .5f && s->throttle < .05f && s->v_fwd >= -.6f &&
                   s->v_fwd < 1 && pitch > .1f;
    if (!stopping) {
        if (!(s->brake < .05f)) return reject_trial(status, SADDLE_BRAKE);
        if (!s->gear) return reject_trial(status, SADDLE_GEAR);
        if (s->gear < 0) {
            /* Gear changes the allowed travel direction, never the measured saddle torque sign. */
            int coasting = s->v_fwd < 0 && s->throttle >= 0 && pitch > 0;
            if (!((s->v_fwd <= .6f && s->throttle > .15f) || coasting)) return reject_trial(status, SADDLE_INPUT);
        } else if (!(s->throttle > .15f && s->v_fwd >= (trial.restart > 0 || trial.reversal > 0 ? -.6f : -.15f)))
            return reject_trial(status, SADDLE_INPUT);
        if (trial.predicted && !(pitch > 0)) return reject_trial(status, SADDLE_LOAD);
    }
    float t[3], *n = trial.normal;
    if (!tangent(t, s->fwd, n)) return reject_trial(status, SADDLE_AXIS);
    uintptr_t motion = key.b + OFF_BODY_MOTION, vt = sr_rd_ptr(motion, 0);
    uintptr_t fn = ptr_ok(vt) ? sr_rd_ptr(vt, OFF_MOTION_VT_APPLY_ANG) : 0;
    if (!ptr_ok(fn)) return reject_trial(status, SADDLE_METHOD);
    trial.ramp = fminf(1, trial.ramp + s->dt / .05f);
    float amount = fminf(100000, force * trial.drop) * s->dt * trial.ramp;
    /* n cross t is nose-down. No longitudinal impulse or trailer write. */
    __attribute__((aligned(16))) float impulse[4] = { (n[1] * t[2] - n[2] * t[1]) * amount,
                                                      (n[2] * t[0] - n[0] * t[2]) * amount,
                                                      (n[0] * t[1] - n[1] * t[0]) * amount, 0 };
    ((hk_apply_imp_fn)fn)((void *)motion, impulse);
    if (stopping) trial.restart = .5f;
    *status = stopping          ? SADDLE_STOPPING
              : s->gear < 0     ? SADDLE_REVERSE
              : trial.predicted ? SADDLE_EARLY
              : s->v_fwd < 0    ? SADDLE_RESTART
                                : SADDLE_APPLIED;
    return amount;
}
