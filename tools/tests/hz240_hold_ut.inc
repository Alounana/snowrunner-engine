static int test_ice_hold(void *idle, uintptr_t plant, uintptr_t manager, uintptr_t rec)
{
    IceEdgeFrame frame = { .world = 1, .step = 8, .count = 2, .centers = { { 0, 0 }, { 10, 2 } } };
    if (ice_edge_nearest(&frame, 1, 10, 13.0f, 2) != 1 || ice_edge_nearest(&frame, 1, 10, 13.01f, 2) != -1 ||
        ice_edge_nearest(&frame, 2, 8, 0, 0) != -1 || ice_edge_nearest(&frame, 1, 11, 0, 0) != -1)
        return 1;
    int diag = g_ice_diagnostic, restore = g_ice_refreeze;
    int bearing = g_ice_bearing;
    g_ice_diagnostic = g_ice_refreeze = g_ice_bearing = 0;
    ice_hold_armed = 1;
    SrIceFrame f = { .truck = plant, .chassis = manager, .rear = -4, .front = 1, .x = 16, .invalid = 1 };
    int bad = ice_publish(&f) != 0;
    IceActive plan = { .hz = 240, .ticks = 23, .dx = -1 };
    float origin[3] = { 0 }, out[3];
    ice_push = ice_sink = 1;
    bad |= ice_action_plan(&plan, 1, origin, out);
    ++plan.ticks;
    bad |= !ice_action_plan(&plan, 2, origin, out) || out[0] >= 0 || out[1] != 0;
    bad |= !ice_action_plan(&plan, 2, origin, out) || plan.writes != 1;
    plan.writes = 80;
    bad |= !ice_action_plan(&plan, 3, origin, out) || out[0] != 0 || out[1] >= 0;
    origin[1] = -.5f;
    bad |= ice_action_plan(&plan, 4, origin, out);
    ice_push = ice_sink = 0;
    bad |= ice_idle_test(idle, plant, manager, rec) != -1;
    uintptr_t body[80] = { 0 }, fixed[80] = { 0 }, world[10] = { 0 }, ci[14] = { 0 }, props[] = { 112, plant };
    world[7] = (uintptr_t)fixed;
    body[2] = fixed[2] = (uintptr_t)world;
    fixed[44] = 5;
    ((unsigned *)body)[19] = 5;
    body[23] = (uintptr_t)props;
    body[24] = 1;
    ci[2] = body[37] = (uintptr_t)world;
    ci[3] = (uintptr_t)props;
    ci[5] = (uintptr_t)body;
    ci[6] = (uintptr_t)fixed;
    ice_edge_frame = (IceEdgeFrame){ .step = ice_step(), .world = body[2], .count = 1 };
    bad |= ice_edge_wheel(ci[3], (uintptr_t)ci, ice_step(), NULL) != -1;
    ((unsigned char *)plant)[25] = 0;
    bad |= ice_edge_wheel(ci[3], (uintptr_t)ci, ice_step(), NULL) != 0;
    int old_log = g_log_on, old_trace = g_trace_log, old_event = g_event_log, old_break = g_on[G_BREAKABLE];
    int keep = g_ice_keep_horizontal;
    g_ice_keep_horizontal = 0;
    g_log_on = g_trace_log = g_event_log = g_on[G_BREAKABLE] = ice_life_armed = ice_crush = 1;
    g_ice_diagnostic = 2;
    ice_action_world = body[2];
    ice_action_truck = plant;
    IceActive *action = ice_action_slot((uintptr_t)body);
    *action = (IceActive){ .gen = 1,
                           .body = (uintptr_t)body,
                           .plant = plant,
                           .ci = (uintptr_t)ci,
                           .world = body[2],
                           .truck = plant,
                           .layer = 5,
                           .step = 100,
                           .ticks = 119,
                           .hz = 240 };
    bad |= ice_active_break(ci[3], (uintptr_t)ci, 100, 240);
    action->ticks++;
    bad |= ice_active_break(ci[3], (uintptr_t)ci, 102, 240);
    bad |= !ice_active_break(ci[3], (uintptr_t)ci, 101, 240);
    bad |= ice_active_break(ci[3], (uintptr_t)ci, 101, 240);
    ice_wide = ice_push = ice_sink = 1;
    ice_wide_pose = (IceWidePose){ .count = 1, .step = 100, .hz = 240, .fx = 1, .centers = { { 7.01f, 0 } } };
    action->ticks = action->fired = 0;
    bad |= ice_active_break(ci[3], (uintptr_t)ci, 100, 240);
    ice_wide_pose.centers[0][0] = 7;
    bad |= ice_active_break(ci[3], (uintptr_t)ci, 103, 240);
    bad |= !ice_active_break(ci[3], (uintptr_t)ci, 102, 240);
    bad |= ice_active_break(ci[3], (uintptr_t)ci, 102, 240);
    float pos[3] = { 3, 0, 0 };
    bad |= ice_wide_target(action, (uintptr_t)body, plant, body[2] + 1, 102, 6, pos);
    bad |= ice_wide_target(action, (uintptr_t)body, plant + 1, body[2], 102, 6, pos);
    pos[1] = 3;
    bad |= ice_wide_target(action, (uintptr_t)body, plant, body[2], 102, 6, pos);
    pos[1] = 0;
    bad |= !ice_wide_target(action, (uintptr_t)body, plant, body[2], 102, 6, pos);
    bad |= !ice_action_plan(action, 102, pos, out) || out[2] != -3.f;
    action->writes = 30;
    bad |= !ice_action_plan(action, 103, pos, out) || out[1] != -1.8f;
    ice_wide_pose = (IceWidePose){ 0 };
    ice_wide = ice_push = ice_sink = 0;
    *action = (IceActive){ 0 };
    ice_action_world = ice_action_truck = ice_life_armed = ice_crush = 0;
    g_ice_keep_horizontal = keep;
    g_log_on = old_log;
    g_trace_log = old_trace;
    g_event_log = old_event;
    g_on[G_BREAKABLE] = old_break;
    g_ice_diagnostic = 0;
    ice_edge_armed = 1;
    bad |= fabsf(breakable_eval_hook_impl(props, 2500.f, 100.f, (uintptr_t)ci) - 35.f) > .01f;
    ice_edge_armed = 0;
    ci[2] = 0;
    bad |= ice_edge_wheel(ci[3], (uintptr_t)ci, ice_step(), NULL) != -1;
    ice_edge_frame = (IceEdgeFrame){ 0 };
    ((unsigned char *)plant)[25] = 1;
    bad |= ice_restore_hook(plant, manager, rec, ICE_POSE) != 0;
    bad |= ice_restore_hook(plant, manager, rec, ICE_LIST) != 0;
    f.x = 16.01f;
    ice_publish(&f);
    bad |= ice_idle_test(idle, plant, manager, rec) != 1;
    f.x = 0;
    ice_publish(&f);
    ice_hold_pose.step -= 3;
    bad |= ice_hold_idle(plant, manager, rec);
    ice_publish(&f);
    ice_hold_pose.world++;
    bad |= ice_hold_idle(plant, manager, rec);
    ice_publish(&f);
    ice_solo = 0;
    bad |= ice_hold_idle(plant, manager, rec);
    ice_solo = 1;
    ((unsigned char *)plant)[25] = 0;
    bad |= ice_idle_test(idle, plant, manager, rec) != 1;
    ((unsigned char *)plant)[25] = 1;
    f.chassis = 0;
    ice_publish(&f);
    bad |= ice_hold_idle(plant, manager, rec);
    ice_hold_armed = 0;
    g_ice_diagnostic = diag;
    g_ice_refreeze = restore;
    g_ice_bearing = bearing;
    return bad;
}
