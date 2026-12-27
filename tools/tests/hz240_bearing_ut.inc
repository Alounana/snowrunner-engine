#include "hz240_mud_ut.inc"
/* Simulate native branches, including Win64 entry stacks. */
__attribute__((naked)) static int ice_idle_test(void *entry, uintptr_t plant, uintptr_t manager, uintptr_t record)
{
    __asm__ volatile("push %r12\n push %r13\n sub $40,%rsp\n mov %r9,%r12\n mov %r8,%r13\n"
                     "mov %rdx,%rax\n xor %r11d,%r11d\n jmp *%rcx\n");
}
__attribute__((naked)) static void ice_rearm_ret(void)
{
    __asm__ volatile("mov $1,%eax\n add $40,%rsp\n pop %r13\n pop %r12\n ret\n");
}
__attribute__((naked)) static void ice_keep_ret(void)
{
    __asm__ volatile("movzbl %al,%eax\n sub $1,%eax\n add $40,%rsp\n pop %r13\n pop %r12\n ret\n");
}

/* Enter pose/list/motion with a real slot and live nonvolatile registers. */
__attribute__((naked)) static int ice_slot_test(void *entry, uintptr_t *slot, uintptr_t manager, uintptr_t record)
{
    __asm__ volatile("push %r12\n push %r13\n push %r14\n push %r15\n push %rsi\n sub $32,%rsp\n"
                     "mov %rdx,%r14\n mov %rdx,%r15\n xor %esi,%esi\n mov %r8,%r13\n mov %r9,%r12\n"
                     "xor %r9d,%r9d\n jmp *%rcx\n");
}
__attribute__((naked)) static void ice_slot_yes(void)
{
    __asm__ volatile("mov $1,%eax\n add $32,%rsp\n pop %rsi\n pop %r15\n pop %r14\n pop %r13\n pop %r12\n ret\n");
}
__attribute__((naked)) static void ice_slot_no(void)
{
    __asm__ volatile("xor %eax,%eax\n add $32,%rsp\n pop %rsi\n pop %r15\n pop %r14\n pop %r13\n pop %r12\n ret\n");
}
__attribute__((naked)) static int ice_unload_test(void *entry, uintptr_t *slot, uintptr_t manager, uintptr_t record)
{
    __asm__ volatile("push %r12\n push %r13\n push %r14\n push %r15\n push %rdi\n push %rbp\n sub $136,%rsp\n"
                     "mov %rsp,%rbp\n mov %rdx,%r15\n mov %r8,%rdi\n mov %r9,%r13\n mov (%rdx),%rax\n"
                     "mov %rax,112(%rbp)\n mov $1,%r14d\n mov $1,%r12d\n jmp *%rcx\n");
}
__attribute__((naked)) static void ice_unload_ret(void)
{
    __asm__ volatile("mov %r12d,%eax\n add $136,%rsp\n pop %rbp\n pop %rdi\n pop %r15\n pop %r14\n pop %r13\n pop %r12\n ret\n");
}

/* Supply the native D52670 registers. The ordinary exit must still
 * return the original byte count in RCX. */
__attribute__((naked)) static int ice_replay_test(void *entry, uintptr_t *slot, uintptr_t manager, uintptr_t *node)
{
    __asm__ volatile("push %rsi\n push %r13\n push %rbx\n sub $32,%rsp\n mov %rdx,%rsi\n"
                     "mov %r8,%r13\n mov %r9,%rbx\n jmp *%rcx\n");
}
__attribute__((naked)) static void ice_replay_old(void)
{
    __asm__ volatile("mov %ecx,%eax\n add $32,%rsp\n pop %rbx\n pop %r13\n pop %rsi\n ret\n");
}
__attribute__((naked)) static void ice_replay_new(void)
{
    __asm__ volatile("xor %eax,%eax\n add $32,%rsp\n pop %rbx\n pop %r13\n pop %rsi\n ret\n");
}

/* D52350 has an outgoing call frame, a slot in RSI (or R14+RSI),
 * manager in R13 and the creation result in RAX. */
__attribute__((naked)) static uintptr_t ice_life_test(void *entry, uintptr_t *slot, uintptr_t manager, uintptr_t plant)
{
    __asm__ volatile("push %rsi\n push %r13\n push %r14\n push %r15\n push %rdi\n sub $48,%rsp\n"
                     "mov %rdx,%rsi\n mov %r8,%r13\n xor %r14d,%r14d\n xor %r15d,%r15d\n"
                     "mov $123,%edi\n movq $0,40(%rsp)\n mov %r9,%rax\n jmp *%rcx\n");
}
#define ICE_LIFE_RETURN "add $48,%rsp\n pop %rdi\n pop %r15\n pop %r14\n pop %r13\n pop %rsi\n ret\n"
__attribute__((naked)) static void ice_retired_ret(void)
{
    __asm__ volatile("mov 40(%rsp),%rax\n" ICE_LIFE_RETURN);
}
__attribute__((naked)) static void ice_created_ret(void)
{
    __asm__ volatile("setnz %cl\n test %rax,%rax\n setnz %dl\n cmp %cl,%dl\n je 1f\n mov $1,%rax\n1:\n" ICE_LIFE_RETURN);
}
__attribute__((naked)) static void ice_replayed_ret(void)
{
    __asm__ volatile("add %r14,%rax\n" ICE_LIFE_RETURN);
}
#undef ICE_LIFE_RETURN

/* Call replacements must invoke the original once, at the original
 * stack depth, and leave its entire result intact for the caller. */
__attribute__((naked)) static uintptr_t ice_result_enter(void *entry)
{
    __asm__ volatile("sub $56,%rsp\n movq $23,32(%rsp)\n movq $42,40(%rsp)\n jmp *%rcx\n");
}
__attribute__((naked)) static uintptr_t ice_result_native(void)
{
    __asm__ volatile("mov 40(%rsp),%rax\n shl $32,%rax\n add 48(%rsp),%rax\n ret\n");
}
__attribute__((naked)) static void ice_result_return(void)
{
    __asm__ volatile("add $56,%rsp\n ret\n");
}

/* Player flag must be tested before the original skip. */
__attribute__((naked)) static int ice_box_enter(void *entry, float *box, uintptr_t truck)
{
    __asm__ volatile("push %rsi\n sub $144,%rsp\n mov %rdx,48(%rsp)\n mov %r8,%rsi\n jmp *%rcx\n");
}
__attribute__((naked)) static void ice_box_original(void)
{
    __asm__ volatile("add $144,%rsp\n pop %rsi\n ret\n");
}
__attribute__((naked)) static void ice_box_return(void)
{
    __asm__ volatile("mov 48(%rsp),%rdx\n movups 112(%rsp),%xmm0\n movups %xmm0,(%rdx)\n"
                     "mov $1,%eax\n add $144,%rsp\n pop %rsi\n ret\n");
}

__attribute__((naked)) static unsigned ice_imprint_enter(void *entry, void *manager, uintptr_t rec, void *brand)
{
    __asm__ volatile("push %r13\n push %r14\n push %r15\n mov %rdx,%r13\n mov %r8,%r14\n"
                     "mov %r9,%r15\n mov $1,%r9b\n jmp *%rcx\n");
}
__attribute__((naked)) static void ice_imprint_return(void)
{
    __asm__ volatile("movzbl %r9b,%eax\n shl $8,%eax\n or %r8d,%eax\n pop %r15\n pop %r14\n pop %r13\n ret\n");
}

#include "hz240_hold_ut.inc"
static int test_ice_rebuild(void)
{
    Locate loc = { 0 };
    HzMem m = { 0 };
    if (!alloc_hz_mem((unsigned char *)(void *)GetModuleHandleW(NULL), &loc, &m)) return 1;
    int bad = 0;
    unsigned char *c = m.code;
    void *idle = emit_cave(&c, m.code + m.code_cap, CAVE_ICE_IDLE, &m, (void *)ice_rearm_ret, (void *)ice_keep_ret, &bad);
    void *pose = emit_cave(&c, m.code + m.code_cap, CAVE_ICE_POSE, &m, (void *)ice_slot_no, (void *)ice_slot_yes, &bad);
    void *list = emit_cave(&c, m.code + m.code_cap, CAVE_ICE_LIST, &m, (void *)ice_slot_no, (void *)ice_slot_yes, &bad);
    void *motion = emit_cave(&c, m.code + m.code_cap, CAVE_ICE_MOTION, &m, (void *)ice_slot_yes, (void *)ice_slot_no, &bad);
    void *unload = emit_cave(&c, m.code + m.code_cap, CAVE_ICE_UNLOAD, &m, (void *)ice_unload_ret, (void *)ice_unload_ret, &bad);
    void *replay = emit_cave(&c, m.code + m.code_cap, CAVE_ICE_REPLAY, &m, (void *)ice_replay_old, (void *)ice_replay_new, &bad);
    void *retired = emit_cave(&c, m.code + m.code_cap, CAVE_ICE_RETIRED, &m, (void *)ice_retired_ret, NULL, &bad);
    void *created = emit_cave(&c, m.code + m.code_cap, CAVE_ICE_CREATED, &m, (void *)ice_created_ret, NULL, &bad);
    void *replayed = emit_cave(&c, m.code + m.code_cap, CAVE_ICE_REPLAYED, &m, (void *)ice_replayed_ret, NULL, &bad);
    void *show = emit_cave(&c, m.code+m.code_cap,CAVE_ICE_SHOW,&m,(void *)ice_result_return,(void *)ice_result_native,&bad);
    void *removed = emit_cave(&c, m.code+m.code_cap,CAVE_ICE_REMOVED,&m,(void *)ice_result_return,(void *)ice_result_native,&bad);
    void *area = emit_cave(&c, m.code + m.code_cap, CAVE_ICE_NEAR, &m, (void *)ice_box_original, (void *)ice_box_return, &bad);
    void *imprint = emit_cave(&c, m.code + m.code_cap, CAVE_ICE_IMPRINT, &m, (void *)ice_imprint_return, NULL, &bad);
    if (!imprint || !area || !show || !removed || !retired || !created || !replayed || !replay || !idle || !pose || !list || !motion || !unload || bad || !protect_hz_code_rx(&m)) {
        free_hz_mem(&m);
        return 1;
    }
    bad |= ice_result_enter(show) != ((23ULL << 32) | 42);
    bad |= ice_result_enter(removed) != ((23ULL << 32) | 42);
    uintptr_t terrain[84] = { 0 }, manager[42] = { 0 }, brand[52] = { 0 }, plant[4] = { 0 }, record[16] = { 0 };
    uintptr_t brands[] = { (uintptr_t)brand };
    uintptr_t rec = (uintptr_t)(record + 8);
    terrain[80] = (uintptr_t)brands;
    terrain[81] = 1;
    brand[5] = plant[2] = (uintptr_t)manager;
    ((unsigned char *)brand)[413] = 1;
    manager[41] = (uintptr_t)terrain;
    manager[12] = 3;
    manager[13] = 15;
    memcpy(manager + 10, "Ice", 4);
    unsigned char *flags = (unsigned char *)manager, *state = (unsigned char *)plant;
    flags[66] = state[25] = 1;
    int old_idle = g_ice_refreeze;
    g_ice_refreeze = 1;
    bad |= ice_idle_test(idle, (uintptr_t)plant, (uintptr_t)manager, rec) != -1;
    uintptr_t slot[24] = { [3] = (uintptr_t)plant };
    bad |= !ice_slot_test(list, slot, (uintptr_t)manager, rec);
    bad |= ice_unload_test(unload, slot, (uintptr_t)manager, rec);
    slot[0] = 1;
    bad |= !ice_unload_test(unload, slot, (uintptr_t)manager, rec);
    state[25] = 0;
    bad |= ice_idle_test(idle, (uintptr_t)plant, (uintptr_t)manager, rec) != 1;
    state[25] = 1;
    flags[66] = 0;
    int old_guard = g_ice_near_guard;
    unsigned player[480] = {0};
    g_ice_near_guard = 1;
    ice_bridge.pose = (IcePose){ .world = 1, .truck = (uintptr_t)player, .step = ice_step(), .front = 4, .rear = -4 };
    ((unsigned char *)rec)[2] = 8;
    bad |= test_ice_hold(idle, (uintptr_t)plant, (uintptr_t)manager, rec);
    int old_imprint = g_ice_no_imprint;
    for (int i = 0; i < 9; ++i) {
        g_ice_no_imprint = i != 1;
        g_ice_refreeze = i != 2;
        ice_solo = i != 3;
        flags[67] = i == 4;
        flags[80] = i == 5 ? 'X' : 'I';
        ((unsigned char *)rec)[2] = i == 6 ? 0 : 8;
        unsigned char raw = i == 7 ? 0 : i == 8 ? 2 : 1;
        ((unsigned char *)brand)[412] = raw;
        bad |= ice_imprint_enter(imprint, manager, rec, brand) != 256u + (i ? raw : 0);
        bad |= ((unsigned char *)brand)[412] != raw;
    }
    g_ice_no_imprint = old_imprint;
    ((unsigned char *)brand)[412] = 0;
    *(float *)(rec + 24) = -9;
    bad |= !ice_slot_test(pose, slot, (uintptr_t)manager, rec);
    float box[] = { -5, -5, 5, 5 };
    player[0x768/4] = 4;
    bad |= ice_box_enter(area, box, (uintptr_t)player) != 4 || box[0] != -5;
    player[0x768/4] = 0x200;
    bad |= ice_box_enter(area, box, (uintptr_t)player) != 1 || box[0] != -9.5f || box[2] != -8.5f;
    bad |= ice_box_enter(area, box, (uintptr_t)player) != 0x200;
    *(float *)(rec + 24) = 0;
    ((unsigned char *)rec)[2] = 0;
    g_ice_near_guard = 0;
    uintptr_t model[76] = { 0 }, initial[4] = { 0 }, saved[8] = { 0 }, rigid[80] = { 0 };
    uintptr_t body = (uintptr_t)rigid, constraint = (uintptr_t)initial, props[] = { 112, (uintptr_t)plant };
    uintptr_t node[7] = { [4] = rec, [5] = (uintptr_t)saved, [6] = (uintptr_t)(saved + 8) };
    slot[0] = rec;
    plant[0] = (uintptr_t)model;
    state[25] = 0;
    record[15] = (uintptr_t)initial;
    ((unsigned char *)rec)[2] = 8;
    model[64] = (uintptr_t)&constraint;
    model[65] = model[64] + 8;
    model[73] = (uintptr_t)&body;
    model[74] = model[73] + 8;
    rigid[23] = (uintptr_t)props;
    rigid[24] = 1;
    ((unsigned char *)rigid)[76] = 5;
    saved[6] = 123;
    bad |= !ice_slot_test(pose, slot, (uintptr_t)manager, rec);
    bad |= ice_replay_test(replay, slot, (uintptr_t)manager, node) != 0 || saved[6] != 123;
    bad |= ice_life_test(created, slot, (uintptr_t)manager, 0) != 0 || slot[3] != 0;
    bad |= ice_life_test(retired, slot, (uintptr_t)manager, 0) != 123;
    bad |= ice_life_test(created, slot, (uintptr_t)manager, (uintptr_t)plant) != (uintptr_t)plant ||
           slot[3] != (uintptr_t)plant;
    bad |= ice_life_test(replayed, slot, (uintptr_t)manager, 0) != (uintptr_t)plant + 1;
    /* Every byte in the old 24-byte comparison, including both sides
     * of each ignored interval. Also reject a mixed pose + fade change. */
    for (unsigned i = 0; i < 24; ++i) {
        unsigned char *b = (unsigned char *)initial + i;
        *b = 1;
        unsigned mask = i < 12 ? ICE_POS : i < 16 ? ICE_FADE : i < 20 ? ICE_ROT : i < 22 ? ICE_OTHER : ICE_SCALE;
        bad |= ice_transform_diff((uintptr_t)initial, rec) != mask;
        int ignored = mask == ICE_FADE || mask == ICE_OTHER;
        bad |= ice_replay_test(replay, slot, (uintptr_t)manager, node) != (ignored ? 0 : 64);
        *b = 0;
    }
    float fade = 0.5f, reset = 2.0f;
    memcpy((unsigned char *)initial + 12, &fade, 4);
    memcpy((void *)(rec + 36), &reset, 4);
    bad |= ice_replay_test(replay, slot, (uintptr_t)manager, node) != 0;
    ((unsigned char *)initial)[23] = 1;
    unsigned diff = 0;
    const char *reason = ice_replay_rejection((uintptr_t)slot, (uintptr_t)manager, (uintptr_t)node, &diff);
    bad |= !reason || strcmp(reason, "pose") || diff != (ICE_FADE | ICE_SCALE);
    bad |= ice_replay_test(replay, slot, (uintptr_t)manager, node) != 64;
    ((unsigned char *)initial)[23] = 0;
    node[6] += 64;
    bad |= ice_replay_test(replay, slot, (uintptr_t)manager, node) != 128;
    node[6] -= 64;
    memset((void *)(rec + 36), 0, 4);
    initial[1] = 1;
    bad |= ice_replay_test(replay, slot, (uintptr_t)manager, node) != 64;
    initial[1] = 0;
    constraint = 0;
    bad |= ice_replay_test(replay, slot, (uintptr_t)manager, node) != 64;
    constraint = (uintptr_t)initial;
    ((unsigned char *)rigid)[76] = 6;
    bad |= ice_replay_test(replay, slot, (uintptr_t)manager, node) != 64;
    ((unsigned char *)rigid)[76] = 5;
    g_ice_refreeze = 0;
    bad |= ice_replay_test(replay, slot, (uintptr_t)manager, node) != 64;
    g_ice_refreeze = 1;
    state[25] = 1;
    bad |= ice_replay_test(replay, slot, (uintptr_t)manager, node) != 64;
    flags[66] = 1;
    flags[67] = 1;
    bad |= ice_slot_test(list, slot, (uintptr_t)manager, rec);
    bad |= ice_slot_test(pose, slot, (uintptr_t)manager, rec);
    bad |= ice_idle_test(idle, (uintptr_t)plant, (uintptr_t)manager, rec);
    flags[66] = 0;
    bad |= !ice_idle_test(idle, (uintptr_t)plant, (uintptr_t)manager, rec);
    flags[66] = 1;
    flags[67] = 0;
    ice_bridge.pose = (IcePose){ .world = 1, .step = ice_step(), .front = 4, .rear = -4 };
    bad |= ice_motion_hook((uintptr_t)plant, (uintptr_t)manager, rec);
    bad |= ice_slot_test(motion, slot, (uintptr_t)manager, rec);
    /* Empty phantom: neither retire nor rearm under the truck. */
    ice_bridge.pose.x = 16;
    bad |= ice_idle_test(idle, (uintptr_t)plant, (uintptr_t)manager, rec) != -1;
    ice_bridge.pose.x = 17;
    bad |= ice_idle_test(idle, (uintptr_t)plant, (uintptr_t)manager, rec) != 1;
    ice_bridge.pose.world = 2;
    bad |= ice_idle_test(idle, (uintptr_t)plant, (uintptr_t)manager, rec) != -1;
    ice_bridge.pose.world = 1;
    bad |= !ice_slot_test(motion, slot, (uintptr_t)manager, rec);
    bad |= !ice_motion_hook((uintptr_t)plant, (uintptr_t)manager, rec);
    ice_bridge.pose.step -= 3;
    bad |= ice_idle_test(idle, (uintptr_t)plant, (uintptr_t)manager, rec) != -1;
    bad |= ice_motion_hook((uintptr_t)plant, (uintptr_t)manager, rec);
    state[26] = 1;
    bad |= ice_idle_test(idle, (uintptr_t)plant, (uintptr_t)manager, rec);
    state[26] = 0;
    manager[12] = 4;
    bad |= ice_idle_test(idle, (uintptr_t)plant, (uintptr_t)manager, rec);
    manager[12] = 3;
    g_ice_refreeze = 0;
    bad |= ice_idle_test(idle, (uintptr_t)plant, (uintptr_t)manager, rec);
    state[25] = 0;
    bad |= !ice_idle_test(idle, (uintptr_t)plant, (uintptr_t)manager, rec);
    g_ice_near_guard = old_guard;
    g_ice_refreeze = old_idle;
    free_hz_mem(&m);
    return bad;
}

static unsigned ice_release_count;
static __int64 ice_fake_release(uintptr_t key, uintptr_t ci, unsigned char value, float j)
{
    if (ci && key && value == 1 && j == 0) ice_release_count++;
    return 0;
}

#include "hz240_life_ut.inc"
static int test_ice_bearing(void)
{
    if (test_ice_life()) return 1;
    int breaks = g_on[G_BREAKABLE];
    g_on[G_BREAKABLE] = 1;
    int core = g_on[G_CORE], solo = ice_solo, log = g_log_on, mode = g_ice_bearing, hz = g_physics_hz;
    float scale = g_breakable_scale;
    volatile unsigned *prev = g_phys_step_ptr;
    IceNativeBreak setter = ice_native_break;
    unsigned step = 20284;
    RuntimeState runtime = { .phys_step = 20275, .world_ptr = 1 };
    g_phys_step_ptr = &runtime.phys_step;
    ice_solo = g_on[G_CORE] = g_ice_bearing = 1;
    g_log_on = 0;
    g_physics_hz = 240;
    g_breakable_scale = 1;
    ice_native_break = ice_fake_release;
    ice_release_count = 0;
    int bad = test_ice_rebuild() | test_mud_trace();
    IceModelSample previousVisual = {0}, visual = {.record = 11, .plant = 22, .body = 33};
    bad |= ice_model_update(&previousVisual, &visual, 0);
    bad |= !ice_model_update(&previousVisual, &visual, 1) || !ice_model_update(&previousVisual, &visual, 0);
    visual.rows[13] = .01f;
    bad |= ice_model_update(&previousVisual, &visual, 0);
    visual.rows[13] = -.6f;
    bad |= !ice_model_update(&previousVisual, &visual, 0);
    visual.mask = 1;
    bad |= !ice_model_update(&previousVisual, &visual, 0);
    visual.body++;
    bad |= ice_model_update(&previousVisual, &visual, 0);
    visual.body--;
    visual.rows[1] = .5f;
    bad |= !ice_model_update(&previousVisual, &visual, 0);
    visual.pos[1] = -1;
    bad |= !ice_model_update(&previousVisual, &visual, 0);
    visual.pos[1] = -2;
    bad |= ice_model_update(&previousVisual, &visual, 0);
    int guard = g_ice_near_guard, refreeze = g_ice_refreeze;
    g_ice_near_guard = g_ice_refreeze = 1;
    float map[9] = { [6] = -8, [8] = 10 };
    for (unsigned k = 0; k < 8; ++k) {
        ice_bridge.pose = (IcePose){ .world = 1, .truck = 77, .step = ice_step(), .front = 4, .rear = -4 };
        float box[] = { -5, -5, 6, 6 };
        ice_near_note((uintptr_t)map);
        ice_near_hook(box, 88);
        bad |= box[0] != -5 || box[3] != 6;
        if (k == 1) ice_bridge.pose.x = 30;
        if (k == 2) ++ice_bridge.generation;
        if (k == 3) ice_bridge.pose.step -= 3;
        if (k == 4) ice_bridge.pose.world = 2;
        if (k == 5) g_ice_near_guard = 0;
        if (k == 6) g_ice_refreeze = 0;
        if (k == 7) ice_solo = 0;
        ice_near_hook(box, 77);
        bad |= box[0] != (k ? -5 : -8.5f) || box[3] != (k ? 6 : 10.5f) || ice_near.count;
        ice_solo = g_ice_near_guard = g_ice_refreeze = 1;
    }
    g_ice_near_guard = guard;
    g_ice_refreeze = refreeze;
    int old_diag = g_ice_diagnostic;
    for (int mode_id = 0; mode_id <= 4; ++mode_id) {
        g_ice_diagnostic = mode_id;
        unsigned mask = ice_diag_on(1) | (ice_diag_on(2) << 1) | (ice_diag_on(3) << 2);
        bad |= mask != (mode_id == 4 ? 7u : mode_id ? 1u << (mode_id - 1) : 0u);
    }
    g_ice_diagnostic = old_diag;
    /* Return crossing, step 99912: a solved upward force at positive gap. */
    bad |= !sr_ice_touch_valid(0, .00837f, 1, 21.94f);
    bad |= sr_ice_touch_valid(0, .00837f, 1, 0) || sr_ice_touch_valid(1, .00837f, 1, 22);
    bad |= sr_ice_touch_valid(0, .031f, 1, 22) || sr_ice_touch_valid(0, .02279f, .564f, 80);
    bad |= sr_ice_touch_valid(8, -.01f, 1, 22) || sr_ice_touch_valid(0, .005f, 1, NAN);
    bad |= !sr_ice_touch_valid(1, -.01f, 1, 0);
    IcePose pose = { .world = 1, .fx = 1, .front = 4, .rear = -4, .width = 1, .speed = 9, .step = step };
    IcePending s = { .hz = 240, .first = step, .last = step, .x = 3 };
    bad |= ice_rule(&s, &pose, step, .26f, 1) != ICE_HOLD;
    float first = s.fatigue;
    bad |= ice_rule(&s, &pose, step, .26f, 0) != ICE_HOLD || s.fatigue != first;
    pose.speed = -9;
    pose.x = -4;
    bad |= ice_rule(&s, &pose, step, 0, 0) != ICE_LEAVE;
    pose.x = pose.speed = 0;
    bad |= ice_rule(&s, &pose, step, .25f, 0) != ICE_PRESS;
    pose.speed = -2;
    bad |= ice_rule(&s, &pose, step, .25f, 1) != ICE_PRESS;
    pose.speed = 3;
    int result = 0;
    for (unsigned i = 1; i < 240; i++) {
        pose.step = step + i;
        result = ice_rule(&s, &pose, pose.step, .25f, 0);
        if (result != ICE_HOLD) break;
    }
    bad |= result != ICE_PRESS;
    pose.step = step;
    pose.speed = 9;
    uintptr_t data[16] = { 0 }, ci[16] = { 0 }, body[80] = { 0 }, other[80] = { 0 };
    uintptr_t plant[5] = { 0 }, desc[16] = { 0 }, props[4] = { 112, (uintptr_t)plant, 119, 0 };
    ci[3] = (uintptr_t)data;
    ci[5] = (uintptr_t)body;
    ci[6] = (uintptr_t)other;
    body[0xb8 / 8] = (uintptr_t)props;
    body[0xc0 / 8] = 1;
    ((unsigned char *)body)[0x4c] = 5;
    plant[2] = (uintptr_t)desc;
    desc[12] = 3;
    desc[13] = 15;
    memcpy(desc + 10, "Ice", 4);
    memset(&ice_bridge, 0, sizeof ice_bridge);
    runtime.phys_step = step;
    ice_bridge.pose = pose;
    int cancel = g_ice_cancel_drag;
    g_ice_cancel_drag = 1;
    SrIceFrame drag = { .truck = 77, .chassis = 78, .count = 2, .drag_limit = 90, .speed = 9,
                        .touches = { { .body = ci[5], .normal_jf = -80 }, { .body = ci[5], .normal_jf = 30 } } };
    bad |= ice_publish(&drag) != 50 || ice_publish(&drag) != 0;
    ++runtime.phys_step;
    drag.speed = -9;
    bad |= ice_publish(&drag) != 0;
    ++runtime.phys_step;
    drag.touches[0].normal_jf = 100;
    bad |= ice_publish(&drag) != 90;
    ++runtime.phys_step;
    body[0xc0 / 8] = 2;
    bad |= ice_publish(&drag) != 0;
    body[0xc0 / 8] = 1;
    ++runtime.phys_step;
    g_ice_cancel_drag = 0;
    bad |= ice_publish(&drag) != 0;
    g_ice_cancel_drag = cancel;
    memset(&ice_bridge, 0, sizeof ice_bridge);
    runtime.phys_step = step;
    ice_bridge.pose = pose;
    /* Two distinct live constraints, same input, only slot occupancy differs. */
    static uintptr_t arena[8192];
    uintptr_t candidate = (uintptr_t)arena, collision = 0;
    for (unsigned i = 8; i+7 < 8192; i+=2) {
        if (((ice_hash(candidate) ^ ice_hash((uintptr_t)&arena[i])) & 2047) == 0) {
            collision = (uintptr_t)&arena[i];
            break;
        }
    }
    bad |= !collision;
    if (collision) {
        memcpy(arena, ci, 7*sizeof(uintptr_t));
        ice_bridge.feet[ice_hash(ci[5])&1023] = (IceFoot){ .body=ci[5], .plant=(uintptr_t)plant, .step=step, .x=3 };
        for (unsigned i=0;i<2;++i) {
            uintptr_t rival = i ? collision : candidate + 64;
            memcpy((void *)rival, ci, 7*sizeof(uintptr_t));
            memset(ice_bridge.pending,0,sizeof ice_bridge.pending);
            bad |= ice_decide(ci[3],rival,step,240,110,100,1)!=ICE_HOLD;
            bad |= ice_decide(ci[3],candidate,step,240,110,100,1)!=(i ? ICE_UNKNOWN : ICE_HOLD);
            IcePending *slot=&ice_bridge.pending[ice_hash(candidate)&2047];
            bad |= slot->ci != (i ? rival : candidate);
            if (i) {
                bad |= strcmp(ice_reason(ICE_UNKNOWN,0,0,1,rival,candidate,(IceFoot){0},ci[5],pose,step),"occupied");
                pose.step=step+3;
                ice_bridge.pose=pose;
                bad |= ice_decide(ci[3],candidate,step+3,240,110,100,1)!=ICE_HOLD;
                pose.step=step;
            }
        }
        memset(&ice_bridge,0,sizeof ice_bridge);
        ice_bridge.pose=pose;
    }
    /* Historical over-limit samples alone cannot provide the current footprint. */
    bad |= breakable_eval_hook_impl(data, 12100, 100, (uintptr_t)ci) >= 1e17f;
    SrIceFrame sample = { .truck = 11, .chassis = 12, .fx = 1, .front = 4, .rear = -4, .width = 1,
                          .speed = 9, .count = 1, .touches = { { ci[5], { 3,0,0 }, 1, 0, 0, 123, 0 } } };
    for (unsigned tick = 20275; tick <= step; ++tick) {
        runtime.phys_step = tick;
        ice_publish(&sample);
        sample.count = 0;
    }
    bad |= breakable_eval_hook_impl(data, 12100, 100, (uintptr_t)ci) < 1e17f;
    for (unsigned i = 1; i <= 300; ++i) {
        runtime.phys_step = ++step;
        sample.x = 9.f * i / 240;
        ice_publish(&sample);
        breakable_eval_hook_impl(data, 0, 100, (uintptr_t)ci);
        if (i <= 253) bad |= ice_release_count != 0;
    }
    bad |= ice_release_count != 1;
    {
        uintptr_t listener[24] = { 0 }, wheel[56] = { 0 }, point[4] = { 0 };
        uintptr_t l = (uintptr_t)listener;
        listener[0x98 / 8] = (uintptr_t)wheel;
        unsigned total = ice_load_total, psi = ice_load_psi, positive = ice_load_impulse;
        int armed = ice_load_test, ground = ice_ground_enabled, restore = ice50_armed;
        ice50_armed = 1; /* ICE-50 permits both load counting and wheel grounding. */
        unsigned char *flag = (unsigned char *)wheel + 0x1a4;
        for (int k = 0; k < 18; ++k) {
            ice_ground_enabled = k != 1;
            *flag = k == 17;
            ice_load_test = k != 2;
            ice_solo = k != 3;
            ((unsigned char *)body)[0x4c] = k == 4 ? 1 : k == 0 ? 5 : 6;
            body[0xc0 / 8] = k == 5 ? 2 : 1;
            *(float *)(ci[5] + 0x88) = k == 6 ? .499f : k == 0 ? .5f : 4.f;
            *(float *)(ci[5] + 0x22c) = k == 7 ? 0 : .005f;
            *(float *)point = k == 8 ? 0 : 2;
            ((unsigned char *)point)[19] = k == 9 ? 1 : k == 10 ? 8 : 0;
            desc[12] = k == 11 ? 2 : 3;
            ice_load_contact(l, ci[5], (uintptr_t)point, k == 12 ? 0 : -.3f, k == 13 ? 0 : k == 14 ? -1 : .527f,
                             k == 15 ? 0 : k == 16 ? 1 : k == 17 ? 3 : 2);
            bad |= *flag != (k == 0 || k == 2 || k == 17);
            bad |= *(int *)(l + 0x8c) != (k ? 2 : 1) || *(int *)(l + 0x90) || *(float *)(l + 0xa8);
        }
        bad |= ice_load_total != total + 2 || ice_load_psi != psi + 13 || ice_load_impulse != positive + 8;
        ice_load_psi = psi;
        ice_load_impulse = positive;
        ice_load_total = total;
        ice_load_test = armed;
        ice_ground_enabled = ground;
        ice50_armed = restore;
        ((unsigned char *)body)[0x4c] = 5;
        *(float *)(ci[5] + 0x88) = *(float *)(ci[5] + 0x22c) = 0;
    }
    int old_assist = g_ice_drive_assist;
    g_ice_drive_assist = 1;
    bad |= !ice_drive_support(ci[5]);
    body[0xc0 / 8] = 2;
    bad |= ice_drive_support(ci[5]) || !ice_support(ci[5]);
    body[0xc0 / 8] = 1;
    ice_solo = 0;
    bad |= ice_drive_support(ci[5]);
    ice_solo = 1;
    g_ice_drive_assist = 0;
    bad |= ice_drive_support(ci[5]);
    g_ice_drive_assist = old_assist;
    bad |= !ice_support(ci[5]);
    sample.count = 1;
    sample.x = sample.speed = 0;
    sample.touches[0].depth = .065f;
    runtime.phys_step = ++step;
    ice_publish(&sample);
    breakable_eval_hook_impl(data, 0, 100, (uintptr_t)ci);
    bad |= ice_release_count != 1;
    runtime.phys_step = ++step;
    sample.touches[0].load = 10;
    ice_publish(&sample);
    breakable_eval_hook_impl(data, 0, 100, (uintptr_t)ci);
    bad |= ice_release_count != 2;
    runtime.phys_step = step + 2;
    breakable_eval_hook_impl(data, 0, 100, (uintptr_t)ci);
    bad |= ice_release_count != 2;
    ((unsigned char *)plant)[25] = 1;
    bad |= ice_support(ci[5]);
    ((unsigned char *)plant)[25] = 0;
    /* Second reported sequence, no live pose or forward speed in archived events. */
    sample.invalid = sample.count = 1;
    sample.x = 0;
    for (unsigned tick = 30323; tick <= 30445; tick++) {
        runtime.phys_step = tick;
        ice_publish(&sample);
        sample.count = 0;
        if (tick == 30325) bad |= ice_decide(ci[3], (uintptr_t)ci, tick, 240, 110, 100, 1) != ICE_UNKNOWN;
    }
    bad |= ice_release_count != 2;
    memset(&ice_bridge, 0, sizeof ice_bridge);
    ice_native_break = setter;
    g_phys_step_ptr = prev;
    g_on[G_BREAKABLE] = breaks;
    g_on[G_CORE] = core;
    ice_solo = solo;
    g_ice_bearing = mode;
    g_physics_hz = hz;
    g_breakable_scale = scale;
    g_log_on = log;
    printf("  [IceBearing] pressure, tail clearance, zero-load release, idle/replay caves: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
