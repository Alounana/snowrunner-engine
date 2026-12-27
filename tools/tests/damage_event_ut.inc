/* Simulate ProcessImpacts with a cached call site and no native truck binding.
 * Check the actual VM argument after filtering, independently of the log. */
static char damage_line[640];
static unsigned damage_lines;

static void capture_damage(int channel, int ts, const char *s, unsigned n)
{
    if (channel || !ts || n >= sizeof(damage_line)) return;
    memcpy(damage_line, s, n);
    damage_line[n] = 0;
    damage_lines++;
}

static int test_damage_events(void)
{
    TwkCfg saved = g_twk_cfg;
    uint32_t saved_pc = g_coupled_pc, name = 0, code[2] = { 0 };
    uintptr_t pool = (uintptr_t)"ProcessImpacts";
    uintptr_t fn[14] = { [8] = (uintptr_t)&name, [12] = (uintptr_t)code };
    uintptr_t caller[4] = { 0, (uintptr_t)fn, 0, 0 };
    const uint64_t integer = 1ULL << 48;
    uint64_t args[2] = { 0, integer | 1 };
    uintptr_t frame[4] = { (uintptr_t)args, 0, 0, (uintptr_t)caller };
    uintptr_t ctx[7] = { [6] = (uintptr_t)frame };
    twk_reset_runtime_state();
    g_ssl_strpool_ptr = &pool;
    g_dist_fn_desc = (uintptr_t)fn;
    g_coupled_cached = 1;
    g_coupled_pc = 0;
    g_log_on = g_event_log = g_on[G_DAMAGE] = 1;
    g_dmg = .5f;
    g_dmg_min_threshold = 10;
    g_offroad_prof = 0;
    damage_lines = 0;
    twk_set_log_sink(capture_damage);
    g_dmg_coupled_calls = 15;
    dmg_coupled_hook(ctx, (uintptr_t)fn);
    int bad = args[1] != integer || damage_lines != 1 || !strstr(damage_line, "[DmgCoupled] #16: pc=0 in=1 out=0") ||
              strstr(damage_line, "t_ms=");
    damage_recover_reset();
    args[1] = integer | 26;
    dmg_coupled_hook(ctx, (uintptr_t)fn);
    bad |= args[1] != (integer | 26) || damage_lines != 1;
    g_offroad_prof = 1;
    dmg_coupled_hook(ctx, (uintptr_t)fn);
    bad |= args[1] != (integer | 26) || damage_lines != 2 || !strstr(damage_line, "in=26 out=26") ||
           !strstr(damage_line, "truck_lo=00000000 t_ms=");
    caller[2] = 1;
    g_dmg_coupled_calls = 511;
    dmg_coupled_hook(ctx, (uintptr_t)fn);
    dmg_coupled_hook(ctx, (uintptr_t)fn);
    bad |= args[1] != (integer | 26) || damage_lines != 3 || !strstr(damage_line, "[DmgPass] #512:");
    /* Direct write path reaches a sibling method even after the filter is cached. */
    uintptr_t cls[14]={0}, obj[8]={[3]=(uintptr_t)cls};
    uintptr_t sibling[14]={[8]=(uintptr_t)&name,[9]=(uintptr_t)cls};
    uint64_t visual[4]={((uint64_t)32<<48)|(uintptr_t)obj,integer|4,0,integer|2};
    uint64_t locals[32]={0};
    pool=(uintptr_t)"AddDamageVisualInfo";
    g_diag_damage_class=(uintptr_t)cls;
    frame[0]=(uintptr_t)visual;
    caller[0]=(uintptr_t)&locals[31];
    caller[2]=1128;
    dmg_coupled_hook(ctx,(uintptr_t)sibling);
    bad |= damage_lines!=4 || !strstr(damage_line,"stage=AddDamageVisualInfo") ||
           !strstr(damage_line,"pc=1128 amount=4 target=2") || visual[1]!=(integer|4);
    unsigned char body[0x400]={0}, peer[0x400]={0}, prop[32]={0};
    float cp[8]={1,2,3,0,-1,0,0,-.02f}, j=100;
    memcpy(prop,&j,4);
    TruckFrameSnapshot sample={0};
    sample.main_body=(uintptr_t)body;
    sample.truck=(uintptr_t)obj;
    sample.fwd[0]=1;
    sample.now_ms=100;
    impact_trace_contact(&sample,32,(uintptr_t)body,(uintptr_t)peer,(uintptr_t)cp,(uintptr_t)prop,1);
    bad |= !strstr(damage_line,"[ScenePoint]") || !strstr(damage_line,"jf=-100.00") || damage_lines!=6;
    sample.now_ms+=70;
    impact_trace_finish(&sample);
    bad |= !strstr(damage_line,"state=gap");
    float x=12;
    memcpy(body+OFF_BODY_POS,&x,4);
    impact_trace_finish(&sample);
    memcpy(body+OFF_BODY_POS,cp,12);
    impact_trace_finish(&sample);
    bad |= !strstr(damage_line,"state=revisit");
    twk_set_log_sink(NULL);
    twk_reset_runtime_state();
    g_coupled_pc = saved_pc;
    g_twk_cfg = saved;
    printf("[unit] damage arguments and event budgets: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
