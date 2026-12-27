/* Replay identical native outputs independently at both wheel callbacks. */
static void __fastcall surface_native(void *listener, void *event)
{
    (void)listener;
    unsigned char *p = *(unsigned char **)((uintptr_t)event + 0x30);
    p[16] = 70;
    p[17] = 80;
    p[18] = 120;
}

static unsigned char *__fastcall surface_encode(unsigned char *out, const float *mu)
{
    /* Sentinel for the requested sqrt(1 * .90), not a Havok codec. */
    *out = fabsf(*mu - sqrtf(.90f)) < 1e-6f ? 95 : 0;
    return out;
}

static int test_static_surface(void)
{
    TwkCfg saved = g_twk_cfg;
    soft_contact_cb_fn soft = g_orig_soft_contact_cb;
    contact_added_cb_fn added = g_orig_wheel_added_cb;
    hk_ufloat8_fn encode = g_ufloat8_from_float;
    _Alignas(16) unsigned char listener[256] = { 0 }, wheel[2048] = { 0 }, wb[1024] = { 0 }, other[1024] = { 0 };
    _Alignas(16) unsigned char ev[128] = { 0 }, toi[128] = { 0 }, mgr[256] = { 0 }, props[64] = { 0 };
    float cp[8] = { 0, -1, 0, 0, 0, 1, 0, 0 };
    uint32_t prop[4] = { 103 };
    int bad = 0;
    twk_cfg_reset_defaults();
    memset(g_on, 0, sizeof(g_on));
    g_offroad_prof = 0;
    g_orig_soft_contact_cb = surface_native;
    g_orig_wheel_added_cb = surface_native;
    g_ufloat8_from_float = surface_encode;
    *(void **)(listener + 0x98) = wheel;
    *(void **)(wheel + OFF_WHEEL_WHEEL_BODY) = wb;
    *(float *)(wheel + 0x94) = 1;
    *(float *)(wb + OFF_BODY_XFORM_C0) = 1;
    *(float *)(wb + OFF_BODY_XFORM_C1 + 4) = 1;
    *(float *)(wb + OFF_BODY_XFORM_C2 + 8) = 1;
    *(float *)(wb + 0xCC) = 1;
    *(void **)(ev + 8) = *(void **)(mgr + 0xA8) = wb;
    *(void **)(ev + 16) = *(void **)(mgr + 0xA0) = other;
    *(void **)(ev + 0x28) = cp;
    *(void **)(ev + 0x30) = *(void **)(toi + 0x30) = props;
    *(void **)(toi + 0x40) = mgr;
    *(void **)(other + OFF_BODY_PROPS_PTR) = prop;
    const struct {
        float ny, friction, rest, inv, depth;
        int layer, has103, grip, scale, eject;
    } cases[] = {
        { 1, .5f, .4f, 0, .01f, 3, 0, 1, 1, 0 },     { -.70f, .5f, .4f, 0, .01f, 3, 0, 1, 1, 0 },
        { .699f, .5f, .4f, 0, .01f, 3, 0, 0, 1, 0 }, { 1, .8f, .4f, 0, .01f, 3, 0, 0, 1, 0 },
        { 1, .5f, .2f, 0, .01f, 3, 0, 1, 0, 0 },     { 1, .5f, .4f, 1, .01f, 3, 0, 0, 0, 0 },
        { 1, .5f, .4f, 0, .499f, 1, 0, 0, 0, 0 },    { 1, .5f, .4f, 0, .50f, 1, 0, 0, 0, 1 },
        { 1, .5f, .4f, 0, .50f, 3, 1, 0, 0, 1 },     { 1, .5f, .4f, 0, .50f, 3, 0, 1, 1, 0 },
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const typeof(cases[0]) *c = &cases[i];
        *(float *)(other + OFF_BODY_INV_MASS) = c->inv;
        *(int *)(other + OFF_BODY_COLL_LAYER) = c->layer;
        *(int *)(other + OFF_BODY_PROPS_CNT) = c->has103;
        *(float *)(other + 0xCC) = c->friction;
        *(float *)(other + 0xD0) = c->rest;
        cp[5] = c->ny;
        cp[4] = sqrtf(1 - cp[5] * cp[5]);
        cp[7] = -c->depth;
        for (int mode = 0; mode < 16; ++mode) {
            int surf = mode & 1, impact = (mode >> 1) & 1;
            g_static_surf_friction_fix = (mode >> 2) & 1;
            g_static_surf_restitution_fix = (mode >> 3) & 1;
            g_on[G_STATIC_SURF] = surf;
            g_on[G_IMPACT_RESHAPE] = impact;
            int clear = impact && !c->inv;
            wheel_contact_hook(listener, ev);
            if (props[16] != (surf && g_static_surf_friction_fix && c->grip ? 95 : 70) ||
                props[17] != (clear              ? 0
                              : surf && g_static_surf_restitution_fix && c->scale ? 6
                                                 : 80) ||
                props[18] != (impact && c->eject ? 0 : 120)) {
                printf("[unit] surface case=%u mode=%d got %u %u %u\n", i, mode, props[16], props[17], props[18]);
                bad = 1;
            }
            wheel_toi_added_hook(listener, toi);
            if (props[16] != 70 || props[17] != (clear ? 0 : 80) || props[18] != 120) bad = 1;
        }
    }
    g_twk_cfg = saved;
    g_orig_soft_contact_cb = soft;
    g_orig_wheel_added_cb = added;
    g_ufloat8_from_float = encode;
    printf("[unit] static surface and impact: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
