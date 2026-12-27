#include "../tweaks_internal.h"

/* CPU-side observation only. The native lookup and both subsequent copies,
 * flag stores and texture bindings remain in their original order. */
typedef struct {
    unsigned busy;
    MaterialCounts counts[2];
} MaterialShard;

static _Alignas(64) MaterialShard shards[64];
static unsigned dropped;
static ULONGLONG last_flush;
static MaterialLookup lookup;

void material_validate(unsigned char *base, unsigned img, Locate *L)
{
    Found *s = &L->s[S_MATERIAL_CB];
    /* RBX = material, table result = RAX. Check both byte ranges including
     * the masked indices for slot 5 and both native memcpy calls. */
    if (img > 0x1182fb0 && s->found && s->site == base + 0x1163f25 &&
        hexcmp(base + 0x1182fa0, "448bda4c8bc94d6bd3584c03d141807a", 16) &&
        hexcmp(base + 0x115b160, "48895c2408574883ec30807938", 13) &&
        hexcmp(base + 0x1163ef2,
               "4b8d1c8048c1e3044903d9f6434c030f84090100008b51184885ed4889742430480f442de6c68501"
               "4533c0488bcd48897c2438e876f00100",
               56) &&
        hexcmp(base + 0x1163f2a,
               "440fb64349488bf84584c07431440fb64b48488b4b18488b40384a8d1489410fb6c8412bc9c60000"
               "488b4028c1e1024c63c14963c9488d0c88e82532d100440fb6534b41f6c27f743d440fb6434a488b"
               "03418bc883e17f4183e07f458bc8488d1488488b4f40410fb6c283e07f412bc0c1e0024c63c0488b"
               "4128c601004a8d0c88e8dd31d100",
               134))
        s->state = ST_OLD;
    else
        *s = (Found){ 0 };
}

static int available(const Locate *L)
{
    const Found *s = &L->s[S_MATERIAL_CB];
    return s->found && s->site && s->state == ST_OLD;
}

void material_arm(const Locate *L, int offline)
{
    lookup = NULL;
    HANDLE event = offline ? NULL : OpenEventW(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, MATERIAL_EVENT);
    if (!offline && !event) return;
    if (available(L) && (offline || (g_log_on && WaitForSingleObject(event, 0) == WAIT_TIMEOUT && SetEvent(event)))) {
        memset(shards, 0, sizeof(shards));
        last_flush = 0;
        dropped = 0;
        lookup = (MaterialLookup)(L->s[S_MATERIAL_CB].site + (0x1182fa0 - 0x1163f25));
        if (!offline) log_line("[MAT_CB] armed read_only=1");
    } else if (event)
        log_line("[MAT_CB] unavailable");
    if (event) CloseHandle(event);
}

int material_ready(const Locate *L)
{
    return lookup && available(L) && lookup == (MaterialLookup)(L->s[S_MATERIAL_CB].site + (0x1182fa0 - 0x1163f25));
}

/* Sample the exact source slice against its destination before either
 * original store. A matching slice is NOT proof of a redundant upload.
 * No game pointers are retained in a counter or across calls. */
void material_compare(MaterialCounts counts[2], uintptr_t table, uintptr_t record)
{
    if (!ptr_ok(table) || !ptr_ok(record)) {
        counts[0].rejected++;
        counts[1].rejected++;
        return;
    }
    uintptr_t first = 0;
    unsigned first_bytes = 0;
    for (unsigned i = 0; i < 2; i++) {
        MaterialCounts *s = &counts[i];
        unsigned mask = i ? 127u : 255u;
        unsigned begin = sr_rd_u8(record, 72 + 2 * i) & mask;
        unsigned end = sr_rd_u8(record, 73 + 2 * i) & mask;
        if (!end) {
            s->absent++;
            continue;
        }
        if (begin == end) {
            s->empty++;
            continue;
        }
        uintptr_t cb = sr_rd_ptr(table, 56 + 8 * i);
        uintptr_t src = sr_rd_ptr(record, i ? 0 : 24);
        if (begin > end || !ptr_ok(cb) || !ptr_ok(src)) {
            s->rejected++;
            continue;
        }
        uintptr_t desc = sr_rd_ptr(cb, 32), dst = sr_rd_ptr(cb, 40);
        if (!ptr_ok(desc) || !ptr_ok(dst) || sr_rd_u32(desc, 12) != 4 + i || sr_rd_u32(desc, 16) < end) {
            s->rejected++;
            continue;
        }
        unsigned bytes = (end - begin) * 4;
        src += 4 * begin;
        dst += 4 * begin;
        /* Slot 4 would already have been written when slot 5 executes. */
        if (i && first &&
            ((src < first + first_bytes && first < src + bytes) ||
             (dst < first + first_bytes && first < dst + bytes))) {
            s->rejected++;
            continue;
        }
        if (!i) {
            first = dst;
            first_bytes = bytes;
        }
        s->bytes += bytes;
        if (memcmp((const void *)src, (const void *)dst, bytes)) {
            s->changed++;
            continue;
        }
        s->same++;
        s->equal_bytes += bytes;
        /* Mirror the four paths at 115B160, not a prediction of the next draw. */
        if (sr_rd_u8(cb, 56))
            s->external++;
        else if (!sr_rd_u8(desc, 8))
            s->unconditional++;
        else if (!sr_rd_u8(cb, 0))
            s->dirty++;
        else
            s->clean++;
    }
}

static uintptr_t material_cb_hook_impl(uintptr_t ctx, unsigned effect, unsigned char force, uintptr_t record)
{
    uintptr_t table = lookup(ctx, effect, force);
    DWORD id = GetCurrentThreadId();
    unsigned bucket = (id ^ (id >> 2) ^ (id >> 8)) & 63u;
    for (unsigned i = 0; i < 4; ++i) {
        MaterialShard *s = &shards[(bucket + i) & 63u];
        if (__atomic_exchange_n(&s->busy, 1u, __ATOMIC_ACQUIRE)) continue;
        material_compare(s->counts, table, record);
        __atomic_store_n(&s->busy, 0u, __ATOMIC_RELEASE);
        return table;
    }
    __atomic_fetch_add(&dropped, 1u, __ATOMIC_RELAXED);
    return table;
}
TWK_HOOK_WRAP(uintptr_t, material_cb_hook, (uintptr_t ctx, unsigned effect, unsigned char force, uintptr_t record),
              (ctx, effect, force, record))

static char *decimal64(char *p, uint64_t v)
{
    if (v >= 1000000000ULL) {
        p = decimal64(p, v / 1000000000ULL);
        return pud(p, (unsigned)(v % 1000000000ULL), 9);
    }
    return pu(p, (unsigned)v);
}

/* Only the engine worker formats log lines. Skip busy shards until next drain. */
void material_flush(ULONGLONG now, int force)
{
    if (!lookup || (!force && now - last_flush < 1000)) return;
    last_flush = now;
    MaterialCounts total[2] = { 0 };
    unsigned lost = __atomic_exchange_n(&dropped, 0u, __ATOMIC_RELAXED);
    for (unsigned i = 0; i < 64; ++i) {
        MaterialShard *shard = &shards[i];
        if (__atomic_exchange_n(&shard->busy, 1u, __ATOMIC_ACQUIRE)) continue;
        for (unsigned j = 0; j < 2; ++j) {
            MaterialCounts *d = &total[j], *s = &shard->counts[j];
            d->absent += s->absent;
            d->empty += s->empty;
            d->rejected += s->rejected;
            d->changed += s->changed;
            d->same += s->same;
            d->external += s->external;
            d->unconditional += s->unconditional;
            d->dirty += s->dirty;
            d->clean += s->clean;
            d->bytes += s->bytes;
            d->equal_bytes += s->equal_bytes;
            *s = (MaterialCounts){ 0 };
        }
        __atomic_store_n(&shard->busy, 0u, __ATOMIC_RELEASE);
    }
    for (unsigned i = 0; i < 2; ++i) {
        const MaterialCounts *s = &total[i];
        unsigned calls = s->absent + s->empty + s->rejected + s->same + s->changed;
        if (!calls && !lost) continue;
        char line[384], *p = ps(line, "[MAT_CB]");
#define MAT_FIELD(k, v) p = decimal64(ps(p, " " #k "="), (v))
        MAT_FIELD(ms, now);
        MAT_FIELD(slot, 4 + i);
        MAT_FIELD(calls, calls);
        MAT_FIELD(absent, s->absent);
        MAT_FIELD(empty, s->empty);
        MAT_FIELD(rejected, s->rejected);
        MAT_FIELD(same, s->same);
        MAT_FIELD(changed, s->changed);
        MAT_FIELD(external, s->external);
        MAT_FIELD(always, s->unconditional);
        MAT_FIELD(dirty, s->dirty);
        MAT_FIELD(clean, s->clean);
        MAT_FIELD(bytes, s->bytes);
        MAT_FIELD(equal_bytes, s->equal_bytes);
        MAT_FIELD(dropped, lost);
#undef MAT_FIELD
        *p = 0;
        log_line(line);
    }
}
