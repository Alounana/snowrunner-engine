#include "../../src/tweaks/offsets.h"

void air_steer_step(TruckContext *ctx, const TruckFrameSnapshot *snap, float rate_deg);
static int air_writes;

static void __attribute__((aligned(16))) air_set(void *motion, const float *v)
{
    memcpy((char *)motion + OFF_BODY_ANGVEL - OFF_BODY_MOTION, v, 3 * sizeof(float));
    ++air_writes;
}

static void test_air_steer(void)
{
    TruckContext ctx = { 0 };
    uintptr_t body[96] = { 0 }, table[24] = { 0 }, action[16] = { 0 };
    uintptr_t models[4][96] = { 0 }, wheels[4][64] = { 0 }, list[4];
    for (int i = 0; i < 4; ++i) {
        list[i] = (uintptr_t)models[i];
        models[i][OFF_WMODEL_WHEEL / 8] = (uintptr_t)wheels[i];
    }
    body[OFF_BODY_MOTION / 8] = (uintptr_t)table;
    table[OFF_MOTION_VT_SET_AV / 8] = (uintptr_t)air_set;
    TruckFrameSnapshot s = { .is_player = 1, .has_body = 1, .action = (uintptr_t)action,
                             .main_body = (uintptr_t)body, .up = { 0, 1, 0 },
                             .wheels_beg = (uintptr_t)list, .wheels_end = (uintptr_t)(list + 4), .n_wheels = 4 };
    float *input = (float *)((char *)action + OFF_ACT_STEER_IN);
    float *av = (float *)((char *)body + OFF_BODY_ANGVEL);
    unsigned char *rear = (unsigned char *)wheels[3] + OFF_WHEEL_GROUNDED;
    av[0] = 0.4f;
    av[2] = -0.7f;
    for (int hz = 60; hz <= 360; hz += 60) {
        s.dt = 1.0f / hz;
        /* 50 ms flight. Integrate post-setter yaw only, without game physics. */
        int n = hz / 20, late = hz / 30;
        for (int mode = 0; mode < 6; ++mode) {
            *(float *)((char *)wheels[2] + OFF_WHEEL_MUD_DEPTH) = mode == 5 ? .06f : 0;
            ctx.air_steer = (struct TwkAirSteer){ 0 };
            av[1] = 0;
            air_writes = 0;
            float degrees = 0;
            for (int i = 0; i < n; ++i) {
                s.now_ms = 1000 + 1000 * i / hz;
                *rear = mode == 2 && i < late;
                *input = mode == 1 && i < late ? 0 : (mode == 3 && i >= late ? -1 : 1);
                s.linvel[1] = (mode == 4 ? 0.25f : 0.26f) - 9.81f * i * s.dt;
                air_steer_step(&ctx, &s, 90);
                degrees -= av[1] * s.dt * 57.29578f;
            }
            int steps = mode == 1 ? n - late : mode == 2 ? n - late - 1 : mode == 4 ? n - 1 : n;
            chk_true("hop setter count", air_writes == steps);
            if (mode == 3) {
                chk_true("late counter still rotating right", av[1] < 0);
            } else {
                chk_near("hop right degrees", degrees, 450.0f * steps * (steps + 1) / (hz * hz), 1e-4f);
            }
        }
        *(float *)((char *)wheels[2] + OFF_WHEEL_MUD_DEPTH) = 0;
        *input = 0;
        *rear = 1;
        float landing = av[1];
        air_steer_step(&ctx, &s, 90);
        chk_true("landing drops release credit", !ctx.air_steer.body && av[1] == landing);
        *rear = 0;
        s.linvel[1] = 1;
        *input = 1;
        air_writes = 0;
        air_steer_step(&ctx, &s, 90);
        chk_true("next hop immediate", air_writes == 1);
        s.linvel[1] = 0;
        air_steer_step(&ctx, &s, 90);
        chk_true("stale clear flag bridges vertical stop", air_writes == 2);
        av[1] = 0;
        *input = 1;
        *rear = 1;
        air_writes = 0;
        s.linvel[1] = 1;
        air_steer_step(&ctx, &s, 90);
        chk_true("rear contact veto", !air_writes);
        *rear = 0;
        float angle = 0;
        for (int i = 0; i < hz / 5; ++i) {
            s.linvel[1] = 1 - 9.81f * i * s.dt;
            air_steer_step(&ctx, &s, 90);
            if (!i) chk_true("short hop first step", av[1] < 0);
            angle += av[1] * s.dt;
        }
        chk_near("0.2s right hop degrees", angle * 57.29578f, -13.5f, 0.8f);
        chk_near("pitch preserved", av[2], -0.7f, 1e-6f);
        chk_near("roll preserved", av[0], 0.4f, 1e-6f);
        *input = -1;
        for (int i = 0; i < hz / 4; ++i) {
            s.linvel[1] -= 9.81f * s.dt;
            air_steer_step(&ctx, &s, 90);
        }
        chk_near("counter steer left", av[1], 1.570796f, 1e-4f);
        *input = 0.02f;
        for (int i = 0; i < hz / 6; ++i) {
            s.linvel[1] -= 9.81f * s.dt;
            air_steer_step(&ctx, &s, 90);
        }
        chk_near("release", av[1], 0, 1e-5f);
        av[1] = 0.5f;
        air_writes = 0;
        s.linvel[1] -= 9.81f * s.dt;
        air_steer_step(&ctx, &s, 90);
        chk_true("no passive damping", !air_writes);
        *input = 1;
        s.linvel[1] = 0;
        air_steer_step(&ctx, &s, 90);
        chk_true("upward impulse during flight grace", air_writes == 1);
        s.linvel[1] = 1;
        air_steer_step(&ctx, &s, 90);
        chk_true("no cooldown after upward impulse", air_writes == 2);
        air_writes = 0;
        *rear = 1;
        air_steer_step(&ctx, &s, 90);
        chk_true("contact clears state", !ctx.air_steer.body && !air_writes);
    }
    s.linvel[1] = 1;
    *rear = 0;
    s.is_remote = 1;
    air_steer_step(&ctx, &s, 90);
    s.is_remote = 0;
    s.is_trailer = 1;
    air_steer_step(&ctx, &s, 90);
    s.is_trailer = 0;
    s.is_player = 0;
    air_steer_step(&ctx, &s, 90);
    s.is_player = 1;
    air_steer_step(&ctx, &s, 0);
    *(float *)((char *)wheels[2] + OFF_WHEEL_WATER_DEPTH) = 0.4f;
    air_steer_step(&ctx, &s, 90);
    list[0] = 0;
    air_steer_step(&ctx, &s, 90);
    chk_true("air exclusions", !air_writes);
}
