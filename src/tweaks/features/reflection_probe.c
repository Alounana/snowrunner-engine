#include "../tweaks_internal.h"

/* One independent, synchronous recording interval from C72524 to C726DB.
 * Never keep a game pointer for dereference beyond the call that owns it. */
typedef struct {
    DWORD owner;
    unsigned nested, mode, draw_count, seen;
    int enabled, drawing, continuous, reused;
    LARGE_INTEGER loop_start;
    RefCounts stats[2];
    RefPrevious last, current;
} RefThread;

static RefThread threads[64];
static uintptr_t image;
static unsigned dropped;
static ULONGLONG last_flush;
volatile LONG g_ref_active;
static int trial;

int ref_trial_active(void)
{
    return trial;
}

void ref_validate_sites(unsigned char *base, unsigned img, Locate *L)
{
    Found *slot = &L->s[S_REF_SLOT];
    if (img > 0x13e8fe0 && slot->found && slot->site == base + 0x116275e &&
        hexcmp(base + 0x1162700, "40564883ec20488bf1", 9) && hexcmp(base + 0x116273b, "33ffbd08000000488d5818", 11) &&
        hexcmp(base + 0x115e949, "e8b23d000084c0", 7) && hexcmp(base + 0x115b160, "48895c2408574883ec3080793800", 14) &&
        hexcmp(base + 0x115b20a, "488b43204c8d4c24204c8b17ba03000000488bcf448b400c41ff9218010000", 31) &&
        hexcmp(base + 0x13e8fc0, "4d85c90f848501000048895c2408", 14))
        slot->state = ST_OLD;
    else
        *slot = (Found){ 0 };
    int ok =
        img > 0x2269c00 && L->s[S_REF_BEGIN].site == base + 0xc72524 && L->s[S_REF_LOAD].site == base + 0xc72665 &&
        L->s[S_REF_DRAW].site == base + 0xc726ad && L->s[S_REF_END].site == base + 0xc726db &&
        L->s[S_REF_UPLOAD].site == base + 0x13fd92e &&
        hexcmp(base + 0x13fd8f0, "40534883ec408b412c488bd93941287d41488b8a702400004533c9488b43084533c0488b5338", 38) &&
        hexcmp(base + 0x115b1e6, "488b4b20488b53284c634110488bc849c1e002e88fbfd100", 24) &&
        hexcmp(base + 0x116275a, "488b5610e8fd89ffff4883c308", 13) &&
        !memcmp(base + 0x2269bc8, "ReflectionsWithTAA", sizeof("ReflectionsWithTAA")) &&
        !memcmp(base + 0x2269be0, "Reflections", sizeof("Reflections"));
    for (int i = S_REF_BEGIN; i <= S_REF_UPLOAD; ++i) {
        if (ok)
            L->s[i].state = ST_OLD;
        else
            L->s[i] = (Found){ 0 };
    }
}

static int complete(const Locate *L)
{
    if (trial && (!L->s[S_REF_SLOT].found || L->s[S_REF_SLOT].state != ST_OLD)) return 0;
    for (int i = S_REF_BEGIN; i <= S_REF_UPLOAD; ++i)
        if (!L->s[i].found || L->s[i].state != ST_OLD) return 0;
    return 1;
}

void ref_arm(const Locate *L, int offline)
{
    image = 0;
    trial = offline;
    HANDLE event = offline ? NULL : OpenEventW(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, REF_EVENT);
    if (!offline && !event) {
        event = OpenEventW(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, REF_TRIAL_EVENT);
        trial = event != NULL;
    }
    if (!offline && !event) return;
    if (complete(L) && (offline || (g_log_on && WaitForSingleObject(event, 0) == WAIT_TIMEOUT))) {
        image = (uintptr_t)L->s[S_REF_BEGIN].site - 0xc72524;
        memset(threads, 0, sizeof(threads));
        dropped = 0;
        last_flush = 0;
        if (event) {
            SetEvent(event);
            log_line(trial ? "[WATER_AB] armed fx=37 slot=4 bytes=464 alternating_ms=5000"
                           : "[WATER_CB] armed fx=37 slot=4 bytes=464 alternating_ms=2000");
        }
    } else if (event)
        log_line("[WATER_CB] unavailable");
    if (event) CloseHandle(event);
}

int ref_ready(const Locate *L)
{
    return image && complete(L) && (uintptr_t)L->s[S_REF_BEGIN].site == image + 0xc72524;
}

static RefThread *thread_for(DWORD tid)
{
    return &threads[(tid ^ (tid >> 2) ^ (tid >> 8)) & 63u];
}

static RefThread *owned(void)
{
    DWORD tid = GetCurrentThreadId();
    RefThread *t = thread_for(tid);
    return __atomic_load_n(&t->owner, __ATOMIC_ACQUIRE) == tid ? t : NULL;
}

static int same_binding(const RefPrevious *p, const RefPrevious *q)
{
    return p->ctx == q->ctx && p->effect == q->effect && p->technique == q->technique && p->device == q->device &&
           p->pool == q->pool && p->page == q->page && p->desc == q->desc && p->source == q->source;
}

void ref_compare(RefPrevious *prev, RefCounts *s, const RefPrevious *cur, int continuous)
{
    if (!cur->valid) {
        prev->valid = 0;
        s->missing++;
        return;
    }
    s->confirmed++;
    if (!prev->valid || !continuous || !same_binding(prev, cur)) {
        if (prev->valid) s->broken++;
        s->first++;
    } else {
        if (prev->stage != cur->stage || prev->resource != cur->resource) s->rotated++;
        if (memcmp(prev->bytes, cur->bytes, REF_SIZE) == 0)
            s->same++;
        else
            s->changed++;
    }
    *prev = *cur;
}

static unsigned char ref_begin_hook_impl(uintptr_t ctx, uintptr_t fx, uintptr_t tech, unsigned pass)
{
    typedef unsigned char (*Begin)(uintptr_t, uintptr_t, uintptr_t, unsigned);
    unsigned char result = ((Begin)(image + 0xd9fd30))(ctx, fx, tech, pass);
    DWORD tid = GetCurrentThreadId(), free_slot = 0;
    RefThread *t = thread_for(tid);
    if (!__atomic_compare_exchange_n(&t->owner, &free_slot, tid, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
        if (free_slot == tid) {
            t->nested++;
            t->enabled = 0;
        }
        __atomic_fetch_add(&dropped, 1u, __ATOMIC_RELAXED);
        return result;
    }
    t->mode = (unsigned)((GetTickCount64() / (trial ? 5000u : 2000u)) & 1u);
    if (trial) QueryPerformanceCounter(&t->loop_start);
    t->draw_count = 0;
    t->last.valid = 0;
    t->enabled = 0;
    RefCounts *s = &t->stats[t->mode];
    s->scopes++;
    if (result && ptr_ok(ctx) && ptr_ok(fx) && !pass && (tech == image + 0x2269bc8 || tech == image + 0x2269be0)) {
        uintptr_t effect = sr_rd_ptr(ctx, 13048);
        if (ptr_ok(effect) && effect == sr_rd_ptr(fx, 0) && sr_rd_u32(effect, 24) == 37 &&
            sr_rd_u32(ctx, 88 * 37 + 52) == pass) {
            t->current.ctx = ctx;
            t->current.effect = effect;
            t->current.technique = sr_rd_u32(ctx, 88 * 37 + 48);
            t->enabled = 1;
            if (tech == image + 0x2269bc8) s->taa++;
        }
    }
    if (!t->enabled) s->rejected++;
    return result;
}
TWK_HOOK_WRAP(unsigned char, ref_begin_hook, (uintptr_t ctx, uintptr_t fx, uintptr_t tech, unsigned pass),
              (ctx, fx, tech, pass))

static uintptr_t ref_load_hook_impl(uintptr_t block, unsigned index)
{
    typedef uintptr_t (*Load)(uintptr_t, unsigned);
    RefThread *t = owned();
    if (t && !t->nested) {
        t->last.valid = 0;
        t->stats[t->mode].loads++;
    }
    return ((Load)(image + 0xd2f460))(block, index);
}
TWK_HOOK_WRAP(uintptr_t, ref_load_hook, (uintptr_t block, unsigned index), (block, index))

static uintptr_t ref_end_hook_impl(uintptr_t terrain, uintptr_t output)
{
    typedef uintptr_t (*End)(uintptr_t, uintptr_t);
    RefThread *t = owned();
    if (t && t->nested)
        t->nested--;
    else if (t) {
        if (trial) {
            LARGE_INTEGER end;
            QueryPerformanceCounter(&end);
            t->stats[t->mode].loop_ticks += (uint64_t)(end.QuadPart - t->loop_start.QuadPart);
        }
        if (t->draw_count == 1) t->stats[t->mode].singles++;
        t->last.valid = 0;
        t->enabled = 0;
        __atomic_store_n(&t->owner, 0, __ATOMIC_RELEASE);
    }
    return ((End)(image + 0xc6e600))(terrain, output);
}
TWK_HOOK_WRAP(uintptr_t, ref_end_hook, (uintptr_t terrain, uintptr_t output), (terrain, output))

/* Check the previous allocation BEFORE the next draw can rotate the pool.
 * A new destination after allocation is counted separately, never reused. */
static int prior_bound(const RefPrevious *last, uintptr_t cb)
{
    if (!last->valid || sr_rd_ptr(cb, 8) != last->pool || sr_rd_ptr(cb, 16) != last->stage || sr_rd_u8(cb, 56) ||
        !sr_rd_u8(cb, 0))
        return 0;
    return sr_rd_u32(last->pool, 20) == last->page && sr_rd_u32(last->pool, 24) == last->index &&
           sr_rd_ptr(last->stage, 56) == last->resource;
}

static uintptr_t ref_draw_hook_impl(uintptr_t ctx, unsigned type, unsigned start, unsigned count)
{
    typedef uintptr_t (*Draw)(uintptr_t, unsigned, unsigned, unsigned);
    Draw native = (Draw)(image + 0x115e910);
    RefThread *t = owned();
    if (!t || t->nested) return native(ctx, type, start, count);
    RefCounts *s = &t->stats[t->mode];
    LARGE_INTEGER a, b;
    QueryPerformanceCounter(&a);
    t->draw_count++;
    s->draws++;
    int watch = t->mode && t->enabled && ctx == t->current.ctx && type == 4 && !start && count &&
                sr_rd_ptr(ctx, 13048) == t->current.effect && sr_rd_u32(ctx, 88 * 37 + 48) == t->current.technique &&
                sr_rd_u32(ctx, 88 * 37 + 52) == 0;
    if (watch) {
        uintptr_t cb = ctx + 10000;
        t->continuous = !trial && prior_bound(&t->last, cb);
        t->reused = 0;
        t->seen = 0;
        t->current.valid = 0;
        if (sr_rd_u8(cb, 56)) s->external++;
        t->drawing = 1;
        if (!trial) InterlockedIncrement(&g_ref_active);
    } else
        t->last.valid = 0;
    uintptr_t result = native(ctx, type, start, count);
    if (watch) {
        if (!trial) InterlockedDecrement(&g_ref_active);
        t->drawing = 0;
        if ((unsigned)result || !t->enabled) {
            s->failed++;
            t->last.valid = 0;
        } else if (trial && t->reused) {
            s->reused++;
        } else
            ref_compare(&t->last, s, &t->current, t->continuous);
    }
    QueryPerformanceCounter(&b);
    s->ticks += (uint64_t)(b.QuadPart - a.QuadPart);
    return result;
}
TWK_HOOK_WRAP(uintptr_t, ref_draw_hook, (uintptr_t ctx, unsigned type, unsigned start, unsigned count),
              (ctx, type, start, count))

static void snapshot(RefThread *t, uintptr_t device, uintptr_t res, uintptr_t stage, const void *src)
{
    RefPrevious *c = &t->current;
    uintptr_t ctx = c->ctx, cb = ctx + 10000;
    if (sr_rd_ptr(cb, 16) != stage || sr_rd_ptr(ctx, 88 * 37 + 72 + 4 * 8) != cb) return;
    c->valid = 0;
    if (++t->seen != 1 || sr_rd_u8(cb, 56) || sr_rd_ptr(ctx, 13048) != c->effect) return;
    c->desc = sr_rd_ptr(cb, 32);
    c->pool = sr_rd_ptr(cb, 8);
    c->source = sr_rd_ptr(cb, 40);
    uintptr_t backend = sr_rd_ptr(ctx, 16);
    if (!ptr_ok(c->desc) || !ptr_ok(c->pool) || !ptr_ok(c->source) || !ptr_ok(backend) ||
        sr_rd_ptr(backend, 0x2470) != device || sr_rd_u8(c->desc, 8) || sr_rd_u32(c->desc, 12) != 4)
        return;
    RefCounts *s = &t->stats[1];
    s->floats = sr_rd_u32(c->desc, 16);
    s->dirty_start = sr_rd_u32(stage, 40);
    s->dirty_end = sr_rd_u32(stage, 44);
    if (s->floats != REF_SIZE / 4 || s->dirty_start != 0 || s->dirty_end != REF_SIZE / 16 ||
        sr_rd_u32(stage, 32) != 0) {
        s->wrong_size++;
        return;
    }
    if (!ptr_ok((uintptr_t)src) || !res || sr_rd_ptr(stage, 8) != (uintptr_t)src || sr_rd_ptr(stage, 56) != res ||
        (sr_rd_u32(c->pool, 16) & 0x100c))
        return;
    c->device = device;
    c->backend = backend;
    c->cpu_data = (uintptr_t)src;
    c->table = sr_rd_ptr(c->pool, 0);
    c->flags = sr_rd_u32(c->pool, 16) & 0xffffu;
    c->stage = stage;
    c->resource = res;
    c->page = sr_rd_u32(c->pool, 20);
    c->index = sr_rd_u32(c->pool, 24);
    memcpy(c->bytes, src, REF_SIZE);
    if (memcmp(c->bytes, (const void *)c->source, REF_SIZE)) {
        t->stats[1].mismatch++;
        return;
    }
    c->valid = 1;
}

static void ref_upload_hook_impl(uintptr_t device, uintptr_t res, uintptr_t stage, uintptr_t box, const void *src,
                                 unsigned pitch, unsigned depth)
{
    typedef void (*Update)(uintptr_t, uintptr_t, unsigned, uintptr_t, const void *, unsigned, unsigned);
    Update native = (Update)sr_rd_ptr(sr_rd_ptr(device, 0), 0x180);
    RefThread *t = owned();
    if (t && t->drawing && t->enabled && !t->nested && !box && !pitch && !depth) snapshot(t, device, res, stage, src);
    native(device, res, 0, box, src, pitch, depth);
}
TWK_HOOK_WRAP_VOID(ref_upload_hook,
                   (uintptr_t device, uintptr_t res, uintptr_t stage, uintptr_t box, const void *src, unsigned pitch,
                    unsigned depth),
                   (device, res, stage, box, src, pitch, depth))

/* Match the native 115B20A binding, including the stage mask. Rebind through
 * the engine rather than assuming VS/PS state survived the preceding draw.
 * The allocator owns both pages; only its current, clean, full slot qualifies. */
typedef struct {
    uintptr_t buffer;
    uint32_t offset;
    uint16_t count, flags;
} RefBinding;
_Static_assert(sizeof(RefBinding) == 16 && offsetof(RefBinding, flags) == 14, "binding ABI");

int ref_try_rebind(const RefPrevious *p, uintptr_t cb, uintptr_t backend, uintptr_t ctx, uintptr_t image_base)
{
    if (!p->valid || ctx != p->ctx || backend != p->backend || !ptr_ok(ctx) || !ptr_ok(backend) || cb != ctx + 10000 ||
        sr_rd_ptr(ctx, 16) != backend || sr_rd_ptr(ctx, 13048) != p->effect ||
        sr_rd_ptr(ctx, 88 * 37 + 72 + 4 * 8) != cb || sr_rd_u32(ctx, 88 * 37 + 48) != p->technique ||
        sr_rd_u32(ctx, 88 * 37 + 52) || !ptr_ok(p->effect) || sr_rd_u32(p->effect, 24) != 37 ||
        sr_rd_ptr(backend, 0x2470) != p->device || sr_rd_u8(cb, 56) || !sr_rd_u8(cb, 0) ||
        sr_rd_ptr(cb, 32) != p->desc || sr_rd_ptr(cb, 40) != p->source || sr_rd_ptr(cb, 8) != p->pool ||
        sr_rd_ptr(cb, 16) != p->stage || sr_rd_u32(cb, 24) || !ptr_ok(p->desc) || !ptr_ok(p->pool) ||
        sr_rd_u8(p->desc, 8) || sr_rd_u32(p->desc, 12) != 4 || sr_rd_u32(p->desc, 16) != REF_SIZE / 4)
        return 0;
    if (!ptr_ok(p->table) || sr_rd_ptr(p->pool, 0) != p->table || p->page > 1 || p->index >= sr_rd_u32(p->pool, 8) ||
        p->index >= sr_rd_u32(p->pool, 12) || (p->flags & 0x100d) || (sr_rd_u32(p->pool, 16) & 0xffffu) != p->flags ||
        sr_rd_u32(p->pool, 20) != p->page || sr_rd_u32(p->pool, 24) != p->index ||
        sr_rd_u32(p->pool, 28) != REF_SIZE / 16 || sr_rd_ptr(p->table, (size_t)p->index * 16 + p->page * 8) != p->stage)
        return 0;
    uintptr_t stage = p->stage;
    if (!ptr_ok(stage) || !ptr_ok(p->resource) || !ptr_ok(p->cpu_data) || !ptr_ok(p->source) ||
        sr_rd_ptr(stage, 8) != p->cpu_data || sr_rd_ptr(stage, 24) != p->resource ||
        sr_rd_ptr(stage, 56) != p->resource || sr_rd_u32(stage, 32) || sr_rd_u32(stage, 40) != REF_SIZE / 16 ||
        sr_rd_u32(stage, 44) || sr_rd_u32(stage, 48) != REF_SIZE / 16)
        return 0;
    uintptr_t vt = sr_rd_ptr(backend, 0);
    if (!ptr_ok(vt) || sr_rd_ptr(vt, 0x118) != image_base + 0x13e8fc0) return 0;
    if (memcmp((const void *)p->source, p->bytes, REF_SIZE) || memcmp((const void *)p->cpu_data, p->bytes, REF_SIZE))
        return -1;
    typedef void (*Bind)(uintptr_t, unsigned, unsigned, const RefBinding *);
    RefBinding binding = { p->resource, 0, REF_SIZE / 16, (uint16_t)p->flags };
    ((Bind)(image_base + 0x13e8fc0))(backend, 3, 4, &binding);
    return 1;
}

static void ref_slot_hook_impl(uintptr_t cb, uintptr_t backend, uintptr_t ctx, uintptr_t caller)
{
    typedef void (*Submit)(uintptr_t, uintptr_t);
    Submit native = (Submit)(image + 0x115b160);
    RefThread *t = owned();
    if (!t || !t->drawing || !t->enabled || t->nested || caller != image + 0x115e94e || ctx != t->current.ctx ||
        t->seen || t->reused) {
        if (t && t->drawing) {
            t->enabled = 0;
            t->last.valid = 0;
        }
        native(cb, backend);
        return;
    }
    if (t->last.valid) {
        int hit = ref_try_rebind(&t->last, cb, backend, ctx, image);
        if (hit > 0) {
            t->reused = 1;
            return;
        }
        t->last.valid = 0;
        t->stats[1].fallback++;
        if (hit < 0) t->stats[1].changed_source++;
    }
    /* Only an actual native upload followed by a successful draw seeds reuse. */
    InterlockedIncrement(&g_ref_active);
    native(cb, backend);
    InterlockedDecrement(&g_ref_active);
}
TWK_HOOK_WRAP_VOID(ref_slot_hook, (uintptr_t cb, uintptr_t backend, uintptr_t ctx, uintptr_t caller),
                   (cb, backend, ctx, caller))

/* The engine worker drains completed scopes. A busy render thread never waits
 * for logging and rolls forward into the next interval. */
void ref_flush(ULONGLONG now, int force)
{
    if (!image || (!force && now - last_flush < 1000)) return;
    last_flush = now;
    LARGE_INTEGER hz;
    QueryPerformanceFrequency(&hz);
    unsigned lost = __atomic_exchange_n(&dropped, 0u, __ATOMIC_RELAXED);
    RefCounts sums[2] = { 0 };
    for (unsigned i = 0; i < 64; ++i) {
        RefThread *t = &threads[i];
        DWORD free_slot = 0;
        if (!__atomic_compare_exchange_n(&t->owner, &free_slot, MAXDWORD, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
            continue;
        for (int j = 0; j < 2; ++j) {
            RefCounts *s = &sums[j], *v = &t->stats[j];
            s->scopes += v->scopes;
            s->draws += v->draws;
            s->singles += v->singles;
            s->first += v->first;
            s->same += v->same;
            s->changed += v->changed;
            s->rotated += v->rotated;
            s->broken += v->broken;
            s->external += v->external;
            s->wrong_size += v->wrong_size;
            s->missing += v->missing;
            s->failed += v->failed;
            s->loads += v->loads;
            s->rejected += v->rejected;
            s->taa += v->taa;
            s->confirmed += v->confirmed;
            s->mismatch += v->mismatch;
            if (v->floats) {
                s->floats = v->floats;
                s->dirty_start = v->dirty_start;
                s->dirty_end = v->dirty_end;
            }
            s->ticks += v->ticks;
            s->loop_ticks += v->loop_ticks;
            s->reused += v->reused;
            s->fallback += v->fallback;
            s->changed_source += v->changed_source;
            *v = (RefCounts){ 0 };
        }
        __atomic_store_n(&t->owner, 0, __ATOMIC_RELEASE);
    }
    for (unsigned j = 0; j < 2; ++j) {
        RefCounts *s = &sums[j];
        if (!s->scopes && !lost) continue;
        char line[640], *p = ps(line, trial ? "[WATER_AB]" : "[WATER_CB]");
#define REF_FIELD(key, val) p = pu(ps(p, " " #key "="), (unsigned)(val))
        REF_FIELD(ms, now);
        if (trial) {
            REF_FIELD(reuse, j);
            REF_FIELD(saved, s->reused);
            REF_FIELD(fallback, s->fallback);
            REF_FIELD(changed, s->changed_source);
            REF_FIELD(loop_us, (double)s->loop_ticks * 1e6 / (double)hz.QuadPart);
        } else {
            REF_FIELD(probe, j);
        }
        REF_FIELD(scopes, s->scopes);
        REF_FIELD(taa, s->taa);
        REF_FIELD(draws, s->draws);
        REF_FIELD(single, s->singles);
        REF_FIELD(us, (double)s->ticks * 1e6 / (double)hz.QuadPart);
        REF_FIELD(ok, s->confirmed);
        REF_FIELD(first, s->first);
        REF_FIELD(same, s->same);
        REF_FIELD(diff, s->changed);
        REF_FIELD(rotate, s->rotated);
        REF_FIELD(reset, s->broken);
        REF_FIELD(load, s->loads);
        REF_FIELD(ext, s->external);
        REF_FIELD(size, s->wrong_size);
        REF_FIELD(floats, s->floats);
        REF_FIELD(lo, s->dirty_start);
        REF_FIELD(hi, s->dirty_end);
        REF_FIELD(miss, s->missing);
        REF_FIELD(fail, s->failed);
        REF_FIELD(reject, s->rejected);
        REF_FIELD(mismatch, s->mismatch);
        REF_FIELD(drop, lost);
#undef REF_FIELD
        *p = 0;
        log_line(line);
        lost = 0;
    }
}
