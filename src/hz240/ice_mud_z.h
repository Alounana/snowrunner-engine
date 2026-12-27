#ifndef SR_ICE_MUD_Z_H
#define SR_ICE_MUD_Z_H
/* Single-player DX11 observation only. Producer owns one reference until the
 * next projection. Each deferred tile retains the immutable snapshots until
 * its own four-band readback is complete. Never map a deferred context. */
enum { Z_POOL = 4, Z_CAP = 12, Z_MODELS = 48 };
typedef struct {
    uintptr_t model, asset;
    unsigned kind, end;
    float box[6];
} MudZModel;
typedef struct {
    ID3D11Texture2D *tex;
    unsigned model, record, draw;
} MudZSample;
typedef struct MudProjection {
    volatile LONG refs;
    unsigned serial, view, fmt, count, partial, draws, n, ready, pending, last;
    uintptr_t list, render, owner, records;
    ID3D11Texture2D *aux;
    float area[7];
    MudZModel models[Z_MODELS];
    MudZSample samples[Z_CAP];
    ID3D11Texture2D *source; /* borrowed only inside DC5FE0 */
} MudProjection;
typedef struct {
    volatile LONG tid;
    MudProjection *frame;
} MudZThread;
static MudProjection mud_z_pool[Z_POOL];
static MudZThread mud_z_threads[16];
static volatile LONG mud_z_serial;

static void mud_z_drop(MudProjection *f)
{
    if (!f) return;
    /* -1 reserves the final release against a concurrent allocator. */
    for (;;) {
        LONG n = InterlockedCompareExchange(&f->refs, 0, 0);
        if (InterlockedCompareExchange(&f->refs, n == 1 ? -1 : n - 1, n) != n) continue;
        if (n == 1) {
            if (f->aux) f->aux->lpVtbl->Release(f->aux);
            for (unsigned i = 0; i < f->n; i++)
                if (f->samples[i].tex) f->samples[i].tex->lpVtbl->Release(f->samples[i].tex);
            InterlockedExchange(&f->refs, 0);
        }
        return;
    }
}

static MudZThread *mud_z_thread(int create)
{
    LONG tid = (LONG)GetCurrentThreadId();
    for (unsigned i = 0; i < 16; i++) {
        MudZThread *t = &mud_z_threads[i];
        LONG prev = InterlockedCompareExchange(&t->tid, create ? tid : 0, 0);
        if (prev == tid || (!prev && create)) return t;
    }
    return NULL;
}
static void mud_z_reset(MudZThread *t)
{
    MudProjection *f = t->frame;
    t->frame = NULL;
    mud_z_drop(f);
}
static void mud_z_begin(MudZThread *t, uintptr_t list, uintptr_t area, uintptr_t render)
{
    mud_z_reset(t);
    /* Consecutive views for tracking followed by a cooldown. */
    unsigned view = (unsigned)ice_view_seq;
    if ((view & 63u) >= 24 || !ptr_ok(area) || !ptr_ok(render)) return;
    for (unsigned i = 0; i < Z_POOL; i++) {
        MudProjection *f = &mud_z_pool[i];
        if (InterlockedCompareExchange(&f->refs, 1, 0) != 0) continue;
        memset(&f->serial, 0, sizeof(*f) - offsetof(MudProjection, serial));
        f->serial = (unsigned)InterlockedIncrement(&mud_z_serial);
        f->view = view;
        f->list = list;
        f->render = render;
        memcpy(f->area, (const void *)area, sizeof(f->area));
        t->frame = f;
        return;
    }
    mud_miss("zpool", view);
}
static unsigned mud_z_model(const MudProjection *f, unsigned record)
{
    for (unsigned i = 0; i < f->count; i++)
        if (record < f->models[i].end) return i + 1;
    return 0;
}
static void mud_z_model_add(MudProjection *f, uintptr_t model, unsigned kind, unsigned end)
{
    if (!ptr_ok(model) || f->count >= Z_MODELS || end > 65536 || (f->count && end < f->models[f->count - 1].end)) {
        f->partial |= 1;
        return;
    }
    MudZModel *m = &f->models[f->count++];
    m->model = model;
    m->asset = ice_ptr(model, 96);
    m->kind = kind;
    m->end = end;
    memcpy(m->box, (const void *)(model + 204), sizeof(m->box));
}
static ID3D11Texture2D *mud_z_tex(uintptr_t pool, unsigned off)
{
    uintptr_t outer = ice_ptr(pool, off);
    uintptr_t image = ptr_ok(outer) ? ice_ptr(outer, 24) : 0;
    uintptr_t tex = ptr_ok(image) ? ice_ptr(image, 320) : 0;
    return ptr_ok(tex) ? (ID3D11Texture2D *)tex : NULL;
}
static unsigned mud_z_size(unsigned fmt)
{
    switch (fmt) {
    case DXGI_FORMAT_R32G8X24_TYPELESS:
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return 8;
    case DXGI_FORMAT_R16_TYPELESS:
    case DXGI_FORMAT_D16_UNORM: return 2;
    case DXGI_FORMAT_R24G8_TYPELESS:
    case DXGI_FORMAT_D24_UNORM_S8_UINT:
    case DXGI_FORMAT_R32_TYPELESS:
    case DXGI_FORMAT_D32_FLOAT: return 4;
    default: return 0;
    }
}
static ID3D11Texture2D *mud_z_copy(ID3D11DeviceContext *ctx, ID3D11Texture2D *src, ID3D11Texture2D *dst)
{
    if (!dst) {
        D3D11_TEXTURE2D_DESC d = { 0 };
        src->lpVtbl->GetDesc(src, &d);
        if (d.Width != 1024 || d.Height != 1024 || d.MipLevels != 1 || d.ArraySize != 1 || d.SampleDesc.Count != 1)
            return NULL;
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = d.MiscFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ID3D11Device *dev = NULL;
        ctx->lpVtbl->GetDevice(ctx, &dev);
        if (!dev) return NULL;
        HRESULT hr = dev->lpVtbl->CreateTexture2D(dev, &d, NULL, &dst);
        dev->lpVtbl->Release(dev);
        if (FAILED(hr) || !dst) return NULL;
    }
    ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)dst, (ID3D11Resource *)src);
    return dst;
}
static void mud_z_snap(MudProjection *f, unsigned model, unsigned rec, int final)
{
    if (!f->source) return;
    MudZSample *s = NULL;
    if (!final && f->n > 1 && f->samples[f->n - 1].model == model)
        s = &f->samples[f->n - 1];
    else {
        if (f->n >= (unsigned)(Z_CAP - !final)) {
            f->partial |= 2;
            return;
        }
        s = &f->samples[f->n++];
    }
    s->model = model;
    s->record = rec;
    s->draw = f->draws;
    s->tex = mud_z_copy((ID3D11DeviceContext *)f->owner, f->source, s->tex);
    if (!s->tex) {
        f->partial |= 4;
        mud_miss("zcopy", f->fmt);
    }
}
static void mud_z_open(MudProjection *f, uintptr_t pool)
{
    uintptr_t native = ice_ptr(f->render, 16);
    if (!ptr_ok(native) || !ptr_ok(pool)) return;
    uintptr_t method = ice_ptr(ice_ptr(native, 0), 648);
    if (!ptr_ok(method) || !hexcmp((const unsigned char *)method, "488b89702400004d8bc84c8b8240010000", 17)) return;
    f->owner = ice_ptr(native, 9328);
    f->records = ice_ptr(f->list, 48);
    ID3D11Texture2D *tex = mud_z_tex(pool, 672);
    if (!tex || !ptr_ok(f->owner) || !ptr_ok(f->records)) {
        mud_miss("zsrc", 0);
        return;
    }
    D3D11_TEXTURE2D_DESC d = { 0 };
    tex->lpVtbl->GetDesc(tex, &d);
    f->fmt = d.Format;
    if (!mud_z_size(d.Format) || !(d.BindFlags & D3D11_BIND_DEPTH_STENCIL)) {
        mud_miss("zfmt", d.Format);
        return;
    }
    f->aux = mud_z_tex(pool, 680);
    if (f->aux) f->aux->lpVtbl->AddRef(f->aux);
    f->source = tex;
    mud_z_snap(f, 0, 0, 0);
}
static void mud_z_draw(MudProjection *f, uintptr_t record)
{
    if (!f->source) return;
    if (record < f->records || ((record - f->records) % 128) || ((record - f->records) / 128) >= 65536) {
        f->partial |= 8;
        return;
    }
    unsigned r = (unsigned)((record - f->records) / 128);
    unsigned model = mud_z_model(f, r);
    if (!model) f->partial |= 16;
    /* Observe immediately BEFORE the next model. One full depth copy
     * per contiguous run, independent of the number of submesh draws. */
    if (f->draws && f->pending != model) mud_z_snap(f, f->pending, f->last, 0);
    f->pending = model;
    f->last = r;
    ++f->draws;
}
static void mud_z_close(MudProjection *f)
{
    if (f->draws)
        mud_z_snap(f, f->pending, f->last, 0);
    else
        f->partial |= 32;
    mud_z_snap(f, 0, 0, 1);
    f->source = NULL;
    f->ready = 1;
}
static void mud_z_truck(uintptr_t truck, uintptr_t substance)
{
    if (!ptr_ok(truck) || !ptr_ok(substance)) return;
    uintptr_t start = ice_ptr(truck, 488), end = ice_ptr(truck, 496);
    unsigned n = ptr_ok(start) && end >= start && end - start <= 512 ? (unsigned)((end - start) / 8) : 0;
    for (unsigned j = 0; j <= n; j++) {
        uintptr_t m = j ? ice_ptr(start, 8 * (j - 1)) : ice_ptr(truck, 96);
        char line[320], *p = ice_mud_head(line, "[IceMudOwner] step=");
        p = scene_id(ps(p, " substance="), substance);
        p = scene_id(ps(p, " truck="), truck);
        p = pu(ps(p, " part="), j);
        p = scene_id(ps(p, " model="), m);
        *p = 0;
        log_line(line);
    }
}
static void ice_mud_z(uintptr_t list, uintptr_t arg, unsigned phase, uintptr_t fourth)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (!mud_active()) goto out;
    if (!phase) {
        mud_z_truck(list, arg);
        goto out;
    }
    if ((phase == 6 || phase == 7) && fourth != (uintptr_t)GetModuleHandleW(NULL) + 0xc317ad) goto out;
    MudZThread *t = mud_z_thread(phase == 1);
    if (!t) goto out;
    if (phase == 1) {
        mud_z_begin(t, list, arg, fourth);
        goto out;
    }
    MudProjection *f = t->frame;
    if (!f || f->list != list || f->ready) goto out;
    if (phase <= 4)
        mud_z_model_add(f, arg, phase, *(const unsigned *)(list + 64));
    else if (phase == 5 && f->render == fourth)
        mud_z_open(f, arg);
    else if (phase == 6 || phase == 7)
        mud_z_draw(f, arg);
    else if (phase == 8) {
        if (f->source)
            mud_z_close(f);
        else {
            f->partial |= 64;
            f->ready = 1;
        }
        /* Keep CPU identity and candidate bounds even on a backend miss. */
        for (unsigned i = 0; i < f->count; i++) {
            const MudZModel *m = &f->models[i];
            char line[448], *p = pu(ps(line, "[IceMudCandidate] serial="), f->serial);
            p = pu(ps(p, " view="), f->view);
            p = pu(ps(p, " queue="), m->kind);
            p = pu(ps(p, " end="), m->end);
            p = pu(ps(p, " draws="), f->draws);
            p = pu(ps(p, " partial="), f->partial);
            p = scene_id(ps(p, " model="), m->model);
            p = scene_id(ps(p, " asset="), m->asset);
            p = ps(p, " box=");
            for (unsigned j = 0; j < 6; j++)
                p = px(p, ice_bits(m->box[j]), 8);
            *p = 0;
            log_line(line);
        }
    }
out:
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}

static void mud_z_attach(MudBatch *b, uintptr_t render)
{
    MudZThread *t = mud_z_thread(0);
    MudProjection *f = t ? t->frame : NULL;
    if (!f || !f->ready || f->owner != b->owner || f->render != render || f->view != b->view || !(b->flags & 1)) return;
    InterlockedIncrement(&f->refs);
    b->projection = f;
    ID3D11Texture2D *tex = f->aux;
    if (tex) {
        D3D11_TEXTURE2D_DESC d = { 0 };
        tex->lpVtbl->GetDesc(tex, &d);
        b->auxfmt = d.Format;
        if (mud_format(d.Format).bpp && d.BindFlags & D3D11_BIND_RENDER_TARGET)
            b->aux = mud_z_copy((ID3D11DeviceContext *)b->owner, tex, NULL);
    }
}
static int mud_z_xy(const float *a, const float *b, unsigned index, unsigned *xy)
{
    if (index >= 65536) return 0;
    for (unsigned j = 0; j < 2; j++) {
        if (!(a[j + 2] > 0 && b[j + 2] > 0)) return 0;
        float s = (b[j] - a[j]) * 1024.f / a[j + 2] +
                  (((index >> (8 * j)) & 255) + .5f) * b[j + 2] * 1024.f / (256.f * a[j + 2]);
        if (!(s >= 1 && s < 1023)) return 0;
        xy[j] = (unsigned)s;
    }
    return 1;
}
static char *mud_z_read(char *p, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, unsigned x, unsigned y, unsigned bpp)
{
    D3D11_MAPPED_SUBRESOURCE map = { 0 };
    if (!tex || !bpp ||
        FAILED(ctx->lpVtbl->Map(ctx, (ID3D11Resource *)tex, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &map)))
        return ps(p, "?");
    if (map.RowPitch >= 1024 * bpp && map.pData) {
        for (unsigned j = y - 1; j <= y + 1; j++) {
            const unsigned char *q = (const unsigned char *)map.pData + (size_t)j * map.RowPitch + (x - 1) * bpp;
            for (unsigned k = 0; k < 3 * bpp; k++)
                p = px(p, q[k], 2);
        }
    } else
        p = ps(p, "?");
    ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)tex, 0);
    return p;
}
static void mud_z_point(const MudBatch *b, unsigned index, unsigned control)
{
    const MudProjection *f = b->projection;
    unsigned xy[2];
    if (!f || !mud_z_xy(f->area, b->bounds, index, xy)) return;
    ID3D11DeviceContext *ctx = (ID3D11DeviceContext *)b->immediate;
    char line[768], *p = pu(ps(line, "[IceMudZ] id="), b->id);
    p = pu(ps(p, " serial="), f->serial);
    p = pu(ps(p, " pixel="), index);
    p = pu(ps(p, " control="), control);
    p = pu(ps(p, " x="), xy[0]);
    p = pu(ps(p, " y="), xy[1]);
    p = pu(ps(p, " draws="), f->draws);
    p = pu(ps(p, " partial="), f->partial);
    p = pu(ps(p, " samples="), f->n);
    p = pu(ps(p, " fmt="), f->fmt);
    p = pu(ps(p, " auxfmt="), b->auxfmt);
    p = ps(p, " area=");
    for (unsigned j = 0; j < 7; j++)
        p = px(p, ice_bits(f->area[j]), 8);
    p = mud_z_read(ps(p, " aux="), ctx, b->aux, xy[0], xy[1], mud_format(b->auxfmt).bpp);
    *p = 0;
    log_line(line);
    for (unsigned i = 0; i < f->n; i++) {
        const MudZSample *s = &f->samples[i];
        p = pu(ps(line, "[IceMudZDraw] id="), b->id);
        p = pu(ps(p, " pixel="), index);
        p = pu(ps(p, " i="), i);
        p = pu(ps(p, " draw="), s->draw);
        p = pu(ps(p, " record="), s->record);
        if (s->model) {
            const MudZModel *m = &f->models[s->model - 1];
            p = pu(ps(p, " queue="), m->kind);
            p = scene_id(ps(p, " model="), m->model);
            p = scene_id(ps(p, " asset="), m->asset);
            p = ps(p, " box=");
            for (unsigned j = 0; j < 6; j++)
                p = px(p, ice_bits(m->box[j]), 8);
        }
        p = mud_z_read(ps(p, " z="), ctx, s->tex, 1023 - xy[0], 1023 - xy[1], mud_z_size(f->fmt));
        *p = 0;
        log_line(line);
    }
}
static void mud_z_report(const MudBatch *b, const D3D11_MAPPED_SUBRESOURCE *map, unsigned index)
{
    if (!b->projection) return;
    mud_z_point(b, index, 0);
    unsigned x = index & 255, y = index >> 8;
    MudFormat fmt = mud_format(b->fmt);
    for (unsigned j = 0; j < b->geometry.clips; j++) {
        const float *r = (const float *)&b->geometry.rect[j];
        float l = fminf(r[0], r[2]), h = fmaxf(r[0], r[2]), t = fminf(r[1], r[3]), bot = fmaxf(r[1], r[3]);
        if (!(x >= l && x + 1 <= h && y >= t && y + 1 <= bot)) continue;
        for (int k = -8; k <= 8; k++) {
            int u = (int)x + k;
            if (!k || u < 0 || u > 255 || u < l || u + 1 > h) continue;
            const unsigned char *q = (const unsigned char *)map->pData + y * map->RowPitch + u * fmt.bpp;
            if (mud_red(q, fmt) != mud_red(q + 256 * map->RowPitch, fmt)) continue;
            unsigned pos = y * 256 + u;
            char line[224], *p = pu(ps(line, "[IceMudControl] id="), b->id);
            p = pu(ps(p, " pixel="), pos);
            p = mud_pixel(ps(p, " raw="), map->pData, map->RowPitch, fmt.bpp, pos);
            *p = 0;
            log_line(line);
            mud_z_point(b, pos, 1);
            return;
        }
    }
}
#endif
