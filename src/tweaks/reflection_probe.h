#ifndef TWK_REFLECTION_PROBE_H
#define TWK_REFLECTION_PROBE_H

/* The event is transient. No INI or persistent rendering switch. */
#define REF_EVENT L"Local\\SnowRunner.WaterCB.Once.v1"
#define REF_TRIAL_EVENT L"Local\\SnowRunner.WaterCB.ReuseAB.v1"
#define REF_SIZE 464u
typedef struct {
    unsigned scopes, draws, singles, first, same, changed, rotated, broken, external, wrong_size, missing, failed,
        loads, rejected, taa, confirmed, mismatch, floats, dirty_start, dirty_end;
    unsigned reused, fallback, changed_source;
    uint64_t ticks, loop_ticks;
} RefCounts;

typedef struct {
    uintptr_t ctx, effect, device, desc, pool, source, stage, resource;
    uintptr_t backend, cpu_data, table;
    unsigned flags;
    unsigned technique, page, index;
    int valid;
    unsigned char bytes[REF_SIZE];
} RefPrevious;

extern volatile LONG g_ref_active;
int ref_trial_active(void);
void ref_slot_hook(uintptr_t cb, uintptr_t backend, uintptr_t ctx, uintptr_t caller);
int ref_try_rebind(const RefPrevious *last, uintptr_t cb, uintptr_t backend, uintptr_t ctx, uintptr_t image_base);
void ref_validate_sites(unsigned char *base, unsigned img, Locate *L);
void ref_arm(const Locate *L, int offline);
int ref_ready(const Locate *L);
void ref_flush(ULONGLONG now, int force);
void ref_compare(RefPrevious *prev, RefCounts *counts, const RefPrevious *cur, int continuous);

unsigned char ref_begin_hook(uintptr_t ctx, uintptr_t fx, uintptr_t tech, unsigned pass);
uintptr_t ref_load_hook(uintptr_t block, unsigned index);
uintptr_t ref_draw_hook(uintptr_t ctx, unsigned type, unsigned start, unsigned count);
uintptr_t ref_end_hook(uintptr_t terrain, uintptr_t output);
void ref_upload_hook(uintptr_t device, uintptr_t res, uintptr_t stage, uintptr_t box, const void *src, unsigned pitch,
                     unsigned depth);
#endif
