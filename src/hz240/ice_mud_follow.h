#ifndef SR_ICE_MUD_FOLLOW_H
#define SR_ICE_MUD_FOLLOW_H

#include "ice_mud_track.h"
/* ICE-60. Only the red height channel participates in MIN blending.
 * Record on a private context and restore all native state on execute. */
typedef HRESULT(WINAPI *IceCompile)(const void *, SIZE_T, const char *, const void *, void *, const char *,
                                    const char *, UINT, UINT, ID3DBlob **, ID3DBlob **);
static struct {
    HMODULE lib;
    ID3DBlob *vs, *ps;
    volatile LONG draws;
} follow_gpu;

#define ICE_DROP(p)                                                                                                    \
    do {                                                                                                               \
        if (p) (p)->lpVtbl->Release(p);                                                                                \
    } while (0)
static void follow_close(void)
{
    ICE_DROP(follow_gpu.vs);
    ICE_DROP(follow_gpu.ps);
    if (follow_gpu.lib) FreeLibrary(follow_gpu.lib);
    memset(&follow_gpu, 0, sizeof follow_gpu);
    memset(&ice_ruts, 0, sizeof ice_ruts);
    ice_follow = 0;
}

static inline int follow_open(void)
{
    static const char vs[] = "float4 main(uint i:SV_VertexID):SV_Position{return float4(i==1?3:-1,i==2?-3:1,0,1);}";
    static const char ps[] = "Texture2D<float> q:register(t0); Texture2D<float> mask:register(t1);"
                             "float4 main(float4 pos:SV_Position):SV_Target{uint2 p=uint2(pos.xy);"
                             "float weight=mask.Load(int3(p,0));"
                             "if(weight<=0) discard;"
                             "float2 g=float2(p)*(48.0/255.0);int2 i=min(int2(g),int2(47,47));float2 f=g-i;"
                             "float a=lerp(q.Load(int3(i,0)),q.Load(int3(i+int2(1,0),0)),f.x);"
                             "float b=lerp(q.Load(int3(i+int2(0,1),0)),q.Load(int3(i+1,0)),f.x);"
                             "float depth=lerp(a,b,f.y); if(depth<=0) discard;"
                             "return float4(lerp(1.0,(155.0-130.0*depth)/255.0,weight),0,0,1);}";
    follow_gpu.lib = LoadLibraryExW(L"d3dcompiler_47.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    IceCompile compile = follow_gpu.lib ? (IceCompile)(uintptr_t)GetProcAddress(follow_gpu.lib, "D3DCompile") : NULL;
    if (!compile ||
        FAILED(compile(vs, sizeof vs - 1, NULL, NULL, NULL, "main", "vs_5_0", 0, 0, &follow_gpu.vs, NULL)) ||
        FAILED(compile(ps, sizeof ps - 1, NULL, NULL, NULL, "main", "ps_5_0", 0, 0, &follow_gpu.ps, NULL))) {
        follow_close();
        return 0;
    }
    return 1;
}

static int follow_input(ID3D11Device *dev, unsigned w, unsigned h, DXGI_FORMAT fmt, const void *data,
                        ID3D11ShaderResourceView **out)
{
    D3D11_TEXTURE2D_DESC d = { w, h, 1, 1, fmt, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0 };
    D3D11_SUBRESOURCE_DATA init = { data, w, 0 };
    ID3D11Texture2D *t = NULL;
    if (FAILED(dev->lpVtbl->CreateTexture2D(dev, &d, &init, &t))) return 0;
    HRESULT hr = dev->lpVtbl->CreateShaderResourceView(dev, (ID3D11Resource *)t, NULL, out);
    ICE_DROP(t);
    return SUCCEEDED(hr);
}

static int follow_draw(ID3D11DeviceContext *ctx, ID3D11Texture2D *target, const unsigned char *q,
                       const unsigned char *mask)
{
    ID3D11Device *dev = NULL, *owner = NULL;
    ID3D11DeviceContext *dc = NULL;
    ID3D11CommandList *list = NULL;
    ID3D11RenderTargetView *rt = NULL;
    ID3D11ShaderResourceView *views[2] = { NULL, NULL };
    ID3D11VertexShader *vs = NULL;
    ID3D11PixelShader *ps = NULL;
    ID3D11BlendState *blend = NULL;
    D3D11_RENDER_TARGET_VIEW_DESC vd = { .Format = DXGI_FORMAT_B8G8R8A8_UNORM,
                                         .ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D };
    D3D11_BLEND_DESC bd = { 0 };
    bd.RenderTarget[0] = (D3D11_RENDER_TARGET_BLEND_DESC){ TRUE,
                                                           D3D11_BLEND_ONE,
                                                           D3D11_BLEND_ONE,
                                                           D3D11_BLEND_OP_MIN,
                                                           D3D11_BLEND_ONE,
                                                           D3D11_BLEND_ZERO,
                                                           D3D11_BLEND_OP_ADD,
                                                           D3D11_COLOR_WRITE_ENABLE_RED };
    D3D11_VIEWPORT vp = { 0, 0, 256, 256, 0, 1 };
    int ok = 0;
    if (!follow_gpu.vs || !follow_gpu.ps || ctx->lpVtbl->GetType(ctx) != D3D11_DEVICE_CONTEXT_IMMEDIATE) return 0;
    ctx->lpVtbl->GetDevice(ctx, &dev);
    target->lpVtbl->GetDevice(target, &owner);
    if (!dev || dev != owner || FAILED(dev->lpVtbl->CreateDeferredContext(dev, 0, &dc)) ||
        FAILED(dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)target, &vd, &rt)) ||
        FAILED(dev->lpVtbl->CreateBlendState(dev, &bd, &blend)) ||
        FAILED(dev->lpVtbl->CreateVertexShader(dev, follow_gpu.vs->lpVtbl->GetBufferPointer(follow_gpu.vs),
                                               follow_gpu.vs->lpVtbl->GetBufferSize(follow_gpu.vs), NULL, &vs)) ||
        FAILED(dev->lpVtbl->CreatePixelShader(dev, follow_gpu.ps->lpVtbl->GetBufferPointer(follow_gpu.ps),
                                              follow_gpu.ps->lpVtbl->GetBufferSize(follow_gpu.ps), NULL, &ps)) ||
        !follow_input(dev, 49, 49, DXGI_FORMAT_R8_UNORM, q, &views[0]) ||
        !follow_input(dev, 256, 256, DXGI_FORMAT_R8_UNORM, mask, &views[1]))
        goto done;
    dc->lpVtbl->IASetPrimitiveTopology(dc, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dc->lpVtbl->VSSetShader(dc, vs, NULL, 0);
    dc->lpVtbl->PSSetShader(dc, ps, NULL, 0);
    dc->lpVtbl->PSSetShaderResources(dc, 0, 2, views);
    dc->lpVtbl->RSSetViewports(dc, 1, &vp);
    dc->lpVtbl->OMSetRenderTargets(dc, 1, &rt, NULL);
    dc->lpVtbl->OMSetBlendState(dc, blend, NULL, ~0u);
    dc->lpVtbl->Draw(dc, 3, 0);
    if (SUCCEEDED(dc->lpVtbl->FinishCommandList(dc, FALSE, &list)) && list) {
        ctx->lpVtbl->ExecuteCommandList(ctx, list, TRUE);
        ok = 1;
    }
done:
    ICE_DROP(list);
    ICE_DROP(dc);
    ICE_DROP(rt);
    ICE_DROP(views[0]);
    ICE_DROP(views[1]);
    ICE_DROP(vs);
    ICE_DROP(ps);
    ICE_DROP(blend);
    ICE_DROP(owner);
    ICE_DROP(dev);
    return ok;
}
#undef ICE_DROP

static int follow_live(const MudBatch *b)
{
    if (!ice_follow || !ice_local() || !ice_enabled() || g_ice_refreeze || g_ice_diagnostic != 2 || guard_fault)
        return 0;
    spin_lock_acquire(&ice_bridge.lock);
    int ok = guard_map.matched && guard_map.terrain == b->terrain && guard_map.gen == b->gen &&
             ice_bridge.generation == b->gen && ice_near_valid(ice_bridge.pose);
    spin_lock_release(&ice_bridge.lock);
    return ok;
}

/* R15 is a block only at phase zero. Retain values and a COM reference,
 * never a game pointer for later dereference. */
static int follow_capture(MudSlot *s, uintptr_t block, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex)
{
    MudBatch *b = &s->b;
    b->terrain = ice_ptr(block, 0);
    if (guard_index(b->key) < 0 || !follow_live(b) || b->bounds[0] != (b->key & 65535) * 24.f - 1008.f ||
        b->bounds[1] != (b->key >> 16) * 24.f - 1008.f || b->bounds[2] != 24 || b->bounds[3] != 24 ||
        ice_ptr(block, 288) != ((49ull << 32) | 49))
        return 0;
    if (!rut_copy(b, s->rut)) return 0;
    uintptr_t map = ice_ptr(block, 280);
    SIZE_T got = 0;
    if (!ptr_ok(map) || !ReadProcessMemory(GetCurrentProcess(), (const void *)map, s->depth, sizeof s->depth, &got) ||
        got != sizeof s->depth || ice_ptr(block, 280) != map)
        return 0;
    unsigned i = 0;
    while (i < sizeof s->depth && !s->depth[i])
        i++;
    if (i == sizeof s->depth) return 0;
    D3D11_TEXTURE2D_DESC d;
    tex->lpVtbl->GetDesc(tex, &d);
    if (d.Width != 256 || d.Height != 256 || d.ArraySize != 1 || d.SampleDesc.Count != 1 ||
        d.Format != DXGI_FORMAT_B8G8R8A8_TYPELESS || !(d.BindFlags & D3D11_BIND_RENDER_TARGET) ||
        d.Usage != D3D11_USAGE_DEFAULT)
        return 0;
    ID3D11Device *dev = NULL;
    ID3D11DeviceContext *imm = NULL;
    ctx->lpVtbl->GetDevice(ctx, &dev);
    if (!dev) return 0;
    dev->lpVtbl->GetImmediateContext(dev, &imm);
    dev->lpVtbl->Release(dev);
    if (!imm) return 0;
    b->immediate = (uintptr_t)imm;
    imm->lpVtbl->Release(imm);
    b->deferred = ctx->lpVtbl->GetType(ctx) == D3D11_DEVICE_CONTEXT_DEFERRED;
    b->owner = (uintptr_t)ctx;
    b->target = tex;
    tex->lpVtbl->AddRef(tex);
    return 1;
}

static void follow_apply(MudSlot *s, ID3D11DeviceContext *ctx)
{
    MudBatch *b = &s->b;
    int idx = guard_index(b->key);
    if (idx < 0 || b->invalid || !b->target || !follow_live(b)) return;
    if (!follow_draw(ctx, b->target, s->depth, s->rut)) {
        mud_miss("follow_draw", b->key);
        return;
    }
    unsigned n = (unsigned)InterlockedIncrement(&follow_gpu.draws);
    if (n <= 12 || !(n & (n - 1)) || (b->key == (31u | (13u << 16)) && !(n % 60))) {
        char line[240], *p = pu(ps(line, "[IceFollow] submitted="), n);
        p = pu(ps(p, " step="), b->step);
        p = pu(ps(p, " bx="), b->key & 65535);
        p = pu(ps(p, " bz="), b->key >> 16);
        p = pu(ps(p, " q28_18="), s->depth[18 * 49 + 28]);
        p = pu(ps(p, " q19_17="), s->depth[17 * 49 + 19]);
        p = pu(ps(p, " q15_17="), s->depth[17 * 49 + 15]);
        *p = 0;
        log_line(line);
    }
}
#endif
