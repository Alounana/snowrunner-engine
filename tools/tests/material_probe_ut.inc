/* Snapshot the same ranges as the two native copies, without a D3D device. */
static unsigned material_calls;
static uintptr_t material_mock(uintptr_t ctx, unsigned effect, unsigned char force)
{
    if (effect == 123 && !force) ++material_calls;
    return ctx;
}

static int test_material_probe(void)
{
    uintptr_t table[11] = { 0 }, record[10] = { 0 }, cb[2][10] = { 0 };
    uint32_t desc[2][6] = { 0 }, dst[2][8] = { 0 }, src[2][8] = { 0 };
    unsigned char *bounds = (unsigned char *)record + 72;
    uintptr_t t = (uintptr_t)table, m = (uintptr_t)record;
    for (unsigned i = 0; i < 2; ++i) {
        table[7 + i] = (uintptr_t)cb[i];
        record[i ? 0 : 3] = (uintptr_t)src[i];
        cb[i][0] = desc[i][2] = 1;
        cb[i][4] = (uintptr_t)desc[i];
        cb[i][5] = (uintptr_t)dst[i];
        desc[i][3] = 4 + i;
        desc[i][4] = 8;
    }
    MaterialCounts c[2] = { 0 };
    material_compare(c, t, m);
    if (c[0].absent != 1 || c[1].absent != 1) return 1;
    bounds[0] = 2;
    bounds[1] = 5;
    bounds[2] = 0x81;
    bounds[3] = 0x88;
    src[0][1] = src[0][5] = 99; /* Both outside [2,5). */
    src[1][7] = 0x80000000u; /* Signed zero must differ bitwise. */
    material_compare(c, t, m);
    if (c[0].clean != 1 || c[0].same != 1 || c[0].equal_bytes != 12 || c[0].bytes != 12 ||
        c[1].changed != 1 || c[1].same || c[1].bytes != 28 || dst[1][7] || !cb[0][0])
        return 1;
    cb[0][0] = 0;
    src[1][7] = 0;
    desc[1][2] = 0;
    material_compare(c, t, m);
    if (c[0].dirty != 1 || c[1].unconditional != 1) return 1;
    cb[0][7] = 1;
    bounds[2] = 8;
    material_compare(c, t, m);
    if (c[0].external != 1 || c[1].empty != 1) return 1;
    bounds[0] = 6;
    bounds[2] = 0;
    desc[1][4] = 7;
    material_compare(c, t, m);
    if (c[0].rejected != 1 || c[1].rejected != 1) return 1;
    bounds[0] = 2;
    desc[1][4] = 8;
    record[0] = (uintptr_t)dst[0];
    material_compare(c, t, m);
    if (c[1].rejected != 2) return 1;
    material_compare(c, 0, m);
    if (c[0].rejected != 2 || c[1].rejected != 3) return 1;

    Locate mock = { 0 };
    mock.s[S_MATERIAL_CB].found = 1;
    mock.s[S_MATERIAL_CB].state = ST_OLD;
    mock.s[S_MATERIAL_CB].site = (unsigned char *)((uintptr_t)&material_mock - (0x1182fa0 - 0x1163f25));
    material_arm(&mock, 1);
    material_calls = 0;
    twk_reset_hook_hits();
    unsigned char before[sizeof(dst)];
    memcpy(before, dst, sizeof(dst));
    int ok = material_ready(&mock) && material_cb_hook(t, 123, 0, m) == t && material_calls == 1 &&
             !memcmp(before, dst, sizeof(dst)) && !cb[0][0] && cb[0][7] && src[0][1] == 99 && src[0][5] == 99;
    mock.s[S_MATERIAL_CB].found = 0;
    material_arm(&mock, 1);
    if (!ok || material_ready(&mock) || g_twk_hook_stats[TWK_HID_material_cb_hook].hits != 1) return 1;
    printf("[unit] material constant observation PASS\n");
    return 0;
}
