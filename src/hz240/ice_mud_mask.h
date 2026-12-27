#ifndef SR_ICE_MUD_MASK_H
#define SR_ICE_MUD_MASK_H

/* ICE-44 shadow only. Coordinates are candidates for RU 04-01, not a map
 * identity check. No result from this file may drive game-side writes. */
typedef struct {
    unsigned key;
    unsigned char pixels[65536];
} IceMaskTile;
#include "ice_mud_guard.h"
static struct {
    unsigned magic, checksum;
    IceMaskTile tiles[12];
} mud_fixture;
static int mud_fixture_ready;

#ifdef SR_ENGINE_MODULE
static void mud_mask_load(void)
{
    WCHAR dir[MAX_PATH], path[MAX_PATH + 32];
    guard_ready = mud_fixture_ready = 0;
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH);
    if (n && n < MAX_PATH) {
        guard_ready = guard_load(dir);
        log_line(guard_ready ? "[IceGuard] RU0401 loaded ICE49" : "[IceGuard] disabled");
        join_w(path, MAX_PATH + 32, dir, L"\\SR_Ice44_RU0401.bin");
        HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD got = 0;
            LARGE_INTEGER size;
            if (GetFileSizeEx(h, &size) && size.QuadPart == sizeof(mud_fixture) &&
                ReadFile(h, &mud_fixture, sizeof(mud_fixture), &got, NULL) && got == sizeof(mud_fixture) &&
                mud_fixture.magic == 0x34344d49) {
                unsigned hash = 2166136261u;
                const unsigned char *p = (const unsigned char *)mud_fixture.tiles;
                for (unsigned j = 0; j < sizeof(mud_fixture.tiles); j++)
                    hash = (hash ^ p[j]) * 16777619u;
                mud_fixture_ready = hash == mud_fixture.checksum && hash == 0x7765ea29u;
            }
            CloseHandle(h);
        }
    }
    log_line(mud_fixture_ready ? "[IceMask] RU0401 candidate loaded" : "[IceMask] unavailable");
}
#endif

static const unsigned char *mud_mask_find(unsigned key)
{
    int guard = guard_index(key);
    if (guard >= 0) return guard_file->tiles[guard].pixels;
    if (mud_fixture_ready)
        for (unsigned j = 0; j < 12; j++)
            if (mud_fixture.tiles[j].key == key) return mud_fixture.tiles[j].pixels;
    return NULL;
}

typedef struct {
    unsigned sample[3], drop[3];
    unsigned changed[3], lower[3], other, minx, maxx, minz, maxz, peak, index, before, after;
} IceMaskDiff;

/* Compare storage bytes, including alpha. Respect mapped row pitch.
 * Codes 0/1/2 = outside collision boxes / uncertain / inside ice field. */
static void mud_mask_diff(const unsigned char *mask, const unsigned char *data, size_t pitch, unsigned red, int packed,
                          IceMaskDiff *d)
{
    d->minx = d->minz = 256;
    for (unsigned z = 0; z < 256; z++) {
        const unsigned char *a = data + z * pitch, *b = a + 256 * pitch;
        for (unsigned x = 0; x < 256; x++, a += 4, b += 4) {
            if (!memcmp(a, b, 4)) continue;
            unsigned i = z * 256 + x, kind = packed ? guard_class(mask, i) : mask[i];
            if (kind > 2) kind = 1;
            unsigned drop = a[red] > b[red] ? (unsigned)(a[red] - b[red]) : 0;
            if (d->minx == 256 || drop > d->peak) {
                d->index = i;
                d->peak = drop;
                d->before = a[red];
                d->after = b[red];
            }
            if (!d->changed[kind] || drop > d->drop[kind]) {
                d->sample[kind] = i;
                d->drop[kind] = drop;
            }
            d->changed[kind]++;
            d->lower[kind] += drop != 0;
            if (a[2 - red] != b[2 - red] || a[1] != b[1] || a[3] != b[3]) d->other++;
            if (x < d->minx) d->minx = x;
            if (x > d->maxx) d->maxx = x;
            if (z < d->minz) d->minz = z;
            if (z > d->maxz) d->maxz = z;
        }
    }
}

static void mud_mask_report(const MudBatch *b, const D3D11_MAPPED_SUBRESOURCE *m)
{
    const unsigned char *mask = mud_mask_find(b->key);
    if (!mask || b->fmt != DXGI_FORMAT_B8G8R8A8_TYPELESS || !m->pData || m->RowPitch < 1024) return;
    if (!b->seam && (b->bounds[0] != 24.f * (b->key & 65535) - 1008.f ||
                     b->bounds[1] != 24.f * (b->key >> 16) - 1008.f || b->bounds[2] != 24 || b->bounds[3] != 24))
        return;
    for (unsigned k = 0; k < (b->seam ? 1u : 3u); k++) {
        IceMaskDiff d = { 0 };
        mud_mask_diff(mask, (const unsigned char *)m->pData + k * 256ull * m->RowPitch, m->RowPitch, 2,
                      guard_index(b->key) >= 0, &d);
        if (!b->seam && d.minx == 256) continue;
        char line[512], *p = pu(ps(line, "[IceMaskDiff] id="), b->id);
        p = pu(ps(p, " gen="), b->gen);
        p = pu(ps(p, " view="), b->view);
        p = pu(ps(p, " step="), b->step);
        p = pu(ps(p, " bx="), b->key & 65535);
        p = pu(ps(p, " bz="), b->key >> 16);
        p = scene_id(ps(p, " src="), b->src);
        p = scene_id(ps(p, " ctx="), b->owner);
        p = scene_id(ps(p, " cmd="), b->cmd);
        p = pu(ps(p, " pass="), b->seam ? 3 : k);
        for (unsigned i = 0; i < 3; i++)
            p = pu(ps(p, i ? "/" : " changed="), d.changed[i]);
        for (unsigned i = 0; i < 3; i++)
            p = pu(ps(p, i ? "/" : " lower="), d.lower[i]);
        p = pu(ps(p, " other="), d.other);
        if (d.minx != 256) {
            for (unsigned i = 0; i < 3; i++) {
                p = ps(p, i ? "/" : " samples=");
                if (d.changed[i]) {
                    p = pu(p, d.sample[i]);
                    p = pu(ps(p, ","), d.drop[i]);
                } else
                    p = ps(p, "-");
            }
            p = pu(ps(p, " box="), d.minx);
            p = pu(ps(p, "/"), d.minz);
            p = pu(ps(p, "/"), d.maxx);
            p = pu(ps(p, "/"), d.maxz);
            p = pu(ps(p, " pixel="), d.index);
            p = pu(ps(p, " class="), guard_index(b->key) >= 0 ? guard_class(mask, d.index) : mask[d.index]);
            p = pu(ps(p, " red="), d.before);
            p = pu(ps(p, "/"), d.after);
        }
        *p = 0;
        log_line(line);
    }
}
#endif
