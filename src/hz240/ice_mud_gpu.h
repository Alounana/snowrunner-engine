#ifndef SR_ICE_MUD_GPU_H
#define SR_ICE_MUD_GPU_H
#include "ice_mud_pixels.h"

/* Every state transition is under mud_lock. Only the thread which reserved
 * BUSY touches the batch outside that lock. Never wait for GPU completion. */
enum {
    MUD_FREE,
    MUD_BUSY,
    MUD_MODEL_NEXT,
    MUD_TREAD_NEXT,
    MUD_END_NEXT,
    MUD_RECORD,
    MUD_SUBMIT,
    MUD_READ,
    MUD_SEAM_NEXT
};
typedef struct {
    unsigned state;
    MudBatch b;
    unsigned char depth[49 * 49];
    unsigned char rut[256 * 256];
    ID3D11CommandList *pending;
} MudSlot;
/* Only the first 24 slots can wait on GPU readback. The reserve holds
 * snapshots for the duration of a single native draw sequence only. */
enum { MUD_READERS = 24, MUD_TOTAL = 56 };
static MudSlot mud_slots[MUD_TOTAL];
static LONG mud_lock;
static volatile LONG mud_serial, mud_errors;

static int mud_active(void)
{
    return g_ice_diagnostic == 4 && ice_local() && ice_enabled();
}

static void mud_miss(const char *why, unsigned detail)
{
    unsigned n = (unsigned)InterlockedIncrement(&mud_errors);
    if (n > 12 && (n & (n - 1))) return;
    char line[160], *p = pu(ps(line, "[IceMudMiss] n="), n);
    p = ps(ps(p, " reason="), why);
    p = pu(ps(p, " detail="), detail);
    *p = 0;
    log_line(line);
}

#include "ice_mud_z.h"
#include "ice_mud_follow.h"

static void mud_release(MudSlot *s)
{
    if (s->pending) s->pending->lpVtbl->Release(s->pending);
    s->pending = NULL;
    guard_drop(&s->b);
    if (s->b.seam_source) s->b.seam_source->lpVtbl->Release(s->b.seam_source);
    s->b.seam_source = NULL;
    mud_z_drop(s->b.projection);
    s->b.projection = NULL;
    if (s->b.aux) s->b.aux->lpVtbl->Release(s->b.aux);
    s->b.aux = NULL;
    ID3D11Texture2D *t = s->b.staging;
    if (t) t->lpVtbl->Release(t);
    s->b.staging = NULL;
    spin_lock_acquire(&mud_lock);
    s->state = MUD_FREE;
    spin_lock_release(&mud_lock);
}

static int mud_create(MudBatch *b, ID3D11DeviceContext *ctx, ID3D11Texture2D *src)
{
    D3D11_TEXTURE2D_DESC d = { 0 };
    src->lpVtbl->GetDesc(src, &d);
    if (d.Width != 256 || d.Height != 256 || d.ArraySize != 1 || d.SampleDesc.Count != 1 || !mud_format(d.Format).bpp ||
        !(d.BindFlags & D3D11_BIND_RENDER_TARGET)) {
        mud_miss("format", d.Format);
        return 0;
    }
    ID3D11Device *device = NULL;
    ctx->lpVtbl->GetDevice(ctx, &device);
    if (!device) return 0;
    ID3D11DeviceContext *imm = NULL;
    device->lpVtbl->GetImmediateContext(device, &imm);
    b->immediate = (uintptr_t)imm;
    if (imm) imm->lpVtbl->Release(imm);
    b->deferred = ctx->lpVtbl->GetType(ctx) == D3D11_DEVICE_CONTEXT_DEFERRED;
    b->owner = (uintptr_t)ctx;
    b->fmt = d.Format;
    d.Height = b->seam ? 512 : 1024;
    if (guard_index(b->key) >= 0) d.Height += 256;
    d.MipLevels = 1;
    d.Usage = D3D11_USAGE_STAGING;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.MiscFlags = 0;
    d.BindFlags = 0;
    HRESULT hr = device->lpVtbl->CreateTexture2D(device, &d, NULL, &b->staging);
    device->lpVtbl->Release(device);
    if (FAILED(hr) || !b->staging || !b->immediate) {
        mud_miss("create", (unsigned)hr);
        return 0;
    }
    return 1;
}

#ifdef SR_ENGINE_MODULE
static void mud_shutdown(void)
{
    for (unsigned i = 0; i < MUD_TOTAL; i++)
        if (mud_slots[i].state != MUD_FREE) mud_release(&mud_slots[i]);
    for (unsigned j = 0; j < 16; j++)
        mud_z_reset(&mud_z_threads[j]);
    memset(mud_z_threads, 0, sizeof(mud_z_threads));
    follow_close();
    guard_free();
    mud_serial = 0;
}
#endif

static void mud_read(ID3D11DeviceContext *ctx)
{
    for (unsigned i = 0; i < MUD_READERS; i++) {
        MudSlot *s = &mud_slots[i];
        spin_lock_acquire(&mud_lock);
        int ready = s->state == MUD_READ && s->b.immediate == (uintptr_t)ctx;
        if (ready) s->state = MUD_BUSY;
        spin_lock_release(&mud_lock);
        if (!ready) continue;
        if (s->b.terrain) {
            follow_apply(s, ctx);
            mud_release(s);
            continue;
        }
        ID3D11Resource *resource = (ID3D11Resource *)s->b.staging;
        D3D11_MAPPED_SUBRESOURCE m = { 0 };
        HRESULT hr = ctx->lpVtbl->Map(ctx, resource, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) {
            spin_lock_acquire(&mud_lock);
            s->state = MUD_READ;
            spin_lock_release(&mud_lock);
            continue;
        }
        if (SUCCEEDED(hr)) {
            if (mud_active()) mud_report(&s->b, &m);
            ctx->lpVtbl->Unmap(ctx, resource, 0);
        } else if (mud_active())
            mud_miss("map", (unsigned)hr);
        mud_release(s);
    }
}

static void mud_bind_list(uintptr_t ctx, uintptr_t cmd, int execute)
{
    spin_lock_acquire(&mud_lock);
    for (unsigned i = 0; i < MUD_TOTAL; i++) {
        MudSlot *s = &mud_slots[i];
        if (!execute && (s->state == MUD_SEAM_NEXT || (s->state >= MUD_MODEL_NEXT && s->state <= MUD_END_NEXT)) &&
            s->b.owner == ctx)
            s->b.invalid = 1;
        if (!execute && s->state == MUD_RECORD && s->b.owner == ctx) {
            if (s->b.terrain) {
                s->pending = (ID3D11CommandList *)cmd;
                s->pending->lpVtbl->AddRef(s->pending);
            }
            s->b.cmd = cmd;
            s->state = MUD_SUBMIT;
        } else if (execute && s->state == MUD_SUBMIT && s->b.cmd == cmd && s->b.immediate == ctx) {
            s->state = MUD_READ;
        }
    }
    spin_lock_release(&mud_lock);
}

static void ice_mud_list(ID3D11DeviceContext *ctx, const uintptr_t *cmd, HRESULT hr, int execute)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (mud_serial && SUCCEEDED(hr) && ctx && cmd && *cmd) {
        mud_bind_list((uintptr_t)ctx, *cmd, execute);
        if (execute) mud_read(ctx);
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}

static MudSlot *mud_take(uintptr_t tile, uintptr_t owner, unsigned phase)
{
    MudSlot *result = NULL;
    spin_lock_acquire(&mud_lock);
    for (unsigned i = 0; i < (phase ? MUD_TOTAL : MUD_READERS); i++) {
        MudSlot *s = &mud_slots[i];
        if (phase ? (s->state == MUD_MODEL_NEXT + phase - 1 && s->b.tile == tile && s->b.owner == owner)
                  : s->state == MUD_FREE) {
            s->state = MUD_BUSY;
            result = s;
            break;
        }
    }
    spin_lock_release(&mud_lock);
    return result;
}

/* Same ownership rules as the instrumented path. These slots never
 * enter MUD_RECORD / SUBMIT / READ. No staging allocation or GPU wait. */
static MudSlot *mud_reserve(unsigned key)
{
    if (guard_index(key) < 0) return NULL;
    MudSlot *s = NULL;
    spin_lock_acquire(&mud_lock);
    for (unsigned i = MUD_READERS; i < MUD_TOTAL; i++) {
        if (mud_slots[i].state != MUD_FREE) continue;
        s = &mud_slots[i];
        s->state = MUD_BUSY;
        break;
    }
    spin_lock_release(&mud_lock);
    if (!s) log_line("[IceGuardReserve] exhausted");
    return s;
}

static void mud_unmeasured(MudSlot *s)
{
    MudBatch *b = &s->b;
    char line[200], *p = pu(ps(line, "[IceGuardReserve] id="), b->id);
    p = pu(ps(p, " step="), b->step);
    p = pu(ps(p, " gen="), b->gen);
    p = pu(ps(p, " bx="), b->key & 65535);
    p = pu(ps(p, " bz="), b->key >> 16);
    p = pu(ps(p, " seam="), b->seam);
    p = pu(ps(p, " issued="), b->protected_copy);
    *p = 0;
    log_line(line);
    mud_release(s);
}

static int mud_prepare(MudSlot *s, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex)
{
    MudBatch *b = &s->b;
    if (s < mud_slots + MUD_READERS && mud_create(b, ctx, tex)) return 1;
    if (guard_index(b->key) < 0) return 0;
    if (b->staging) b->staging->lpVtbl->Release(b->staging);
    b->staging = NULL;
    b->owner = (uintptr_t)ctx;
    D3D11_TEXTURE2D_DESC desc;
    tex->lpVtbl->GetDesc(tex, &desc);
    b->fmt = desc.Format;
    return 1;
}

static void mud_record(uintptr_t tile, uintptr_t render, unsigned phase, uintptr_t block)
{
    if (!ptr_ok(tile) || !ptr_ok(render)) return;
    uintptr_t native = ice_ptr(render, 16), src = ice_ptr(tile, 0);
    if (!ptr_ok(native) || !ptr_ok(src)) return;
    if (!phase) {
        /* C2E9CD just dispatched the original copy through this method.
         * Only use the DX11 implementation verified to read +9328/+320. */
        uintptr_t method = ice_ptr(ice_ptr(native, 0), 648);
        if (!ptr_ok(method) || !hexcmp((const unsigned char *)method, "488b89702400004d8bc84c8b8240010000", 17)) {
            mud_miss("backend", 0);
            return;
        }
    }
    uintptr_t owner = ice_ptr(native, 9328);
    ID3D11DeviceContext *ctx = (ID3D11DeviceContext *)owner;
    if (!ptr_ok(owner)) return;
    if (!phase && ctx->lpVtbl->GetType(ctx) == D3D11_DEVICE_CONTEXT_IMMEDIATE) mud_read(ctx);
    MudSlot *s = mud_take(tile, owner, phase);
    if (!s && !phase && !ice_follow) {
        mud_miss("full", ice_step());
        s = mud_reserve(*(const unsigned *)(block + 80));
    }
    if (!s) return;
    MudBatch *b = &s->b;
    if (phase && ((!mud_active() && !b->terrain) || b->src != src)) {
        mud_release(s);
        return;
    }
    uintptr_t image = ice_ptr(src, 24);
    uintptr_t tex = ptr_ok(image) ? ice_ptr(image, 320) : 0;
    if (!ptr_ok(tex)) {
        mud_release(s);
        return;
    }
    if (!phase) {
        memset(b, 0, sizeof(*b));
        b->id = (unsigned)InterlockedIncrement(&mud_serial);
        b->step = ice_step();
        b->view = (unsigned)ice_view_seq;
        spin_lock_acquire(&ice_bridge.lock);
        b->gen = ice_bridge.generation;
        spin_lock_release(&ice_bridge.lock);
        b->tile = tile;
        b->src = src;
        b->key = *(const unsigned *)(block + 80);
        b->base = ice_ptr(block, 40);
        memcpy(b->bounds, (const void *)(block + 104), sizeof(b->bounds));
        b->flags = (*(const unsigned char *)(tile + 221) ? 2u : 0u) | (*(const unsigned char *)(tile + 220) ? 1u : 0u);
        b->rects = (unsigned)((ice_ptr(tile, 232) - ice_ptr(tile, 224)) / 16);
        for (unsigned k = 0; k < 4; k++)
            b->tri[k] = (unsigned)((ice_ptr(tile, 40 + 48 * k) - ice_ptr(tile, 32 + 48 * k)) / 6);
        if (ice_follow ? !follow_capture(s, block, ctx, (ID3D11Texture2D *)tex)
                       : !mud_prepare(s, ctx, (ID3D11Texture2D *)tex)) {
            mud_release(s);
            return;
        }
    }
    if (b->terrain) {
        if (b->target != (ID3D11Texture2D *)tex || b->invalid || !follow_live(b)) {
            mud_release(s);
            return;
        }
        if (phase == 3 && !b->deferred) {
            follow_apply(s, ctx);
            mud_release(s);
            return;
        }
        spin_lock_acquire(&mud_lock);
        s->state = phase == 3 ? MUD_RECORD : MUD_MODEL_NEXT + phase;
        spin_lock_release(&mud_lock);
        return;
    }
    if (!phase) {
        if (b->staging) {
            mud_geometry(&b->geometry, tile, b->bounds, b->view, b->gen, b->flags);
            mud_z_attach(b, render);
        }
        guard_begin(b, ctx, (ID3D11Texture2D *)tex);
    } else if (b->target && b->target != (ID3D11Texture2D *)tex)
        b->invalid = 1;
    if (b->staging)
        ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)b->staging, 0, 0, phase * 256, 0,
                                           (ID3D11Resource *)tex, 0, NULL);
    if (phase == 3) {
        guard_end(b, ctx, (ID3D11Texture2D *)tex);
        if (!b->staging) {
            mud_unmeasured(s);
            return;
        }
    }
    spin_lock_acquire(&mud_lock);
    s->state = phase == 3 ? (b->deferred ? MUD_RECORD : MUD_READ) : MUD_MODEL_NEXT + phase;
    spin_lock_release(&mud_lock);
}

#include "ice_mud_seam.h"

static void ice_mud_stage(uintptr_t tile, uintptr_t render, unsigned phase, uintptr_t block)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (phase >= 4)
        mud_seam(tile, render, phase, block);
    else if (phase ? mud_serial != 0
                   : (ptr_ok(block) &&
                      (mud_active() || (ice_follow && guard_index(*(const unsigned *)(block + 80)) >= 0))))
        mud_record(tile, render, phase, block);
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}

static void ice_mud_wheel(uintptr_t w, const float *vertices, const unsigned *colors)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (mud_active() && ptr_ok(w)) {
        MudStamp stamp = { 0 };
        stamp.view = (unsigned)ice_view_seq;
        spin_lock_acquire(&ice_bridge.lock);
        stamp.gen = ice_bridge.generation;
        spin_lock_release(&ice_bridge.lock);
        stamp.body = ice_ptr(w, 24);
        stamp.depth = *(const unsigned *)(w + 376);
        for (unsigned j = 0; j < 6; j++)
            stamp.world[j] = (MudVertex){ vertices[j * 3], vertices[j * 3 + 2], (colors[j] >> 16) & 255 };
        spin_lock_acquire(&mud_inputs.lock);
        stamp.seq = ++mud_inputs.seq;
        mud_inputs.stamps[stamp.seq % 96] = stamp;
        spin_lock_release(&mud_inputs.lock);
        char line[512], *p = ice_mud_head(line, "[IceMudWheel] step=");
        p = pu(ps(p, " seq="), stamp.seq);
        p = pu(ps(p, " gen="), stamp.gen);
        p = scene_id(ps(p, " wheelBody="), stamp.body);
        p = scene_id(ps(p, " chassis="), ice_ptr(w, 16));
        p = px(ps(p, " depth="), stamp.depth, 8);
        p = px(ps(p, " move="), *(const unsigned *)(w + 364), 8);
        p = px(p, *(const unsigned *)(w + 368), 8);
        p = ps(p, " xzc=");
        for (unsigned k = 0; k < 6; k++) {
            p = px(p, ice_bits(vertices[k * 3]), 8);
            p = px(p, ice_bits(vertices[k * 3 + 2]), 8);
            p = px(p, (colors[k] >> 16) & 255, 2);
        }
        *p = 0;
        log_line(line);
    }
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}
#endif
