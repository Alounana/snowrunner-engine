/* Use the real GPU copy path with a diagonal bank, a gap and a second
 * write on the same target. Only the offline harness waits for the GPU. */
static int test_ice_guard(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11DeviceContext *deferred)
{
    static unsigned char work[65536];
    static unsigned data[65536];
    RuntimeState rt = { .phys_step = 17, .world_ptr = 42 };
    volatile uint32_t *oldstep = g_phys_step_ptr;
    IcePose oldpose = ice_bridge.pose;
    int solo = ice_solo, diag = g_ice_diagnostic, refreeze = g_ice_refreeze;
    int core = g_on[G_CORE], log = g_log_on, event = g_event_log, trace = g_trace_log;
    ID3D11Texture2D *src = NULL;
    ID3D11RenderTargetView *rtv = NULL;
    ID3D11CommandList *cmd = NULL;
    D3D11_TEXTURE2D_DESC desc = {
        256, 256, 1, 1, DXGI_FORMAT_B8G8R8A8_TYPELESS, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0
    };
    D3D11_RENDER_TARGET_VIEW_DESC vd = { .Format = DXGI_FORMAT_B8G8R8A8_UNORM,
                                         .ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D };
    int bad = 1;
    MudBatch b = { .gen = ice_bridge.generation, .key = 26 | (14 << 16), .bounds = { -384, -672, 24, 24 } };
    guard_file = VirtualAlloc(NULL, sizeof *guard_file, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    guard_plans = VirtualAlloc(NULL, sizeof *guard_plans, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!guard_file || !guard_plans) goto done;
    guard_keys[14 * 84 + 26] = 1;
    guard_file->tiles[0].key = b.key;
    static unsigned char mask[65536];
    for (unsigned j = 0; j < 65536; j++) {
        unsigned x = j % 256, y = j / 256;
        mask[j] = x < 80 + y / 3 ? (x == 2 || x == 50 ? 1 : 2) : 0;
        guard_file->tiles[0].pixels[j / 4] |= mask[j] << (2 * (j % 4));
        data[j] = 0x80990000u + j;
    }
    D3D11_SUBRESOURCE_DATA init = { data, 1024, 0 };
    if (FAILED(dev->lpVtbl->CreateTexture2D(dev, &desc, &init, &src)) ||
        FAILED(dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)src, &vd, &rtv)))
        goto done;
    if (!guard_plan(&guard_plans[0], guard_file->tiles[0].pixels, work)) goto done;
    g_phys_step_ptr = &rt.phys_step;
    ice_bridge.pose = (IcePose){ .world = 42, .truck = 1, .step = 17, .front = 3, .rear = -2 };
    ice_solo = g_on[G_CORE] = g_ice_refreeze = g_log_on = g_trace_log = g_event_log = guard_ready = 1;
    g_ice_diagnostic = 4;
    guard_map.gen = b.gen;
    if (guard_live(&b)) goto done;
    guard_map.matched = 1;
    if (!guard_live(&b)) goto done;
    rt.world_ptr = 43;
    if (guard_live(&b)) goto done;
    rt.world_ptr = 42;
    guard_map.gen++;
    if (guard_live(&b)) goto done;
    guard_map.gen--;
    if (!mud_create(&b, deferred, src)) goto done;
    deferred->lpVtbl->OMSetRenderTargets(deferred, 1, &rtv, NULL);
    for (unsigned pass = 0; pass < 2; pass++) {
        b.seam = pass;
        b.protected_copy = 0;
        guard_begin(&b, deferred, src);
        if (!b.target) goto done;
        for (unsigned j = 0; j < 65536; j++)
            data[j] = (pass ? 0x80330000u : 0x80660000u) + j;
        deferred->lpVtbl->UpdateSubresource(deferred, (ID3D11Resource *)src, 0, NULL, data, 1024, 0);
        guard_end(&b, deferred, src);
        if (!b.protected_copy || b.target || b.snapshot) goto done;
    }
    /* Force the staging pool full and run a third draw through the
     * snapshot-only seam path. The harness takes its own final readback. */
    for (unsigned i = 0; i < MUD_READERS; i++)
        mud_slots[i].state = MUD_BUSY;
    MudSlot *reserve = mud_reserve(b.key);
    int full = !mud_seam_open() && !mud_take(1, 2, 0);
    for (unsigned i = 0; i < MUD_READERS; i++)
        mud_slots[i].state = MUD_FREE;
    if (!reserve || !full) goto done;
    reserve->b = (MudBatch){ .key = b.key, .gen = b.gen, .seam = 1 };
    if (!mud_prepare(reserve, deferred, src) || reserve->b.staging) goto done;
    src->lpVtbl->AddRef(src);
    reserve->b.seam_source = src;
    guard_begin(&reserve->b, deferred, src);
    mud_seam_copy(reserve, deferred, 0);
    for (unsigned j = 0; j < 65536; j++)
        data[j] = 0x80110000u + j;
    deferred->lpVtbl->UpdateSubresource(deferred, (ID3D11Resource *)src, 0, NULL, data, 1024, 0);
    if (mud_seam_take((uintptr_t)deferred, b.key) != reserve) goto done;
    mud_seam_copy(reserve, deferred, 1);
    if (reserve->state != MUD_FREE || !reserve->b.protected_copy) goto done;
    deferred->lpVtbl->CopySubresourceRegion(deferred, (ID3D11Resource *)b.staging, 0, 0, 0, 0, (ID3D11Resource *)src, 0,
                                            NULL);
    if (FAILED(deferred->lpVtbl->FinishCommandList(deferred, FALSE, &cmd))) goto done;
    ctx->lpVtbl->ExecuteCommandList(ctx, cmd, FALSE);
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(ctx->lpVtbl->Map(ctx, (ID3D11Resource *)b.staging, 0, D3D11_MAP_READ, 0, &m))) goto done;
    bad = 0;
    for (unsigned pass = 0; pass < 3; pass++)
        for (unsigned j = 0; j < 65536; j++) {
            const unsigned *row = (const unsigned *)((const unsigned char *)m.pData + ((pass == 2 ? 0
                                                                                        : pass    ? 512
                                                                                                  : 1024) +
                                                                                       j / 256) *
                                                                                          m.RowPitch);
            unsigned expected = mask[j] == 2 ? 0x80990000u : pass == 2 ? 0x80110000u : pass ? 0x80330000u : 0x80660000u;
            bad |= row[j % 256] != expected + j;
        }
    ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)b.staging, 0);
    if (bad) goto done;
    bad = 1;
    if (!follow_open()) goto done;
    ice_follow = 1;
    g_ice_diagnostic = 2;
    g_ice_refreeze = 0;
    unsigned char q[49 * 49];
    uintptr_t block[37] = { 0 };
    block[0] = guard_map.terrain = 42;
    block[35] = (uintptr_t)q;
    block[36] = (49ull << 32) | 49;
    SrIceWheel w = { .rut_load = 5, .rut_x = -384.f + 49 * 24.f / 255.f, .rut_z = -672.f + 60 * 24.f / 255.f };
    SrIceFrame f = { .wheels = &w, .wheel_count = 1, .center_count = 1, .centers = { { w.rut_x, w.rut_z } } };
    unsigned ticks = 11u * active_substeps();
    b.terrain = 42;
    b.step = 17;
    if (rut_copy(&b, work)) goto done;
    w.rut_load = 0;
    rut_publish(&f, b.gen, b.step);
    if (rut_copy(&b, work)) goto done;
    w.rut_load = 5;
    unsigned center = 60 * 256 + 49;
    for (unsigned i = 1; i <= ticks; i++) {
        b.step = rt.phys_step = ice_bridge.pose.step = 17 + i;
        rut_publish(&f, b.gen, b.step);
        rut_publish(&f, b.gen, b.step);
        if (!rut_copy(&b, work) || abs((int)work[center] - (int)(255 * i / ticks)) > 1 || work[center + 1] ||
            work[center + 8])
            goto done;
    }
    if (work[center] != 255 || !work[center + 3] || work[center + 3] >= 255 || !work[center + 7] ||
        work[center + 5] < 100 || work[center + 5] >= work[center + 3])
        goto done;
    ++b.gen;
    if (rut_copy(&b, work)) goto done;
    --b.gen;
    for (unsigned pass = 0; pass < 4; pass++) {
        memset(q, pass == 0 ? 0 : pass == 1 ? 128 : pass == 2 ? 1 : 255, sizeof q);
        MudSlot slot = { .b = { .step = b.step, .gen = b.gen, .key = b.key, .bounds = { -384, -672, 24, 24 } } };
        int captured = follow_capture(&slot, (uintptr_t)block, deferred, src);
        if (!pass) {
            if (captured) {
                guard_drop(&slot.b);
                goto done;
            }
            continue;
        }
        if (!captured) goto done;
        follow_apply(&slot, ctx);
        guard_drop(&slot.b);
        ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)b.staging, 0, 0, 0, 0, (ID3D11Resource *)src, 0,
                                           NULL);
        if (FAILED(ctx->lpVtbl->Map(ctx, (ID3D11Resource *)b.staging, 0, D3D11_MAP_READ, 0, &m))) goto done;
        bad = 0;
        for (unsigned j = 0; j < 65536; j++) {
            const unsigned *row = (const unsigned *)((const unsigned char *)m.pData + j / 256 * m.RowPitch);
            unsigned red = mask[j] == 2 ? 153 : 17;
            float cap = pass == 3 ? 25.f : 155.f - 130.f * 128.f / 255.f;
            unsigned lowered = (unsigned)(255.f + (cap - 255.f) * work[j] / 255.f + .5f);
            if (lowered < red) red = lowered;
            unsigned expected = 0x80000000u + (red << 16);
            bad |= row[j % 256] != expected + j;
        }
        ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)b.staging, 0);
        if (bad) goto done;
        bad = pass != 3;
    }
done:
    follow_close();
    guard_drop(&b);
    if (b.staging) b.staging->lpVtbl->Release(b.staging);
    if (cmd) cmd->lpVtbl->Release(cmd);
    if (rtv) rtv->lpVtbl->Release(rtv);
    if (src) src->lpVtbl->Release(src);
    guard_free();
    memset(guard_keys, 0, sizeof guard_keys);
    memset(&guard_map, 0, sizeof guard_map);
    ice_bridge.pose = oldpose;
    g_phys_step_ptr = oldstep;
    ice_solo = solo;
    g_ice_diagnostic = diag;
    g_ice_refreeze = refreeze;
    g_on[G_CORE] = core;
    g_log_on = log;
    g_event_log = event;
    g_trace_log = trace;
    printf("  [IceGuard] WARP bank/gap + seam + saturated readers + world/generation: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
/* Optional local fixture audit. No map content is shipped with the tests. */
static int test_guard_map(void)
{
    WCHAR path[MAX_PATH + 32];
    DWORD n = GetEnvironmentVariableW(L"SR_TEST_ICE49", path, MAX_PATH + 32);
    if (!n) return 0;
    if (n >= MAX_PATH + 32 || !guard_read_file(path)) return 1;
    guard_ready = 1;
    int bad = guard_index(21 | (16 << 16)) < 0 || guard_index(24 | (21 << 16)) >= 0 || guard_index(84) >= 0;
    int bank = guard_index(26 | (14 << 16)), last = guard_index(27 | (13 << 16));
    bad |= bank < 0 || last < 0;
    if (bank >= 0 && last >= 0) {
        const unsigned char *pixels = guard_file->tiles[bank].pixels;
        bad |= guard_class(pixels, 12529) != 2 || guard_class(pixels, 11747) != 2;
        bad |= guard_class(pixels, 77 * 256 + 102) == 2;
        bad |= guard_class(pixels, 25 * 256 + 239) == 2; /* inside 2 m, outside 1 m */
        bad |= guard_class(guard_file->tiles[last].pixels, 56653) != 2;
    }
    static unsigned char seen[65536];
    for (unsigned i = 0; i < GUARD_TILES; i++) {
        memset(seen, 0, sizeof seen);
        bad |= guard_index(guard_file->tiles[i].key) != (int)i;
        for (unsigned j = 0; j < guard_plans[i].n; j++) {
            IceGuardBox b = guard_plans[i].boxes[j];
            for (unsigned y = b.y; y <= b.last_y; y++)
                for (unsigned x = b.x; x <= b.last_x; x++)
                    bad |= seen[y * 256 + x]++ != 0;
        }
        for (unsigned j = 0; j < 65536; j++)
            bad |= seen[j] != (guard_class(guard_file->tiles[i].pixels, j) == 2);
    }
    for (unsigned j = 0; j < GUARD_POSES; j++)
        bad |= guard_lookup(guard_file->poses[j]) != j + 1;
    guard_file->tiles[0].pixels[0] ^= 1;
    bad |= guard_prepare() != 0;
    guard_free();
    memset(guard_keys, 0, sizeof guard_keys);
    printf("  [IceGuard] RU0401 packed masks, all rectangles, anchors and corruption: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
