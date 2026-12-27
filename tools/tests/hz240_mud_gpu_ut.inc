#include "hz240_guard_ut.inc"
/* Use the Windows software rasterizer for the same deferred copy chain.
 * No game process or input devices required. Only the test waits for data. */
static int test_mud_warp(int wide)
{
    HMODULE lib = LoadLibraryExW(L"d3d11.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!lib) return 1;
    PFN_D3D11_CREATE_DEVICE create = (PFN_D3D11_CREATE_DEVICE)(uintptr_t)GetProcAddress(lib, "D3D11CreateDevice");
    ID3D11Device *dev = NULL;
    ID3D11DeviceContext *ctx = NULL, *deferred = NULL;
    ID3D11Texture2D *src = NULL;
    ID3D11CommandList *cmd = NULL;
    ID3D11Texture2D *z = NULL;
    ID3D11DepthStencilView *dsv = NULL;
    MudProjection f = { .refs = 1 };
    MudSlot seam = { 0 };
    MudBatch b = { 0 };
    int bad = 1;
    if (!create || FAILED(create(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx)))
        goto done;
    if (FAILED(dev->lpVtbl->CreateDeferredContext(dev, 0, &deferred))) goto done;
    if (!wide && test_ice_guard(dev, ctx, deferred)) goto done;
    D3D11_TEXTURE2D_DESC d = { 0 };
    d.Width = d.Height = 256;
    d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(dev->lpVtbl->CreateTexture2D(dev, &d, NULL, &src))) goto done;
    if (!mud_create(&b, deferred, src) || !b.deferred || b.immediate != (uintptr_t)ctx) goto done;
    static unsigned char data[256 * 256 * 4];
    memset(data, 155, sizeof(data));
    for (unsigned k = 0; k < 4; k++) {
        if (k == 1) data[4 * 700] = 101;
        if (k == 2) data[4 * 800] = 111;
        if (k == 3) data[4 * 800] = 133;
        deferred->lpVtbl->UpdateSubresource(deferred, (ID3D11Resource *)src, 0, NULL, data, 1024, 0);
        deferred->lpVtbl->CopySubresourceRegion(deferred, (ID3D11Resource *)b.staging, 0, 0, 256 * k, 0,
                                                (ID3D11Resource *)src, 0, NULL);
    }
    seam.b.seam = 1;
    if (!mud_create(&seam.b, deferred, src)) goto done;
    src->lpVtbl->AddRef(src);
    seam.b.seam_source = src;
    mud_seam_copy(&seam, deferred, 0);
    if (seam.state != MUD_SEAM_NEXT) goto done;
    data[4 * 800 + 2] = 90;
    data[4 * 701 + 3] = 20;
    data[4 * 700 + 2] = 161;
    deferred->lpVtbl->UpdateSubresource(deferred, (ID3D11Resource *)src, 0, NULL, data, 1024, 0);
    mud_seam_copy(&seam, deferred, 1);
    if (seam.state != MUD_RECORD || seam.b.seam_source) goto done;
    d.Width = d.Height = 1024;
    d.Format = wide ? DXGI_FORMAT_R32G8X24_TYPELESS : DXGI_FORMAT_R24G8_TYPELESS;
    if (mud_z_size(d.Format) != (wide ? 8u : 4u)) goto done;
    d.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    D3D11_DEPTH_STENCIL_VIEW_DESC zd = { 0 };
    zd.Format = wide ? DXGI_FORMAT_D32_FLOAT_S8X24_UINT : DXGI_FORMAT_D24_UNORM_S8_UINT;
    zd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    if (FAILED(dev->lpVtbl->CreateTexture2D(dev, &d, NULL, &z)) ||
        FAILED(dev->lpVtbl->CreateDepthStencilView(dev, (ID3D11Resource *)z, &zd, &dsv)))
        goto done;
    f.owner = (uintptr_t)deferred;
    f.source = z;
    f.records = 0x1000;
    f.count = 3;
    f.models[0].end = 2;
    f.models[1].end = 2;
    f.models[2].end = 4;
    if (mud_z_model(&f, 2) != 3 || mud_z_model(&f, 4)) goto done;
    deferred->lpVtbl->OMSetRenderTargets(deferred, 0, NULL, dsv);
    deferred->lpVtbl->ClearDepthStencilView(deferred, dsv, 3, 1, 0);
    mud_z_snap(&f, 0, 0, 0);
    mud_z_draw(&f, 0x1100);
    deferred->lpVtbl->ClearDepthStencilView(deferred, dsv, 3, .75f, 7);
    mud_z_draw(&f, 0x1080);
    deferred->lpVtbl->ClearDepthStencilView(deferred, dsv, 3, .5f, 0);
    mud_z_draw(&f, 0x1000);
    mud_z_close(&f);
    if (f.partial || f.n != 4 || f.samples[1].model != 3 || f.samples[2].model != 1 || f.samples[2].draw != 3)
        goto done;
    if (FAILED(deferred->lpVtbl->FinishCommandList(deferred, FALSE, &cmd))) goto done;
    ctx->lpVtbl->ExecuteCommandList(ctx, cmd, FALSE);
    D3D11_MAPPED_SUBRESOURCE m = { 0 };
    if (FAILED(ctx->lpVtbl->Map(ctx, (ID3D11Resource *)b.staging, 0, D3D11_MAP_READ, 0, &m))) goto done;
    MudDelta delta[3] = { 0 };
    mud_compare(m.pData, m.RowPitch, mud_format(b.fmt), delta);
    static unsigned char mask[65536];
    mask[700] = 2;
    mask[800] = 1;
    IceMaskDiff shadow = { 0 };
    mud_mask_diff(mask, m.pData, m.RowPitch, 0, 0, &shadow);
    char raw[40];
    *mud_pixel(raw, m.pData, m.RowPitch, 4, 800) = 0;
    bad = shadow.lower[2] != 1 || shadow.index != 700 || shadow.peak != 54 || delta[0].count != 1 ||
          delta[0].index != 700 || delta[0].drop != 54 || delta[1].count != 1 || delta[1].index != 800 ||
          delta[1].drop != 44 || delta[2].count || strcmp(raw, "9B9B9B9B9B9B9B9B6F9B9B9B859B9B9B");
    ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)b.staging, 0);
    if (FAILED(ctx->lpVtbl->Map(ctx, (ID3D11Resource *)seam.b.staging, 0, D3D11_MAP_READ, 0, &m))) goto zfail;
    IceMaskDiff edge = { 0 };
    mud_mask_diff(mask, m.pData, m.RowPitch, 2, 0, &edge);
    bad |= edge.sample[0] != 701 || edge.sample[1] != 800 || edge.sample[2] != 700 || edge.drop[1] != 65;
    bad |= edge.changed[0] != 1 || edge.changed[1] != 1 || edge.changed[2] != 1 || edge.lower[1] != 1 ||
           edge.other != 1 || edge.peak != 65 || edge.index != 800 || edge.before != 155 || edge.after != 90;
    ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)seam.b.staging, 0);
    for (unsigned j = 0; j < 4; j++) {
        if (FAILED(ctx->lpVtbl->Map(ctx, (ID3D11Resource *)f.samples[j].tex, 0, D3D11_MAP_READ, 0, &m))) goto zfail;
        unsigned value = *(const unsigned *)m.pData & 0xffffff;
        unsigned expect = j == 0 ? 0xffffff : j == 1 ? 0xbfffff : 0x800000;
        if (wide) {
            float target = j == 0 ? 1.f : j == 1 ? .75f : .5f;
            const unsigned char *q = (const unsigned char *)m.pData + 644 * m.RowPitch + 348 * 8;
            bad |= *(const float *)q != target || q[4] != (j == 1 ? 7 : 0);
        } else
            bad |= value + 1 < expect || value > expect + 1;
        ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)f.samples[j].tex, 0);
    }
    goto done;
zfail:
    bad = 1;
done:
    mud_release(&seam);
    mud_z_drop(&f);
    if (dsv) dsv->lpVtbl->Release(dsv);
    if (z) z->lpVtbl->Release(z);
    if (cmd) cmd->lpVtbl->Release(cmd);
    if (b.staging) b.staging->lpVtbl->Release(b.staging);
    if (src) src->lpVtbl->Release(src);
    if (deferred) deferred->lpVtbl->Release(deferred);
    if (ctx) ctx->lpVtbl->Release(ctx);
    if (dev) dev->lpVtbl->Release(dev);
    FreeLibrary(lib);
    printf("  [IceMud] DX11 WARP deferred four-stage readback fmt=%d: %s\n", wide ? 19 : 44, bad ? "FAIL" : "PASS");
    return bad;
}

static int test_mud_gpu(void)
{
    int bad = test_guard_map();
    bad |= test_mud_warp(0);
    bad |= test_mud_warp(1);
    float area[4] = { 10, 20, 64, 64 }, tile[4] = { 26, 52, 16, 16 };
    unsigned xy[2];
    bad |= !mud_z_xy(area, tile, 132 * 256 + 92, xy) || xy[0] != 348 || xy[1] != 644;
    area[2] = 0;
    bad |= mud_z_xy(area, tile, 1, xy);
    MudMesh mesh = { .p = { { 1, 1, 0 }, { 1, 6, 0 }, { 6, 1, 0 } }, .ix = { 0, 1, 2 } };
    bad |= mud_hits(&mesh, 2, 2) != 1 || mud_hits(&mesh, 4, 4) != 0;
    MudStamp stamp = { .world = { { 1, 1, 0 }, { 1, 6, 0 }, { 6, 1, 0 } } };
    float bounds[] = { 0, 0, 255, 255 };
    bad |= !mud_match(&stamp, &mesh, bounds);
    stamp.world[2].c = 1;
    bad |= mud_match(&stamp, &mesh, bounds);
    unsigned char bgra[] = { 20, 0, 111, 0 };
    bad |= mud_red(bgra, mud_format(DXGI_FORMAT_B8G8R8A8_UNORM)) != 111;
    bad |= mud_format(DXGI_FORMAT_UNKNOWN).bpp != 0;
    MudSlot *s = mud_take(1, 2, 0);
    if (!s) return 1;
    s->b = (MudBatch){ .owner = 2, .tile = 1, .immediate = 3 };
    s->state = MUD_SEAM_NEXT;
    bad |= mud_seam_take(2, 1) != NULL || mud_seam_take(3, 0) != NULL || mud_seam_take(2, 0) != s;
    s->state = MUD_MODEL_NEXT;
    bad |= mud_take(1, 3, 1) != NULL || mud_take(1, 2, 2) != NULL || mud_take(1, 2, 1) != s;
    s->state = MUD_RECORD;
    mud_bind_list(5, 66, 0);
    bad |= s->state != MUD_RECORD;
    mud_bind_list(2, 44, 0);
    mud_bind_list(3, 45, 1);
    mud_bind_list(4, 44, 1);
    bad |= s->state != MUD_SUBMIT;
    mud_bind_list(3, 44, 1);
    bad |= s->state != MUD_READ;
    mud_release(s);
    return bad;
}
