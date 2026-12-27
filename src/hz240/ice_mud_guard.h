#ifndef SR_ICE_MUD_GUARD_H
#define SR_ICE_MUD_GUARD_H

/* Private RU 04-01 trial. Loaded once before patching. A tile index alone
 * never authorizes a copy. Verify two distinct live Ice placements. */
enum { GUARD_TILES = 937, GUARD_POSES = 166710 };
typedef struct {
    unsigned key;
    unsigned char pixels[16384];
} IcePackedTile;
typedef struct {
    unsigned magic, hash, count, tiles_n;
    unsigned char poses[GUARD_POSES][18];
    IcePackedTile tiles[GUARD_TILES];
} IceGuardFile;
_Static_assert(sizeof(IceGuardFile) == 18356352, "ICE-49 fixture layout");
typedef struct {
    unsigned char x, y, last_x, last_y;
} IceGuardBox;
typedef struct {
    unsigned n;
    IceGuardBox boxes[4096];
} IceGuardPlan;
static IceGuardFile *guard_file;
static IceGuardPlan *guard_plans;
static unsigned short guard_keys[84 * 84];

static unsigned guard_class(const unsigned char *pixels, unsigned i)
{
    return (pixels[i / 4] >> (2 * (i % 4))) & 3;
}
static int guard_ready;
static volatile LONG guard_fault;
static struct {
    unsigned gen, first, matched;
    uintptr_t terrain;
} guard_map;

/* Merge only equal covered spans or their fully covered subsets. */
static inline int guard_plan(IceGuardPlan *plan, const unsigned char *mask, unsigned char *work)
{
    plan->n = 0;
    for (unsigned i = 0; i < 65536; i++)
        work[i] = (unsigned char)guard_class(mask, i);
    for (unsigned i = 0; i < 65536; i++) {
        if (work[i] != 2) continue;
        unsigned x = i % 256, y = i / 256, w = 1, h = 0;
        while (x + w < 256 && work[i + w] == 2)
            ++w;
        while (y + h < 256) {
            unsigned j = 0;
            while (j < w && work[i + h * 256 + j] == 2)
                ++j;
            if (j < w) break;
            memset(work + i + h * 256, 0, w);
            ++h;
        }
        if (plan->n >= 4096) return 0;
        plan->boxes[plan->n++] = (IceGuardBox){ x, y, x + w - 1, y + h - 1 };
    }
    return plan->n != 0;
}

static inline int guard_prepare(void)
{
    if (guard_file->magic != 0x39344d49 || guard_file->count != GUARD_POSES || guard_file->tiles_n != GUARD_TILES)
        return 0;
    unsigned hash = 2166136261u;
    const unsigned char *bytes = (const unsigned char *)guard_file;
    for (unsigned i = 8; i < sizeof *guard_file; i++)
        hash = (hash ^ bytes[i]) * 16777619u;
    if (hash != 0xf9ee450au || hash != guard_file->hash) return 0;
    static unsigned char work[65536];
    memset(guard_keys, 0, sizeof guard_keys);
    for (unsigned i = 0; i < GUARD_TILES; i++) {
        unsigned key = guard_file->tiles[i].key, x = key & 65535, z = key >> 16;
        if (x >= 84 || z >= 84 || guard_keys[z * 84 + x] ||
            !guard_plan(&guard_plans[i], guard_file->tiles[i].pixels, work))
            return 0;
        guard_keys[z * 84 + x] = (unsigned short)(i + 1);
    }
    memset(&guard_map, 0, sizeof guard_map);
    guard_fault = 0;
    return 1;
}

static inline void guard_free(void)
{
    guard_ready = 0;
    if (guard_file) VirtualFree(guard_file, 0, MEM_RELEASE);
    if (guard_plans) VirtualFree(guard_plans, 0, MEM_RELEASE);
    guard_file = NULL;
    guard_plans = NULL;
}

static inline int guard_read_file(const WCHAR *path)
{
    guard_free();
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    DWORD got = 0;
    LARGE_INTEGER len;
    guard_file = VirtualAlloc(NULL, sizeof *guard_file, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    guard_plans = VirtualAlloc(NULL, GUARD_TILES * sizeof *guard_plans, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    int ok = guard_file && guard_plans && GetFileSizeEx(f, &len) && len.QuadPart == sizeof *guard_file &&
             ReadFile(f, guard_file, sizeof *guard_file, &got, NULL) && got == sizeof *guard_file;
    CloseHandle(f);
    if (!ok || !guard_prepare()) {
        guard_free();
        return 0;
    }
    return 1;
}

#ifdef SR_ENGINE_MODULE
static int guard_load(const WCHAR *dir)
{
    WCHAR path[MAX_PATH + 32];
    join_w(path, MAX_PATH + 32, dir, L"\\SR_Ice49_Map_RU0401.bin");
    return guard_read_file(path);
}
#endif

static int guard_index(unsigned key)
{
    unsigned x = key & 65535, z = key >> 16;
    return guard_ready && x < 84 && z < 84 ? (int)guard_keys[z * 84 + x] - 1 : -1;
}

static unsigned guard_lookup(const unsigned char *pose)
{
    unsigned lo = 0, hi = guard_file->count;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        int c = memcmp(pose, guard_file->poses[mid], 18);
        if (!c) return mid + 1;
        if (c < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return 0;
}

static void guard_note(uintptr_t manager, uintptr_t record)
{
    if (!guard_ready || (!ice_follow && g_ice_diagnostic != 4) || !ptr_ok(record)) return;
    uintptr_t terrain = ice_ptr(manager, 328);
    if (!ice_record(terrain, record, manager)) return;
    unsigned char pose[18];
    memcpy(pose, (const void *)(record + 24), 12);
    memcpy(pose + 12, (const void *)(record + 40), 4);
    memcpy(pose + 16, (const void *)(record + 46), 2);
    unsigned id = guard_lookup(pose);
    int announce = 0;
    spin_lock_acquire(&ice_bridge.lock);
    if (guard_map.gen != ice_bridge.generation || guard_map.terrain != terrain) {
        guard_map.gen = ice_bridge.generation;
        guard_map.terrain = terrain;
        guard_map.first = guard_map.matched = 0;
    }
    if (id && ice_near_valid(ice_bridge.pose) && !guard_map.matched) {
        if (!guard_map.first)
            guard_map.first = id;
        else if (id != guard_map.first)
            announce = guard_map.matched = 1;
    }
    spin_lock_release(&ice_bridge.lock);
    if (announce) log_line("[IceGuard] RU0401 matched");
}

static int guard_live(const MudBatch *b)
{
    if (!guard_ready || guard_fault || !ice_local() || !ice_enabled() || g_ice_diagnostic != 4 || !g_ice_refreeze)
        return 0;
    spin_lock_acquire(&ice_bridge.lock);
    int ok = guard_map.matched && guard_map.gen == b->gen && ice_bridge.generation == b->gen &&
             ice_near_valid(ice_bridge.pose);
    spin_lock_release(&ice_bridge.lock);
    return ok;
}

static void guard_drop(MudBatch *b)
{
    if (b->snapshot) b->snapshot->lpVtbl->Release(b->snapshot);
    if (b->target) b->target->lpVtbl->Release(b->target);
    b->snapshot = b->target = NULL;
}

static void guard_begin(MudBatch *b, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex)
{
    if (guard_index(b->key) < 0 || b->fmt != DXGI_FORMAT_B8G8R8A8_TYPELESS || !guard_live(b)) return;
    if (!b->seam && (b->bounds[0] != (b->key & 65535) * 24.f - 1008.f ||
                     b->bounds[1] != (b->key >> 16) * 24.f - 1008.f || b->bounds[2] != 24 || b->bounds[3] != 24))
        return;
    D3D11_TEXTURE2D_DESC desc;
    tex->lpVtbl->GetDesc(tex, &desc);
    if (desc.Width != 256 || desc.Height != 256 || desc.ArraySize != 1 || desc.SampleDesc.Count != 1 ||
        desc.Format != DXGI_FORMAT_B8G8R8A8_TYPELESS || !(desc.BindFlags & D3D11_BIND_RENDER_TARGET) ||
        desc.Usage != D3D11_USAGE_DEFAULT || desc.SampleDesc.Quality || !desc.MipLevels)
        return;
    ID3D11Device *dev = NULL, *owner = NULL;
    ctx->lpVtbl->GetDevice(ctx, &dev);
    tex->lpVtbl->GetDevice(tex, &owner);
    desc.BindFlags = desc.MiscFlags = desc.CPUAccessFlags = 0;
    desc.MipLevels = 1;
    int ok = dev && dev == owner && SUCCEEDED(dev->lpVtbl->CreateTexture2D(dev, &desc, NULL, &b->snapshot));
    if (owner) owner->lpVtbl->Release(owner);
    if (dev) dev->lpVtbl->Release(dev);
    if (!ok || !b->snapshot) {
        log_line("[IceGuard] snapshot unavailable");
        return;
    }
    b->target = tex;
    tex->lpVtbl->AddRef(tex);
    ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)b->snapshot, 0, 0, 0, 0, (ID3D11Resource *)tex, 0, NULL);
}

static void guard_copy(ID3D11DeviceContext *ctx, ID3D11Texture2D *target, ID3D11Texture2D *snapshot,
                       const IceGuardPlan *plan)
{
    for (unsigned j = 0; j < plan->n; j++) {
        const IceGuardBox *r = &plan->boxes[j];
        D3D11_BOX box = { r->x, r->y, 0, r->last_x + 1u, r->last_y + 1u, 1 };
        ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)target, 0, box.left, box.top, 0,
                                           (ID3D11Resource *)snapshot, 0, &box);
    }
}

static void guard_end(MudBatch *b, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex)
{
    if (!b->target) return;
    int idx = guard_index(b->key);
    if (idx >= 0 && !b->invalid && b->owner == (uintptr_t)ctx && b->target == tex && guard_live(b)) {
        guard_copy(ctx, tex, b->snapshot, &guard_plans[idx]);
        if (b->staging)
            ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)b->staging, 0, 0, b->seam ? 512 : 1024, 0,
                                               (ID3D11Resource *)tex, 0, NULL);
        b->protected_copy = 1;
    }
    guard_drop(b);
}

/* Compare restored pixels to the first band, every other pixel to the
 * native final band. Never wait for an in-flight device. */
static void guard_report(const MudBatch *b, const D3D11_MAPPED_SUBRESOURCE *m)
{
    int idx = guard_index(b->key);
    if (idx < 0) return;
    unsigned changed = 0, bad = 0, other = 0;
    if (b->protected_copy) {
        const unsigned char *mask = guard_file->tiles[idx].pixels;
        for (unsigned y = 0; y < 256; y++) {
            const unsigned char *a = (const unsigned char *)m->pData + y * m->RowPitch;
            const unsigned char *v = a + (b->seam ? 256 : 768) * m->RowPitch;
            const unsigned char *out = v + 256 * m->RowPitch;
            for (unsigned x = 0; x < 256; x++, a += 4, v += 4, out += 4) {
                int keep = guard_class(mask, y * 256 + x) == 2;
                if (keep && memcmp(a, v, 4)) {
                    changed++;
                    other += a[0] != v[0] || a[1] != v[1] || a[3] != v[3];
                }
                bad += memcmp(keep ? a : v, out, 4) != 0;
            }
        }
        if (bad || other) InterlockedExchange(&guard_fault, 1);
    }
    char line[256], *p = pu(ps(line, "[IceGuard] id="), b->id);
    p = pu(ps(p, " gen="), b->gen);
    p = pu(ps(p, " step="), b->step);
    p = pu(ps(p, " bx="), b->key & 65535);
    p = pu(ps(p, " bz="), b->key >> 16);
    p = pu(ps(p, " seam="), b->seam);
    p = pu(ps(p, " applied="), b->protected_copy);
    p = pu(ps(p, " changed="), changed);
    p = pu(ps(p, " bad="), bad);
    p = pu(ps(p, " other="), other);
    p = pu(ps(p, " fault="), guard_fault);
    *p = 0;
    log_line(line);
}
#endif
