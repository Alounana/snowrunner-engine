#ifndef SR_ICE_MUD_PIXELS_H
#define SR_ICE_MUD_PIXELS_H

#include <d3d11.h>
#include "ice_mud_geometry.h"

/* Copy four full subresources into the four bands of a private staging
 * texture. ICE-45 uses a separate post-restore band for eligible targets.
 * Treat all native addresses as correlation tokens outside their own call. */
typedef struct {
    unsigned bpp, red, bits;
} MudFormat;

static MudFormat mud_format(unsigned f)
{
    switch (f) {
    case DXGI_FORMAT_R8_UNORM:
    case DXGI_FORMAT_R8_TYPELESS: return (MudFormat){ 1, 0, 8 };
    case DXGI_FORMAT_R8G8_UNORM:
    case DXGI_FORMAT_R8G8_TYPELESS: return (MudFormat){ 2, 0, 8 };
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8X8_UNORM: return (MudFormat){ 4, 2, 8 };
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return (MudFormat){ 4, 0, 8 };
    case DXGI_FORMAT_R10G10B10A2_UNORM: return (MudFormat){ 4, 0, 10 };
    case DXGI_FORMAT_R16_UNORM: return (MudFormat){ 2, 0, 16 };
    case DXGI_FORMAT_R16G16_UNORM: return (MudFormat){ 4, 0, 16 };
    case DXGI_FORMAT_R16G16B16A16_UNORM: return (MudFormat){ 8, 0, 16 };
    case DXGI_FORMAT_R16_FLOAT: return (MudFormat){ 2, 0, 15 };
    case DXGI_FORMAT_R16G16_FLOAT: return (MudFormat){ 4, 0, 15 };
    case DXGI_FORMAT_R16G16B16A16_FLOAT: return (MudFormat){ 8, 0, 15 };
    default: return (MudFormat){ 0 };
    }
}

typedef struct {
    unsigned id, step, view, gen, key, flags, rects, fmt, deferred, tri[4];
    uintptr_t terrain, src, base, tile, cmd, owner, immediate;
    float bounds[4];
    ID3D11Texture2D *staging, *seam_source;
    unsigned seam, invalid, protected_copy;
    ID3D11Texture2D *snapshot, *target;
    struct MudProjection *projection;
    ID3D11Texture2D *aux;
    unsigned auxfmt;
    MudGeometry geometry;
} MudBatch;

typedef struct {
    unsigned count, drop, index;
} MudDelta;

static unsigned mud_red(const unsigned char *v, MudFormat f)
{
    if (f.bits == 8) return v[f.red];
    unsigned w = v[0] | ((unsigned)v[1] << 8);
    if (f.bits == 10) return w & 1023;
    /* Positive halves are order preserving. Reject non-finite and signed
     * samples rather than assigning them an unsigned depth. */
    if (f.bits == 15 && w >= 0x7c00) return 65536;
    return w;
}

static void mud_compare(const unsigned char *data, unsigned pitch, MudFormat f, MudDelta *delta)
{
    size_t band = (size_t)pitch * 256;
    for (unsigned y = 0; y < 256; y++) {
        const unsigned char *p = data + (size_t)y * pitch;
        for (unsigned x = 0; x < 256; x++, p += f.bpp) {
            unsigned a = mud_red(p, f);
            for (unsigned k = 0; k < 3; k++) {
                unsigned b = mud_red(p + (k + 1) * band, f);
                if (a > b && a <= 65535) {
                    ++delta[k].count;
                    if (a - b > delta[k].drop) {
                        delta[k].drop = a - b;
                        delta[k].index = y * 256 + x;
                    }
                }
                a = b;
            }
        }
    }
}

static char *mud_pixel(char *p, const unsigned char *data, unsigned pitch, unsigned size, unsigned index)
{
    const unsigned char *q = data + (size_t)(index >> 8) * pitch + (index & 255) * size;
    for (unsigned k = 0; k < 4; k++) {
        for (unsigned j = 0; j < size; j++)
            p = px(p, q[j], 2);
        q += (k < 3 ? (size_t)pitch * 256 : 0);
    }
    return p;
}

#include "ice_mud_mask.h"

static void mud_z_report(const MudBatch *, const D3D11_MAPPED_SUBRESOURCE *, unsigned);

static void mud_report(const MudBatch *b, const D3D11_MAPPED_SUBRESOURCE *map)
{
    MudFormat fmt = mud_format(b->fmt);
    if (!fmt.bpp || !map->pData || map->RowPitch < 256 * fmt.bpp) return;
    guard_report(b, map);
    mud_mask_report(b, map);
    if (b->seam) return;
    MudDelta delta[3] = { 0 };
    mud_compare(map->pData, map->RowPitch, fmt, delta);
    if (delta[0].count) mud_z_report(b, map, delta[0].index);
    char line[768], *p = pu(ps(line, "[IceMudStage] id="), b->id);
    p = pu(ps(p, " step="), b->step);
    p = pu(ps(p, " view="), b->view);
    p = pu(ps(p, " gen="), b->gen);
    p = pu(ps(p, " bx="), b->key & 65535);
    p = pu(ps(p, " bz="), b->key >> 16);
    p = scene_id(ps(p, " src="), b->src);
    p = scene_id(ps(p, " base="), b->base);
    p = pu(ps(p, " fmt="), b->fmt);
    p = pu(ps(p, " deferred="), b->deferred);
    p = pu(ps(p, " flags="), b->flags);
    p = pu(ps(p, " rects="), b->rects);
    p = ps(p, " bounds=");
    for (unsigned k = 0; k < 4; k++)
        p = px(p, ice_bits(b->bounds[k]), 8);
    p = ps(p, " tri=");
    for (unsigned k = 0; k < 4; k++)
        p = pu(k ? ps(p, "/") : p, b->tri[k]);
    p = ps(p, " lower=");
    for (unsigned k = 0; k < 3; k++)
        p = pu(k ? ps(p, "/") : p, delta[k].count);
    *p = 0;
    log_line(line);
    for (unsigned k = 0; k < 3; k++) {
        if (!delta[k].count) continue;
        unsigned index = delta[k].index;
        p = pu(ps(line, "[IceMudPixel] id="), b->id);
        p = pu(ps(p, " pass="), k);
        p = pu(ps(p, " x="), index & 255);
        p = pu(ps(p, " z="), index >> 8);
        p = mud_pixel(ps(p, " raw="), map->pData, map->RowPitch, fmt.bpp, index);
        *p = 0;
        log_line(line);
        mud_coverage(&b->geometry, b->id, index);
        if ((index & 255) >= 16 && (index & 255) < 240 && (index >> 8) >= 16 && (index >> 8) < 240) {
            p = pu(ps(line, "[IceMudAround] id="), b->id);
            p = pu(ps(p, " pixel="), index);
            p = ps(p, " raw=");
            p = mud_pixel(p, map->pData, map->RowPitch, fmt.bpp, index - 16);
            p = mud_pixel(p, map->pData, map->RowPitch, fmt.bpp, index + 16);
            p = mud_pixel(p, map->pData, map->RowPitch, fmt.bpp, index - 4096);
            p = mud_pixel(p, map->pData, map->RowPitch, fmt.bpp, index + 4096);
            *p = 0;
            log_line(line);
        }
    }
    /* The original five controls are useful only on the original tile.
     * Everywhere else the strongest actual changes above follow the truck. */
    if (b->key == ((13u << 16) | 30u)) {
        static const unsigned pos[] = { 210 * 256 + 209, 210 * 256 + 193, 210 * 256 + 225, 194 * 256 + 209,
                                        226 * 256 + 209 };
        if (delta[0].count || delta[1].count) mud_coverage(&b->geometry, b->id, pos[3]);
        for (unsigned k = 0; k < 5; k += 3) {
            p = pu(ps(line, "[IceMudFixed] id="), b->id);
            p = pu(ps(p, " first="), k);
            p = ps(p, " raw=");
            for (unsigned j = k; j < k + 3 && j < 5; j++)
                p = mud_pixel(p, map->pData, map->RowPitch, fmt.bpp, pos[j]);
            *p = 0;
            log_line(line);
        }
    }
}
#endif
