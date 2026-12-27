#ifndef SR_CORE_CAVE_RELOC_H
#define SR_CORE_CAVE_RELOC_H

/* ------------------------------------------------------------------ */
/* Generic assembly code cave table relocator (zero COFF relocs)      */
/* ------------------------------------------------------------------ */
#define SR_RK_RIP32 1
#define SR_RK_ABS64 2

typedef struct {
    uint16_t id;
    uint16_t size;
    uint32_t offset;
} SrCaveDesc;

typedef struct {
    uint16_t id;
    uint16_t patch_off;
    uint16_t next_off;
    uint8_t  kind;
    uint8_t  target_id;
} SrCaveReloc;

typedef struct {
    const uint8_t *blob_begin;
    const uint8_t *descs_begin;
    const uint8_t *descs_end;
    const uint8_t *relocs_begin;
    const uint8_t *relocs_end;
} SrCaveTable;

typedef const void *(*sr_cave_resolve_fn)(void *user_ctx, uint8_t target_id,
                                          const void *t0, const void *t1);

static inline int sr_cave_find_desc(const SrCaveTable *tbl, uint16_t cave_id, SrCaveDesc *out)
{
    const uint8_t *p;
    if (!tbl || !tbl->descs_begin || !tbl->descs_end || !out) return 0;
    for (p = tbl->descs_begin; p + sizeof(SrCaveDesc) <= tbl->descs_end; p += sizeof(SrCaveDesc)) {
        SrCaveDesc d;
        memcpy(&d, p, sizeof(SrCaveDesc));
        if (d.id == cave_id) {
            *out = d;
            return 1;
        }
    }
    return 0;
}

static inline unsigned char *sr_cave_emit(const SrCaveTable *tbl,
                                          unsigned char **cursor, const unsigned char *code_end,
                                          uint16_t cave_id,
                                          sr_cave_resolve_fn resolve_fn, void *user_ctx,
                                          const void *t0, const void *t1, int *err)
{
    SrCaveDesc desc;
    const uint8_t *rp;
    unsigned char *dst;

    if (!tbl || !tbl->blob_begin || !resolve_fn ||
        !sr_cave_find_desc(tbl, cave_id, &desc) ||
        !cursor || !*cursor || *cursor + desc.size > code_end) {
        if (err) *err = 1;
        return NULL;
    }

    dst = *cursor;
    memcpy(dst, tbl->blob_begin + desc.offset, desc.size);

    for (rp = tbl->relocs_begin; rp + sizeof(SrCaveReloc) <= tbl->relocs_end; rp += sizeof(SrCaveReloc)) {
        SrCaveReloc rel;
        const void *tgt;
        memcpy(&rel, rp, sizeof(SrCaveReloc));
        if (rel.id != cave_id) continue;
        tgt = resolve_fn(user_ctx, rel.target_id, t0, t1);
        if (!tgt || rel.patch_off > desc.size) {
            if (err) *err = 1;
            continue;
        }
        if (rel.kind == SR_RK_RIP32) {
            intptr_t diff;
            int32_t disp;
            if ((uint32_t)rel.patch_off + 4u > desc.size || rel.next_off > desc.size) {
                if (err) *err = 1;
                continue;
            }
            diff = (intptr_t)((uintptr_t)tgt - (uintptr_t)(dst + rel.next_off));
            if (diff < INT32_MIN || diff > INT32_MAX) {
                if (err) *err = 1;
                continue;
            }
            disp = (int32_t)diff;
            memcpy(dst + rel.patch_off, &disp, 4);
        } else if (rel.kind == SR_RK_ABS64) {
            uint64_t addr = (uint64_t)(uintptr_t)tgt;
            if ((uint32_t)rel.patch_off + 8u > desc.size) {
                if (err) *err = 1;
                continue;
            }
            memcpy(dst + rel.patch_off, &addr, 8);
        } else {
            if (err) *err = 1;
        }
    }

    *cursor = dst + desc.size;
    return dst;
}

#endif /* SR_CORE_CAVE_RELOC_H */
