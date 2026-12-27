#ifndef TWK_MATERIAL_PROBE_H
#define TWK_MATERIAL_PROBE_H

#define MATERIAL_EVENT L"Local\\SnowRunner.MaterialCB.Once.v1"

typedef struct {
    unsigned absent, empty, rejected, changed, same, external, unconditional, dirty, clean;
    uint64_t bytes, equal_bytes;
} MaterialCounts;

typedef uintptr_t (*MaterialLookup)(uintptr_t ctx, unsigned effect, unsigned char force);

void material_validate(unsigned char *base, unsigned img, Locate *L);
void material_arm(const Locate *L, int offline);
int material_ready(const Locate *L);
void material_flush(ULONGLONG now, int force);
void material_compare(MaterialCounts counts[2], uintptr_t table, uintptr_t record);
uintptr_t material_cb_hook(uintptr_t ctx, unsigned effect, unsigned char force, uintptr_t record);

#endif
