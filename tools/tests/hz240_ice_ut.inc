/* Execute both real setter templates with synthetic Win64 motion objects.
 * Jump in with the same aligned stack and live registers as D33D6A/D33D85. */
__attribute__((naked)) static void ice_test_enter(void *entry, uintptr_t body, void *medium, const float *arg)
{
    __asm__ volatile("push %rbx\n push %rdi\n sub $40,%rsp\n"
                     "mov %rcx,%r10\n mov %rdx,%rbx\n mov %r8,%rdi\n"
                     "lea 0x150(%rbx),%rcx\n mov (%rcx),%rax\n mov %r9,%rdx\n jmp *%r10\n");
}
__attribute__((naked)) static void ice_test_resume(void)
{
    __asm__ volatile("add $40,%rsp\n pop %rdi\n pop %rbx\n ret\n");
}
static unsigned ice_test_calls;
static void ice_test_linear(uintptr_t motion, const float *v)
{
    ice_test_calls++;
    memcpy((void *)(motion + 0xe0), v, 16);
}
static void ice_test_angular(uintptr_t motion, const float *v)
{
    ice_test_calls += 16;
    memcpy((void *)(motion + 0xf0), v, 16);
}

static int test_ice_write(void)
{
    Locate loc = { 0 };
    HzMem m = { 0 };
    if (!alloc_hz_mem((unsigned char *)(void *)GetModuleHandleW(NULL), &loc, &m)) return 1;
    int bad = 0;
    unsigned char *c = m.code;
    void *ret = (void *)(uintptr_t)ice_test_resume;
    void *lin = emit_cave(&c, m.code + m.code_cap, CAVE_ICE_LINEAR, &m, ret, NULL, &bad);
    void *ang = emit_cave(&c, m.code + m.code_cap, CAVE_ICE_ANGULAR, &m, ret, NULL, &bad);
    if (!lin || !ang || bad || !protect_hz_code_rx(&m)) {
        free_hz_mem(&m);
        return 1;
    }
    uintptr_t body[80] = { 0 }, plant[5] = { 0 }, desc[16] = { 0 }, props[2] = { 112, (uintptr_t)plant },
              vt[21] = { 0 };
    unsigned medium[16] = { 0 };
    uintptr_t b = (uintptr_t)body;
    vt[19] = (uintptr_t)ice_test_linear;
    vt[20] = (uintptr_t)ice_test_angular;
    body[0x150 / 8] = (uintptr_t)vt;
    body[0xb8 / 8] = (uintptr_t)props;
    body[0xc0 / 8] = 1;
    plant[2] = (uintptr_t)desc;
    desc[13] = 15;
    int core = g_on[G_CORE], enabled = g_ice_keep_horizontal, log = g_log_on;
    LONG saved = ice_kept, repeat = ice_repeat;
    volatile uint32_t *old_step = g_phys_step_ptr;
    uint32_t step = 100;
    IceRates old_rates = ice_rates;
    int old_full = g_ice_vertical_rotation;
    g_ice_vertical_rotation = 0;
    g_phys_step_ptr = &step;
    ice_set_rate(240, 0);
    g_log_on = 0;
    for (unsigned i = 0; i < 10; i++) {
        g_on[G_CORE] = i != 1;
        g_ice_keep_horizontal = i != 2;
        medium[15] = i == 3 ? 105 : 104;
        ((unsigned char *)body)[0x4c] = i == 4 ? 5 : 6;
        ((unsigned char *)plant)[0x19] = i == 5 ? 0 : 1;
        props[0] = i == 6 ? 111 : 112;
        memcpy(desc + 10, i == 7 ? "ice" : "Ice", 4);
        desc[12] = i == 8 ? 4 : 3;
        const float arg[4] = { 0, 0, 0, 7 }, zero[4] = { 0 }, expect[4] = { -2, 0, 3, 7 };
        float v[4] = { -2, -4, 3, 1 };
        if (i == 9) v[2] = NAN;
        memcpy((void *)(b + 0x230), v, 16);
        memcpy((void *)(b + 0x240), v, 16);
        ice_test_calls = 0;
        ice_test_enter(lin, b, medium, arg);
        ice_test_enter(ang, b, medium, zero);
        bad |= ice_test_calls != 17 || memcmp((void *)(b + 0x230), i ? arg : expect, 16) != 0 ||
               memcmp((void *)(b + 0x240), zero, 16) != 0;
    }
    bad |= ice_kept != saved + 1;
    const float arg[4] = { 0, 5, 0, 7 };
    for (unsigned hz = 60; hz <= 360; hz += 60) {
        ice_set_rate(hz, 0.5f);
        float v[4] = { -2, -4, 3, 1 };
        memcpy((void *)(b + 0x230), v, 16);
        for (unsigned j = 0; j < hz / 2; ++j) {
            step += j == 1 ? 80 : 1;
            ice_test_enter(lin, b, medium, arg);
            memcpy(v, (void *)(b + 0x230), 16);
            ice_test_enter(lin, b, medium, arg);
            bad |= memcmp(v, (void *)(b + 0x230), 16) != 0;
        }
        bad |= fabsf(v[0] + 1) > 0.00002f || fabsf(v[2] - 1.5f) > 0.00002f || v[1] != 5 || v[3] != 7;
    }
    bad |= ice_repeat != repeat + 630;
    LONG skipped = ice_skipped;
    ++step;
    for (unsigned j = 0; j < 8; ++j)
        bad |= !ice_charge(b, 100 + j, 1);
    bad |= ice_charge(b, 108, 1) || ice_skipped != skipped + 1;
    bad |= ice_charge(b, 100, 1) || ice_repeat != repeat + 631;
    g_ice_vertical_rotation = 1;
    for (unsigned hz = 60; hz <= 360; hz += 60) {
        ice_set_rate(hz, 0.5f);
        for (int sign = -1; sign <= 1; sign += 2) {
            float v[4] = { -2, sign * 4.0f, 3, 1 }, w[4] = { -2, 4, 3, 1 };
            memcpy((void *)(b + 0x230), v, 16);
            memcpy((void *)(b + 0x240), w, 16);
            for (unsigned j = 0; j < hz / 2; ++j) {
                ++step;
                for (int k = 0; k < 2; ++k) {
                    ice_test_enter(lin, b, medium, arg);
                    ice_test_enter(ang, b, medium, arg);
                }
            }
            memcpy(v, (void *)(b + 0x230), 16);
            memcpy(w, (void *)(b + 0x240), 16);
            float y = sign * 4.0f * powf(0.5f, 0.5f / (sign < 0 ? 0.15f : 0.08f));
            bad |=
                fabsf(v[0] + 1) > 0.00002f || fabsf(v[1] - y) > 0.00002f || fabsf(v[2] - 1.5f) > 0.00002f || v[3] != 7;
            bad |= fabsf(w[0] + 0.35355339f) > 0.00002f || fabsf(w[1] - 1.68179283f) > 0.00002f ||
                   fabsf(w[2] - 0.53033009f) > 0.00002f || w[3] != 7;
        }
    }
    medium[15] = 105;
    ice_test_enter(ang, b, medium, arg);
    bad |= memcmp((void *)(b + 0x240), arg, 16) != 0;
    /* Exercise phase 8, including the private vector and preserved W. */
    int old_event = g_event_log, old_trace = g_trace_log, old_break = g_on[G_BREAKABLE];
    int diag = g_ice_diagnostic, bearing = g_ice_bearing, refreeze = g_ice_refreeze, solo = ice_solo;
    ice_solo = ice_life_armed = ice_push = g_log_on = g_event_log = g_trace_log = g_on[G_BREAKABLE] = 1;
    g_ice_diagnostic = 2;
    g_ice_keep_horizontal = g_ice_bearing = g_ice_refreeze = 0;
    medium[15] = 104;
    body[2] = ice_action_world = b;
    ice_action_truck = b;
    IceActive *slot = ice_action_slot(b);
    *slot = (IceActive){ .body = b,
                         .plant = (uintptr_t)plant,
                         .gen = 1,
                         .step = step,
                         .layer = 6,
                         .truck = b,
                         .world = b,
                         .hz = 240,
                         .ticks = 30,
                         .dx = 1,
                         .mode = 1 };
    const float push[4] = { .85f, 0, 0, 7 };
    ice_test_enter(lin, b, medium, arg);
    bad |= memcmp((void *)(b + 0x230), push, 16) != 0 || slot->writes != 1;
    step += 2;
    ice_test_enter(lin, b, medium, arg);
    bad |= memcmp((void *)(b + 0x230), arg, 16) != 0;
    *slot = (IceActive){ 0 };
    ice_action_truck = ice_action_world = ice_life_armed = ice_push = 0;
    ice_solo = solo;
    g_ice_diagnostic = diag;
    g_ice_bearing = bearing;
    g_ice_refreeze = refreeze;
    g_event_log = old_event;
    g_trace_log = old_trace;
    g_on[G_BREAKABLE] = old_break;
    ice_skipped = skipped;
    g_phys_step_ptr = old_step;
    ice_rates = old_rates;
    g_ice_vertical_rotation = old_full;
    ice_repeat = repeat;
    ice_kept = saved;
    g_log_on = log;
    g_ice_keep_horizontal = enabled;
    g_on[G_CORE] = core;
    free_hz_mem(&m);
    printf("  [Ice] setter templates, XZ, sink/rise, tilt/yaw, vanilla fallback: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

#include "hz240_bearing_ut.inc"
static int test_ice_axle(void)
{
    unsigned action[64] = { 0 }, wheel[128] = { 0 }, body[160] = { 0 }, stack[64] = { 0 };
    uintptr_t b = (uintptr_t)body;
    memcpy((char *)wheel + 0x18, &b, sizeof b);
    wheel[0x128 / 4] = ice_bits(.5f);
    wheel[0x174 / 4] = ice_bits(-2);
    body[0x240 / 4] = ice_bits(3);
    stack[0x7c / 4] = ice_bits(1);
    stack[0x74 / 4] = ice_bits(.25f);
    char line[512];
    *ice_axle_fields(line, (uintptr_t)action, (uintptr_t)wheel, (uintptr_t)stack + 0x90, ice_bits(-1)) = 0;
    int bad = !strstr(line, "x10=BF800000 input=3F800000 special=00000000 blend=3E800000") ||
              !strstr(line, "load=3F000000 mud=00000000 skip=0 raw=C0000000") ||
              !strstr(line, "after=404000000000000000000000") || strlen(line) > 300;
    int solo = ice_solo, bearing = g_ice_bearing, restore = g_ice_refreeze, diag = g_ice_diagnostic;
    RuntimeState runtime = { .phys_step = 17, .world_ptr = 1 };
    volatile unsigned *prior = g_phys_step_ptr;
    g_phys_step_ptr = &runtime.phys_step;
    ice_solo = 1;
    g_ice_bearing = g_ice_refreeze = 0;
    SrIceFrame frame = { .truck = 123, .chassis = 456 };
    g_ice_diagnostic = 2;
    bad |= ice_publish(&frame) != 0 || ice_bridge.pose.truck != 123;
    frame.truck = 456;
    g_ice_diagnostic = 0;
    bad |= ice_publish(&frame) != 0 || ice_bridge.pose.truck != 123;
    memset(&ice_bridge, 0, sizeof ice_bridge);
    g_phys_step_ptr = prior;
    ice_solo = solo;
    g_ice_bearing = bearing;
    g_ice_refreeze = restore;
    g_ice_diagnostic = diag;
    return bad;
}

static int test_ice_trace(void)
{
    uintptr_t body[80] = { 0 }, plant[5] = { 0 }, desc[16] = { 0 }, props[2] = { 112, (uintptr_t)plant };
    uintptr_t b = (uintptr_t)body;
    body[0xb8 / 8] = (uintptr_t)props;
    body[0xc0 / 8] = 1;
    plant[2] = (uintptr_t)desc;
    desc[12] = 3;
    desc[13] = 15;
    memcpy(desc + 10, "Ice", 4);
    IceIdentity id = ice_identity(b);
    int bad = strcmp(id.type, "Ice") != 0 || id.plant != (uintptr_t)plant;
    desc[12] = 4;
    bad |= strcmp(ice_identity(b).type, "other") != 0;
    uintptr_t heap[4] = { 0 };
    memcpy(heap, "Ice", 4);
    desc[10] = (uintptr_t)heap;
    desc[12] = 3;
    desc[13] = 31;
    bad |= strcmp(ice_identity(b).type, "Ice") != 0;
    props[0] = 111;
    bad |= strcmp(ice_identity(b).type, "unknown") != 0;
    IceAction a = { .flag = 1, .ok = 1, .h = 3, .y = 4, .ymin = 1 };
    bad |= ice_depth(&a) != 0.5f;
    a.d = 0.039f;
    bad |= ice_pass(&a);
    a.d = 0.04f;
    bad |= !ice_pass(&a);
    a.d = a.g = 0.0001f;
    bad |= !ice_pass(&a);
    a.d = 0.00009f;
    bad |= ice_pass(&a);
    a.d = 1;
    a.ok = 0;
    bad |= ice_pass(&a);
    a.ok = 1;
    a.flag = 0;
    bad |= ice_pass(&a);
    bad |= ice_reset(&a, 0) != 3;
    a.mask = 63;
    a.velocity[0][2] = -0.00001f;
    bad |= ice_reset(&a, 0) != 1 || ice_reset(&a, 2) != 0;
    a.velocity[1][1] = 1;
    bad |= ice_reset(&a, 0) != 2;
    a.velocity[2][0] = NAN;
    bad |= ice_reset(&a, 2) != 3;
    /* Exercise phase ownership and the original stack argument layout.
     * Non-plant, non-104 fixture keeps the logger out of this unit test. */
    volatile uint32_t *old_step = g_phys_step_ptr;
    uint32_t step = 17;
    int old_log = g_log_on, old_event = g_event_log, old_trace = g_trace_log, old_core = g_on[G_CORE];
    LONG old_lost = ice_lost, old_actions = ice_actions;
    g_phys_step_ptr = &step;
    g_on[G_CORE] = g_trace_log = g_event_log = g_log_on = 1;
    bad |= test_ice_axle();
    uintptr_t action[12] = { 0 };
    action[9] = 1;
    float stack[64] = { 0 }, one = 1, zero = 0;
    stack[0xe0 / 4] = 2;
    stack[0x54 / 4] = 1;
    uintptr_t frame = (uintptr_t)stack;
    IceSlot *slot = ice_slot(frame);
    int prev_solo = ice_solo, prev50 = ice50_armed;
    ice_solo = ice50_armed = 1;
    ice_hook(0, b, frame, (uintptr_t)action);
    bad |= slot->owner != 0;
    ice50_armed = 0;
    ice_hook(0, b, frame, (uintptr_t)action);
    ice_hook(1, b, frame, ((uintptr_t)ice_bits(one) << 32) | 1);
    bad |= slot->data.d != 1 || slot->data.step != 17;
    for (unsigned i = 2; i <= 5; i++) {
        memcpy((void *)(b + (i < 4 ? 0x230 : 0x240)), i % 2 ? &zero : &one, 4);
        ice_hook(i, b, frame, ice_bits(one));
    }
    bad |= ice_reset(&slot->data, 0) != 1 || ice_reset(&slot->data, 2) != 1;
    ice_hook(6, b, frame, 0);
    bad |= slot->owner != 0 || ice_lost != old_lost;
    ice_hook(0, b, frame, (uintptr_t)action);
    ice_hook(1, b, frame, 0);
    ice_hook(6, b, frame, 0);
    bad |= slot->owner != 0 || ice_lost != old_lost;
    ice_hook(0, b, frame, (uintptr_t)action);
    ice_hook(6, b, frame, 0);
    bad |= slot->owner != 0 || ice_lost != old_lost + 1;
    g_on[G_CORE] = old_core;
    g_trace_log = old_trace;
    g_event_log = old_event;
    g_log_on = old_log;
    g_phys_step_ptr = old_step;
    ice_lost = old_lost;
    ice_actions = old_actions;
    ice_solo = prev_solo;
    ice50_armed = prev50;
    LONG old_thinned = ice_thinned;
    bad |= !ice_take(b, 1, 2, 1, 5, 0, 1) || ice_take(b, 1, 2, 1, 5, 0, 2) || !ice_take(b, 1, 2, 1, 5, 1, 3) ||
           ice_take(b, 1, 2, 1, 5, 1, 4) || !ice_take(b, 1, 2, 1, 6, 1, 5) || !ice_take(b, 1, 2, 2, 6, 1, 6) ||
           !ice_take(b, 1, 2, 1, 6, 1, 29);
    bad |= !ice_take(b, 1, 0, 0, 6, 1, 1) || ice_take(b, 1, 0, 0, 6, 1, 120) || !ice_take(b, 1, 0, 0, 6, 1, 121);
    ice_thinned = old_thinned;
    bad |= test_ice_write();
    bad |= test_ice_bearing();
    printf("  [Ice] identity, depth, velocity snapshots: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
