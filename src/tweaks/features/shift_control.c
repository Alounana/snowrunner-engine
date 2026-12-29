#include "../tweaks_internal.h"

/* Automatic forward gears only. Decisions use simulation time and the
 * chassis velocity along the truck, never wheel rpm as a speedometer.
 * Elapsed time belongs to a demand (not a particular candidate gear). */
enum { DEMAND_IDLE, DEMAND_UP, DEMAND_PULL, DEMAND_COAST, DEMAND_BRAKE, DEMAND_TURN };
enum { TURN_NONE, TURN_BEND, TURN_TIGHT, TURN_EXIT };

static float shift_seconds(float supplied, float fallback)
{
    return supplied >= 0.05f && supplied <= 5.0f ? supplied : fallback;
}

static void cancel_demand(TwkShiftMemory *m)
{
    m->mode = DEMAND_IDLE;
    m->wait = 0;
    m->recover = 0;
}

static void request_gear(TwkShiftMemory *m, ShiftObservation *o, int mode, int target, float dt, float duration)
{
    if (m->mode != mode) cancel_demand(m);
    m->mode = mode;
    m->recover = 0;
    m->wait = fminf(m->wait + dt, 6.0f);
    o->wait = m->wait;
    o->remaining = fmaxf(0, duration - m->wait);
    o->suggested = target;
}

/* A crest or a single contact can briefly mask the loss. During that
 * interval no pending gear may execute. Do not accumulate new credit. */
static void pause_demand(TwkShiftMemory *m, ShiftObservation *o, float dt)
{
    m->recover += dt;
    float timeout = m->mode == DEMAND_UP ? 0.18f : 0.095f;
    if (m->recover >= timeout || (m->mode != DEMAND_PULL && m->mode != DEMAND_UP)) cancel_demand(m);
    o->wait = m->wait;
}

/* A first-gear climb can briefly unload a wheel or dip in speed on
 * every rut. Keep some earned time while the chassis still has reserve.
 * Never select second on a paused step. Require clean pull at the end. */
static int hold_climb(TwkShiftMemory *m, const TruckFrameSnapshot *s, ShiftObservation *o, float up)
{
    if (s->gear != 1 || m->mode != DEMAND_UP || s->throttle < .35f || s->fwd[1] <= .03f || s->v_fwd < 1.12f * o->up ||
        m->trend < -1.0f || m->spin >= .16f || o->rim - s->v_fwd > fmaxf(2.0f, .65f * s->v_fwd))
        return 0;
    m->recover += s->dt;
    int reserve = s->v_fwd >= 1.30f * o->up;
    m->wait = fminf(.75f * up, m->wait) - .20f * s->dt;
    if (m->recover >= (reserve ? fminf(up, .90f) : .36f) || m->wait <= 0) cancel_demand(m);
    o->wait = m->wait;
    return 1;
}

/* Downshifts use the candidate's compensated drive curve in m/s.
 * The stock upshift recommendation may be well below usable wheel speed.
 * Reserve first for crawling rather than spacing it like a road gear. */
static float match_speed(const ShiftBand *b, int gear)
{
    if (gear == 1) return fminf(0.30f * b->limit, b->peak + 0.15f * (b->limit - b->peak));
    return b->peak + 0.38f * (b->limit - b->peak);
}

static float low_speed(const ShiftBand *b, int gear)
{
    return fminf(0.82f * b->peak, match_speed(b, gear));
}

/* Do not spend projected deceleration as permission to overrun a gear
 * right now. Check both chassis and driven wheels on every pending step. */
static int can_engage(const ShiftBand *b, float speed, float rim)
{
    return b->peak > 0 && b->limit > b->peak && fmaxf(speed, rim) < b->limit * 0.94f;
}

static int choose_lower(const ShiftBand *bands, int gear, float speed, float rim, float projected, int powered)
{
    int choice = gear;
    float best = 1e9f;
    for (int i = gear - 1; i >= 1; --i) {
        if (!can_engage(&bands[i], speed, rim)) continue;
        if (!powered) {
            if (i == 1 || projected >= match_speed(&bands[i - 1], i - 1)) return i;
            continue;
        }
        if (i == 1 && choice != gear && speed > match_speed(&bands[1], 1)) break;
        float cost = fabsf(projected - bands[i].peak) / bands[i].peak;
        if (cost < best) {
            choice = i;
            best = cost;
        }
    }
    return choice;
}

/* A small lift at cruising speed need not cause a shift. As the loss
 * persists, move from the low-speed fallback to the rolling match point.
 * Look ahead through confirmation, bounded by available curve headroom. */
static float rolling_floor(const ShiftBand *b, int gear, float loss, float lead, int turn)
{
    float low = low_speed(b, gear);
    float match = match_speed(b, gear);
    float weight = fminf(1, loss / 0.40f);
    if (turn == TURN_EXIT) weight = 1;
    float margin = gear == 1 ? 0
                             : (b->limit - b->peak) * (turn == TURN_TIGHT  ? 0.16f
                                                       : turn == TURN_EXIT ? 0.12f
                                                                           : 0.08f);
    return low + weight * (match - low) + fminf(margin, loss * lead);
}

static float coast_delay(const ShiftBand *bands, int gear, float down, float loss, float speed)
{
    if (gear <= 1 || loss <= 0.10f) return down;
    /* After a cooldown or a late lift the truck may already have spent
     * most of this interval. Budget only the speed range still left. */
    float start = fminf(speed, match_speed(&bands[gear - 1], gear - 1));
    float width = start - (gear > 2 ? match_speed(&bands[gear - 2], gear - 2) : 0);
    float minimum = fmaxf(0.12f, 0.25f * down);
    return fminf(down, fmaxf(minimum, 0.5f * width / loss));
}

/* Use actual steering angle and rotation about the truck's up axis.
 * A steering lock without motion, a rut kick or chassis roll alone is
 * insufficient. Brief gaps survive unwinding the steering and rough ground. */
static int update_turn(TwkShiftMemory *m, const TruckFrameSnapshot *s, float steer, int air)
{
    float dt = s->dt;
    float yaw = fabsf(s->angvel[0] * s->up[0] + s->angvel[1] * s->up[1] + s->angvel[2] * s->up[2]);
    float angle = fabsf(steer);
    if (air || s->handbrake || s->v_fwd < 0.45f || !(angle <= 3.2f && yaw < 3.0f)) {
        m->turn_time = m->turn_left = m->tight_left = m->exit_left = 0;
        return TURN_NONE;
    }
    int active = m->turn_left > 0;
    int turning = angle >= (active ? 0.035f : 0.055f) && yaw >= (active ? 0.025f : 0.04f);
    m->turn_time = turning ? fminf(0.2f, m->turn_time + dt) : 0;
    m->tight_left = fmaxf(0, m->tight_left - dt);
    if (turning && (active || m->turn_time >= 0.08f)) {
        m->turn_left = 0.16f;
        m->exit_left = 0;
        if (angle >= 0.30f && yaw >= 0.12f) m->tight_left = 0.20f;
    } else {
        m->turn_left = fmaxf(0, m->turn_left - dt);
        m->exit_left = active && !m->turn_left ? 0.42f : fmaxf(0, m->exit_left - dt);
    }
    if (m->turn_left > 0) return m->tight_left > 0 ? TURN_TIGHT : TURN_BEND;
    return m->exit_left > 0 ? TURN_EXIT : TURN_NONE;
}

static float turn_delay(int turn, float down)
{
    float fraction = turn == TURN_TIGHT ? 0.32f : turn == TURN_EXIT ? 0.25f : 0.50f;
    return fminf(down, fmaxf(0.12f, fraction * down));
}

static void update_motion(TwkShiftMemory *m, const TruckFrameSnapshot *s, ShiftObservation *o)
{
    float dt = s->dt;
    if (m->action != s->action || s->now_ms < m->last_ms || s->now_ms - m->last_ms > 250) {
        unsigned epoch = m->epoch;
        *m = (TwkShiftMemory){
            .action = s->action, .gear = s->gear, .speed = s->v_fwd, .throttle = s->throttle, .epoch = epoch
        };
    }
    if (m->gear != s->gear) {
        cancel_demand(m);
        if (m->gear > s->gear) {
            m->guard = g_shift_hunt_guard;
            m->drop_speed = fmaxf(0, s->v_fwd);
        }
        m->gear = s->gear;
        m->spin = 0;
        m->trend = m->accel = 0;
    }
    m->last_ms = s->now_ms;
    m->guard = fmaxf(0, m->guard - dt);
    o->pedal_delta = s->throttle - m->throttle;
    m->throttle = s->throttle;
    float a = fmaxf(-14, fminf(8, (s->v_fwd - m->speed) / dt));
    /* Integrate the actual speed change over a longer horizon for
     * upshifts. Clipping each bump biases the trend on rough climbs. */
    m->trend = (0.45f * m->trend + (s->v_fwd - m->speed)) / (0.45f + dt);
    m->speed = s->v_fwd;
    m->accel += (a - m->accel) * dt / (0.10f + dt);
    o->accel = m->accel;
    m->lift = fmaxf(0, m->lift - dt);
    float pedal_step = fmaxf(.01f, .8f * dt);
    if (o->pedal_delta < -pedal_step || s->throttle <= 0.15f) m->lift = 0.12f;
    if (o->pedal_delta > pedal_step && s->throttle > 0.20f) m->lift = 0;
}

void shift_predict(TwkShiftMemory *m, const TruckFrameSnapshot *s, const ShiftBand *bands, ShiftObservation *o)
{
    o->remaining = o->wait = o->accel = o->pedal_delta = 0;
    o->reason = SHIFT_NONE;
    o->suggested = 0;
    int gear = s->gear;
    float v = s->v_fwd, dt = s->dt;
    if (!s->is_player || s->is_remote || s->is_trailer || !s->is_auto || gear < 1 || gear > SHIFT_MAX_GEARS ||
        !(s->flags & 1u) || !(v > -150 && v < 150) || !(dt > 0.0001f && dt < 0.08f) || !isfinite(s->throttle) ||
        !isfinite(s->brake) || !isfinite(s->fwd[1]) || !isfinite(o->cut)) {
        memset(m, 0, sizeof(*m));
        return;
    }
    update_motion(m, s, o);
    o->suggested = gear;
    o->up = bands[gear].up;
    int next = gear - 1;
    const ShiftBand *lower = &bands[next];
    o->floor = next ? low_speed(lower, next) : 0;
    int braking = s->handbrake || fabsf(s->brake) > 0.02f;
    int air_braking = s->handbrake || fabsf(s->brake) > 0.08f;
    int air = !o->grounded || o->grounded * 2 < o->driven;
    m->unloaded_s = air ? fminf(1, m->unloaded_s + dt) : 0;
    /* Freeze both recognition and confirmation. Landing rechecks the
     * current ratio, speed, wheel slip and driver demand. */
    if (air && m->unloaded_s <= .45f && o->cut <= 0 && !air_braking && v > 0) {
        if (m->mode == DEMAND_UP && s->throttle <= .15f) cancel_demand(m);
        o->wait = m->wait;
        o->reason = SHIFT_AIR;
        return;
    }
    int turn = update_turn(m, s, o->steer_rad, air);
    int in_turn = turn == TURN_BEND || turn == TURN_TIGHT;
    if (o->cut > 0 || air) {
        cancel_demand(m);
        m->spin = m->trend = m->accel = 0;
        o->reason = (air ? air_braking : braking) ? SHIFT_BRAKE : o->cut > 0 ? SHIFT_CUT : SHIFT_AIR;
        return;
    }

    float down = shift_seconds(g_shift_down_delay, 0.55f);
    float up = shift_seconds(g_shift_up_delay, 0.90f);
    float speed = fmaxf(v, 0);
    float loss = fmaxf(0, -(0.45f * o->accel + 0.55f * m->trend));
    int coast = m->lift > 0 || s->throttle <= 0.15f;
    if (braking || coast) {
        m->spin = 0;
        o->reason = braking ? SHIFT_BRAKE : SHIFT_COAST;
        float delay = braking ? down * 0.55f : down;
        if (next && braking) {
            o->floor = match_speed(lower, next);
        } else if (next && v > 0 && (s->throttle <= 0.15f || in_turn)) {
            delay = coast_delay(bands, gear, down, loss, speed);
            if (in_turn) {
                delay = fminf(delay, turn_delay(turn, down));
                o->reason = SHIFT_TURN_HOLD;
            }
            o->floor = rolling_floor(lower, next, loss, fminf(down, 0.45f), in_turn ? turn : TURN_NONE);
        }
        float recovery = in_turn ? m->trend : o->accel;
        if (gear == 1 || fabsf(v) >= o->floor || (!braking && recovery > 0.1f)) {
            cancel_demand(m);
            return;
        }
        if (fabsf(v) < fminf(0.55f, 0.20f * match_speed(&bands[1], 1)) && can_engage(&bands[1], fabsf(v), o->rim)) {
            cancel_demand(m);
            o->reason = SHIFT_STOP;
            o->suggested = 1;
            return;
        }
        /* A rolling coast can only take the adjacent ratio. Braking
         * retains its own multi-gear selection and stopping is handled above. */
        int target = gear;
        if (braking)
            target = choose_lower(bands, gear, fabsf(v), o->rim, fabsf(v), 0);
        else if (can_engage(&bands[gear - 1], fabsf(v), o->rim))
            target = gear - 1;
        if (target == gear) {
            o->reason = SHIFT_OVERSPEED;
            cancel_demand(m);
            return;
        }
        request_gear(m, o, braking ? DEMAND_BRAKE : DEMAND_COAST, target, dt, delay);
        if (!braking && in_turn)
            o->reason = SHIFT_TURN_DOWN;
        else if (!braking && o->remaining == 0)
            o->reason = SHIFT_UNDERSPEED;
        return;
    }

    int hill = s->fwd[1] > 0.075f, mud = o->mud > 0.04f;
    float slip = o->rim - speed;
    int spinning = slip > fmaxf(1.5f, speed * 0.45f);
    m->spin = fminf(1, fmaxf(0, m->spin + (spinning ? dt : -2 * dt)));
    int sustained_spin = m->spin >= 0.16f;
    int losing = o->accel < -0.75f || ((hill || mud) && o->accel < -0.10f);
    int pulling = s->throttle >= 0.55f && losing;
    int under = speed < o->floor;
    float projected = fmaxf(0, speed - loss * fminf(0.24f, down));
    float predicted_rim = projected + fmaxf(0, slip);

    /* Loss of traction and loss of speed are independent reasons to
     * downshift. A brief unloaded spin alone must not consume a shift. */
    if (spinning && !sustained_spin && m->mode != DEMAND_PULL) {
        o->reason = SHIFT_SPIN;
        if (!hold_climb(m, s, o, up)) cancel_demand(m);
        return;
    }
    /* Cornering drag alone does not justify a powered multi-gear jump.
     * Keep the existing traction and grade/mud decisions authoritative. */
    int loaded = hill || mud;
    if (turn && !loaded && !spinning && !sustained_spin && next && (in_turn || s->throttle > 0.20f)) {
        float delay = turn_delay(turn, down);
        o->floor = rolling_floor(lower, next, loss, 0.32f, turn);
        if (speed < o->floor && (m->trend <= 0.2f || under)) {
            if (!can_engage(&bands[gear - 1], speed, o->rim)) {
                o->reason = SHIFT_OVERSPEED;
                cancel_demand(m);
                return;
            }
            o->reason = turn == TURN_EXIT ? SHIFT_TURN_EXIT : SHIFT_TURN_DOWN;
            request_gear(m, o, DEMAND_TURN, gear - 1, dt, delay);
            return;
        }
        /* The turn already accounted for this loss. Do not reclassify
         * cornering drag as a second, powered downshift request. */
        if (in_turn) pulling = 0;
    }
    if (next && (pulling || sustained_spin)) {
        float span = lower->limit - lower->peak;
        float load_match = lower->peak + span * (sustained_spin ? 0.45f : 0.58f);
        if (next == 1) load_match = fminf(load_match, 0.48f * lower->limit);
        o->floor = fminf(0.94f * lower->limit, load_match + speed - projected);
    }
    if (next && (((pulling || sustained_spin) && speed < o->floor) || (under && !spinning && o->accel <= 0.2f))) {
        /* Use chassis speed to measure progress. Wheelspin contributes
         * only a bounded bias toward the higher of two usable ratios. */
        float aim = projected + fminf(0.25f * projected, 0.25f * (predicted_rim - projected));
        int target = choose_lower(bands, gear, speed, o->rim, aim, 1);
        if (target == gear) {
            o->reason = SHIFT_OVERSPEED;
            pause_demand(m, o, dt);
            return;
        }
        o->reason = sustained_spin ? SHIFT_SPIN
                    : !pulling     ? SHIFT_UNDERSPEED
                    : mud          ? SHIFT_MUD
                    : hill         ? SHIFT_HILL
                                   : SHIFT_PULL;
        float fraction = pulling ? (o->accel < -3 ? 0.22f : 0.44f) : sustained_spin ? 0.36f : 0.65f;
        request_gear(m, o, DEMAND_PULL, target, dt, fmaxf(0.10f, fraction * down));
        return;
    }
    if (spinning || sustained_spin) {
        o->reason = SHIFT_SPIN;
        pause_demand(m, o, dt);
        return;
    }
    if (m->mode == DEMAND_PULL && o->accel <= 0.2f && next && can_engage(lower, speed, o->rim)) {
        o->reason = SHIFT_RECOVER;
        pause_demand(m, o, dt);
        return;
    }

    /* Keep a steady ratio in a bend. Allow the truck to accelerate out
     * of the lower gears on long arcs instead of trapping it at the limiter. */
    float release = m->trend > 0.45f ? 1.30f : 1.45f;
    if (in_turn && gear > 1 && speed < bands[gear].limit * 0.80f && speed < o->up * release) {
        o->reason = SHIFT_TURN_HOLD;
        cancel_demand(m);
        return;
    }
    float margin = loaded ? 1.12f : 1.0f;
    int reserve = speed >= o->up * 1.30f;
    /* A legal downshift can now land above the normal upshift mark.
     * Require actual recovery before using the early release. */
    int recovered = reserve && speed >= m->drop_speed + 0.08f * (bands[gear].limit - bands[gear].peak);
    if (gear < o->top_gear && speed >= o->up * margin && o->accel > -0.75f &&
        m->trend >= (loaded && !reserve ? 0.12f : -0.10f) && (m->guard <= 0 || recovered)) {
        o->reason = SHIFT_UP;
        request_gear(m, o, DEMAND_UP, gear + 1, dt, up + 0.05f * (float)(gear - 1));
        return;
    }
    if (m->mode == DEMAND_UP && speed >= o->up && m->trend > -0.35f && m->recover + dt < .18f) {
        o->reason = SHIFT_HOLD_LOAD;
        pause_demand(m, o, dt);
        return;
    }
    if (hold_climb(m, s, o, up)) {
        o->reason = SHIFT_HOLD_LOAD;
        return;
    }
    o->reason = m->mode == DEMAND_PULL ? SHIFT_RECOVER
                                       : (gear < o->top_gear && speed >= o->up ? SHIFT_HOLD_LOAD : SHIFT_NORMAL);
    cancel_demand(m);
}
