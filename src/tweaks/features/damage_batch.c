#include "../tweaks_internal.h"

/* One script handler owns one truck's display queue. Keep the five
 * collision channels separate. Repeated requests only pay a new peak. */
typedef struct {
    uintptr_t handler;
    ULONGLONG last, channel[5];
    int peak[5];
} DamageBatch;

static DamageBatch batches[64];
static volatile LONG batch_lock;

void damage_batch_reset(void)
{
    spin_lock_acquire(&batch_lock);
    memset(batches, 0, sizeof(batches));
    spin_lock_release(&batch_lock);
}

int damage_threshold(void)
{
    if (g_dmg_min_threshold <= 0 || !(g_dmg > 1e-6f)) return 0;
    int n = (int)((float)g_dmg_min_threshold * g_dmg + 0.5f);
    return n > 0 ? n : 1;
}

static void end_batch(uintptr_t handler)
{
    spin_lock_acquire(&batch_lock);
    for (unsigned i = 0; i < 64; ++i)
        if (batches[i].handler == handler) {
            memset(&batches[i], 0, sizeof(batches[i]));
            break;
        }
    spin_lock_release(&batch_lock);
}

int damage_batch_filter(uintptr_t handler, unsigned target, int amount, int threshold)
{
    return damage_batch_filter_at(handler, target, amount, threshold, 0);
}

int damage_batch_filter_at(uintptr_t handler, unsigned target, int amount, int threshold, ULONGLONG now)
{
    if (amount <= 0 || target >= 5) return amount;
    int out = amount < threshold ? 0 : amount;
    if (!handler) return out;
    spin_lock_acquire(&batch_lock);
    if (!now) now = GetTickCount64();
    DamageBatch *slot = batches;
    for (unsigned i = 0; i < 64; ++i) {
        if (batches[i].handler == handler) {
            slot = &batches[i];
            break;
        }
        if (batches[i].last < slot->last) slot = &batches[i];
    }
    /* Watchdog for cancelled UI tasks / destroyed handlers. */
    int prior = 0;
    if (slot->handler == handler && now >= slot->channel[target] && now - slot->channel[target] <= 1000)
        prior = slot->peak[target];
    /* Filtered noise neither renews an old peak nor evicts a live handler. */
    if (out > 0) {
        if (slot->handler != handler) {
            memset(slot, 0, sizeof(*slot));
            slot->handler = handler;
        }
        slot->last = slot->channel[target] = now;
    }
    if (out > prior) {
        slot->peak[target] = out;
        out -= prior;
    } else {
        out = 0;
    }
    spin_lock_release(&batch_lock);
    if (g_event_log && g_offroad_prof) {
        char line[256], *p = ps(line, "[DamageWindow] t_ms=");
        p = twk_pu64_bounded(p, line + sizeof(line) - 1, now);
        p = px(px(ps(p, " handler="), (unsigned)(handler >> 32), 8), (unsigned)handler, 8);
        p = pu(ps(p, " target="), target);
        p = pu(ps(p, " prior="), prior);
        p = pu(ps(p, " input="), amount);
        p = pu(ps(p, " threshold="), threshold);
        p = pu(ps(p, " output="), out);
        *p = 0;
        log_line(line);
    }
    return out;
}

typedef unsigned char(__fastcall *GetMember)(uintptr_t, const void *, uintptr_t, unsigned, uint64_t *);
typedef void(__fastcall *DropMember)(uint64_t *);

static uintptr_t object_value(uint64_t value)
{
    uintptr_t obj = value & 0xff00ffffffffffffULL;
    return ((value >> 48) & 255) == 32 && ptr_ok(obj) ? obj : 0;
}

static int local_owner(const void *ctx, uintptr_t handler, uintptr_t cls)
{
    uint64_t value = 0;
    if (!g_ssl_get_member || !g_variant_dtor || sr_rd_u32(cls, 0x60) <= 18 ||
        ((GetMember)g_ssl_get_member)(cls, ctx, handler, 18, &value))
        return 0;
    uintptr_t truck = object_value(value);
    int local = 0;
    if (truck && (sr_rd_u8(truck, 0x10) & 1)) {
        for (int offset = 0x38; offset <= 0x48; offset += 0x10) {
            uintptr_t ref = sr_rd_ptr(truck, offset), native = 0, chassis = 0;
            SIZE_T got;
            if (!ptr_ok(ref) || !ReadProcessMemory(GetCurrentProcess(), (void *)ref, &native, 8, &got) ||
                !ptr_ok(native) ||
                !ReadProcessMemory(GetCurrentProcess(), (void *)(native + OFF_TRUCK_CHASSIS), &chassis, 8, &got) ||
                !ptr_ok(chassis))
                continue;
            unsigned char remote = 1;
            local = ReadProcessMemory(GetCurrentProcess(), (void *)(native + OFF_TRUCK_IS_REMOTE), &remote, 1, &got) &&
                    !remote;
            break;
        }
    }
    ((DropMember)g_variant_dtor)(&value);
    return local;
}

/* Guard the instruction sequence before reading script locals. The
 * source is a temporary integer on the downward-growing operand stack.
 * STORE_LOCAL subsequently copies it, then POP discards the temporary. */
static void damage_store_hook_impl(const void *ctx, unsigned pc)
{
    static const uint32_t wheel[] = {
        0x80000e06, 0x80000028, 0x80001435, 0x80000008, 0x80000204, 0x80019f0d, 0x7fffe43b
    };
    static const uint32_t direct[] = { 0x8000040a, 0x80000024, 0x7fffef07, 0x80000008,
                                       0x80000204, 0x80019f0d, 0x7fffef3b };
    static const uint32_t drain[] = {
        0x80000501, 0x80000101, 0x80000107, 0x80000008, 0x80000104, 0x8001cb0d, 0x7fffff3b
    };
    if (!ctx || !g_on[G_DAMAGE] || !g_ssl_strpool_ptr || !*g_ssl_strpool_ptr || (pc != 6 && pc != 842 && pc != 1102))
        return;
    uintptr_t pool = *g_ssl_strpool_ptr;
    const uintptr_t *frame = (const uintptr_t *)sr_rd_ptr((uintptr_t)ctx, 0x30);
    if (!ptr_ok((uintptr_t)frame) || (unsigned)frame[2] != pc || !ptr_ok(frame[1]) || !ptr_ok(frame[0])) return;
    uintptr_t cls = sr_rd_ptr(frame[1], 0x48);
    uintptr_t name = sr_rd_ptr(frame[1], 0x40);
    const uint32_t *code = (const uint32_t *)sr_rd_ptr(frame[1], 0x60);
    if (!ptr_ok(cls) || !ptr_ok(name) || !ptr_ok((uintptr_t)code) ||
        !str_eq((const char *)(pool + sr_rd_u32(name, 0)), pc == 6 ? "VisualizeDamageDatas" : "ProcessImpacts") ||
        !str_eq((const char *)(pool + sr_rd_u32(cls, 0x18)), "TruckDamageHandler") ||
        memcmp(code + pc - 6,
               pc == 6     ? drain
               : pc == 842 ? wheel
                           : direct,
               sizeof(wheel)))
        return;
    const uint64_t *locals = (const uint64_t *)frame[0];
    uintptr_t handler = object_value(locals[0]);
    if (!handler || sr_rd_ptr(handler, 0x18) != cls) return;
    if (pc == 6) {
        end_batch(handler);
        return;
    }
    uint64_t *value = (uint64_t *)sr_rd_ptr((uintptr_t)ctx, 0x18);
    if (!ptr_ok((uintptr_t)value) || frame[0] < (uintptr_t)value + 29 * 8 || frame[0] - (uintptr_t)value > 4096 ||
        ((*value >> 48) & 255) != 1 || (int32_t)*value <= 0 || ((locals[-20] >> 48) & 255) != 1)
        return;
    unsigned target = (unsigned)locals[-20];
    if ((pc == 842 ? target != 3 : target != 1 && target != 2) || !local_owner(ctx, handler, cls)) return;
    int amount = (int32_t)*value;
    int out = damage_batch_filter(handler, target, amount, damage_threshold());
    if (out != amount) *value = (1ULL << 48) | (unsigned)out;
}

TWK_HOOK_WRAP_VOID(damage_store_hook, (const void *ctx, unsigned pc), (ctx, pc))
