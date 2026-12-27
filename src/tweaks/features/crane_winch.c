#include "../tweaks_internal.h"

typedef struct {
    uintptr_t ctrl, truck, addon, chains, entry, chain, begin;
    uintptr_t link, ci, root, data;
} CraneOwner;

typedef struct {
    uintptr_t motor;
    CraneOwner owner;
    ULONGLONG last_ms;
    float base_force;
    float base_tau;
    float last_written_force;
    float last_written_tau;
    unsigned char wrote_force, wrote_tau;
} CraneMotorBase;
#define CRANE_MOTOR_CAP 512
static CraneMotorBase g_crane_motors[CRANE_MOTOR_CAP];
static volatile LONG g_crane_lock = 0;

typedef struct {
    uintptr_t plant_phys;
    uintptr_t xml_root;
    ULONGLONG last_ms;
    float break_thresh;
    float chunks_thresh;
} QwPlantCache;
#define QW_CACHE_CAP 256
static QwPlantCache g_qw_cache[QW_CACHE_CAP];
static volatile LONG g_qw_lock = 0;

void crane_winch_reset(void)
{
    g_crane_lock = 0;
    memset(g_crane_motors, 0, sizeof(g_crane_motors));
    g_qw_lock = 0;
    memset(g_qw_cache, 0, sizeof(g_qw_cache));
}

/* The game can update force and tau independently between IK updates. */
static int crane_restore_locked(CraneMotorBase *e, int tau_only)
{
    int changed = 0;
    if (!e->wrote_tau && (tau_only || !e->wrote_force)) return 0;
    if (sr_mem_is_rw(e->motor, 0x24u) && *(const uint8_t *)(e->motor + 0x10) == 1u) {
        volatile float *force = (volatile float *)(e->motor + 0x1C);
        volatile float *tau = (volatile float *)(e->motor + 0x20);
        if (!tau_only && e->wrote_force && *force == e->last_written_force && isfinite(e->base_force)) {
            *force = e->base_force;
            changed = 1;
        }
        if (e->wrote_tau && *tau == e->last_written_tau && isfinite(e->base_tau)) {
            *tau = e->base_tau;
            changed = 1;
        }
    }
    if (!tau_only) e->wrote_force = 0;
    e->wrote_tau = 0;
    return changed;
}

/* Deferred cleanup must not dispatch virtual methods through cached objects. */
static int crane_matches(uintptr_t at, uintptr_t expected)
{
    uintptr_t value;
    return ReadProcessMemory(GetCurrentProcess(), (const void *)at, &value, sizeof(value), NULL) && value == expected;
}

static int crane_contains(uintptr_t at, uintptr_t begin, uintptr_t item, uintptr_t stride)
{
    uintptr_t end;
    return ReadProcessMemory(GetCurrentProcess(), (const void *)at, &end, sizeof(end), NULL) &&
           end <= 0x00007FFFFFFFFFFFULL && end >= item + stride && (end - begin) % stride == 0;
}

static int crane_restore_deferred(CraneMotorBase *e, int tau_only)
{
    if (!e->wrote_tau && (tau_only || !e->wrote_force)) return 0;
    const CraneOwner *o = &e->owner;
    unsigned char remote;
    /* A wrapper can retarget its child without changing the root pointer. */
    if (o->root != o->data || !crane_matches(o->ctrl + 8, o->truck) ||
        (ptr_ok(o->truck) &&
         (!ReadProcessMemory(GetCurrentProcess(), (const void *)(o->truck + OFF_TRUCK_IS_REMOTE), &remote, 1, NULL) ||
          remote)) ||
        !crane_matches(o->addon + 0x358, o->chains) || !crane_contains(o->addon + 0x360, o->chains, o->entry, 0xA0) ||
        !crane_matches(o->entry + 0x20, o->chain) || !crane_matches(o->chain + 0xA0, o->begin) ||
        !crane_contains(o->chain + 0xA8, o->begin, o->link - 8, 0x10) || !crane_matches(o->link, o->ci) ||
        !crane_matches(o->ci + 0x18, o->root) || !crane_matches(o->data + 0xC8, e->motor)) {
        memset(e, 0, sizeof(*e));
        return 0;
    }
    return crane_restore_locked(e, tau_only);
}

static int crane_restore_live(int tau_only)
{
    int restored = 0;
    spin_lock_acquire(&g_crane_lock);
    for (int k = 0; k < CRANE_MOTOR_CAP; k++) {
        restored += crane_restore_deferred(&g_crane_motors[k], tau_only);
    }
    spin_lock_release(&g_crane_lock);
    return restored;
}

int crane_restore_all_live(void)
{
    return crane_restore_live(0);
}

int crane_restore_tau_live(void)
{
    return crane_restore_live(1);
}

static CraneMotorBase *crane_slot_locked(uintptr_t motor, const CraneOwner *owner)
{
    CraneMotorBase *victim = g_crane_motors;
    for (int i = 0; i < CRANE_MOTOR_CAP; i++) {
        CraneMotorBase *e = &g_crane_motors[i];
        if (e->motor == motor) {
            if (memcmp(&e->owner, owner, sizeof(*owner)) == 0) return e;
            /* Reused address with different owner: discard stale ownership. */
            victim = e;
            break;
        }
        if (!e->motor || e->last_ms < victim->last_ms) victim = e;
    }
    if (victim->motor != motor) crane_restore_deferred(victim, 0);
    memset(victim, 0, sizeof(*victim));
    victim->motor = motor;
    victim->owner = *owner;
    return victim;
}

static int crane_apply_motor(uintptr_t motor, const CraneOwner *owner, float mult, float *base, float *scaled)
{
    volatile float *force = (volatile float *)(motor + 0x1C);
    volatile float *tau = (volatile float *)(motor + 0x20);
    spin_lock_acquire(&g_crane_lock);
    float f = *force, t = *tau;
    if (!isfinite(f) || f <= 0.f || f > 1e9f) {
        spin_lock_release(&g_crane_lock);
        return 0;
    }
    CraneMotorBase *e = crane_slot_locked(motor, owner);
    e->last_ms = GetTickCount64();
    if (!e->wrote_force || f != e->last_written_force) e->base_force = f;
    *base = e->base_force;
    *scaled = fminf(e->base_force * mult, 1e9f);
    e->last_written_force = *scaled;
    e->wrote_force = *scaled != e->base_force;
    *force = *scaled;

    if (g_crane_min_tau <= 0.f) {
        crane_restore_locked(e, 1);
    } else if (isfinite(t) && t >= 0.f && t <= 1.f) {
        if (!e->wrote_tau || t != e->last_written_tau) e->base_tau = t;
        float dt = g_last_phys_dt;
        float scale = (isfinite(dt) && dt > 0.f) ? clampf_s(dt * 60.f, 1.f / 6.f, 1.f) : 1.f;
        e->last_written_tau = fmaxf(e->base_tau, g_crane_min_tau * scale);
        e->wrote_tau = e->last_written_tau != e->base_tau;
        *tau = e->last_written_tau;
    } else {
        e->wrote_tau = 0;
    }
    spin_lock_release(&g_crane_lock);
    return 1;
}

static uintptr_t crane_resolve_ci_motor(uintptr_t ci, uintptr_t *out_cdata)
{
    uintptr_t cdata, motor;
    int ctype = -1, unwrap;
    if (out_cdata) *out_cdata = 0;
    if (!ptr_ok(ci)) return 0;
    cdata = *(const uintptr_t *)(ci + 0x18);
    for (unwrap = 0; unwrap < 4 && ptr_ok(cdata); unwrap++) {
        uintptr_t vtbl = *(const uintptr_t *)cdata;
        int (*get_type)(void *);
        if (!ptr_ok(vtbl)) {
            ctype = -1;
            break;
        }
        get_type = *(int (**)(void *))(vtbl + 0x20);
        if (!ptr_ok((uintptr_t)get_type)) {
            ctype = -1;
            break;
        }
        ctype = get_type((void *)cdata);
        if (ctype == 0xC || ctype == 0xD) {
            void *(*get_wrapped)(void *) = *(void *(**)(void *))(vtbl + 0xD0);
            if (!ptr_ok((uintptr_t)get_wrapped)) {
                ctype = -1;
                break;
            }
            cdata = (uintptr_t)get_wrapped((void *)cdata);
        } else {
            break;
        }
    }
    if (ctype != 2 || !ptr_ok(cdata)) return 0;
    motor = *(const uintptr_t *)(cdata + 0xC8);
    if (!ptr_ok(motor) || *(const uint8_t *)(motor + 0x10) != 1u) return 0;
    if (out_cdata) *out_cdata = cdata;
    return motor;
}

static void crane_restore_current(uintptr_t motor, const CraneOwner *owner)
{
    spin_lock_acquire(&g_crane_lock);
    for (int k = 0; k < CRANE_MOTOR_CAP; k++) {
        CraneMotorBase *e = &g_crane_motors[k];
        if (e->motor != motor) continue;
        if (memcmp(&e->owner, owner, sizeof(*owner)) == 0)
            crane_restore_locked(e, 0);
        else
            memset(e, 0, sizeof(*e));
        break;
    }
    spin_lock_release(&g_crane_lock);
}

static uintptr_t crane_resolve_owner(CraneOwner *owner, size_t i)
{
    owner->link = owner->begin + i * 0x10u + 8;
    owner->ci = *(const uintptr_t *)owner->link;
    uintptr_t motor = crane_resolve_ci_motor(owner->ci, &owner->data);
    if (motor) owner->root = *(const uintptr_t *)(owner->ci + 0x18);
    return motor;
}

static void crane_ik_hook_impl(void *ctrl, void *addon, int chain_idx, void *p4, float dt, unsigned char active)
{
    unsigned char *ad = (unsigned char *)addon;
    float orig_378 = 0.0f, orig_37c = 0.0f;
    int patched_spd = 0;
    uintptr_t chains_beg, chains_end, entry, ik_chain, c_beg, c_end;
    size_t chain_cnt, count, i;
    uintptr_t ci0, int0, bA0, bB0, ci_last, intL, bAL, bBL;
    float bx, bz, r = 0.0f, ratio, len_mult, mult;
    float first_base = 0.0f, first_new = 0.0f;
    int modified = 0;

    if (!g_orig_crane_ik) return;
    if (ptr_ok((uintptr_t)ctrl)) {
        uintptr_t trk = *(const uintptr_t *)((const unsigned char *)ctrl + 8);
        if (ptr_ok(trk) && twk_truck_is_remote(trk) != 0u) {
            g_orig_crane_ik(ctrl, addon, chain_idx, p4, dt, active);
            return;
        }
    }

    if (ptr_ok((uintptr_t)ad) && (g_crane_load_speed < 0.999f || g_crane_load_speed > 1.001f)) {
        orig_378 = *(const float *)(ad + 0x378);
        orig_37c = *(const float *)(ad + 0x37C);
        if (isfinite(orig_378) && orig_378 > 0.0f && orig_378 <= 10.0f && isfinite(orig_37c) && orig_37c > 0.0f &&
            orig_37c <= 10.0f) {
            float orig_370 = *(const float *)(ad + 0x370);
            float orig_374 = *(const float *)(ad + 0x374);
            float s_xz = orig_378 * g_crane_load_speed;
            float s_oy = orig_37c * g_crane_load_speed;
            if (isfinite(orig_370) && orig_370 > 0.0f && s_xz > orig_370) s_xz = orig_370;
            if (isfinite(orig_374) && orig_374 > 0.0f && s_oy > orig_374) s_oy = orig_374;
            if (s_xz < 0.05f)
                s_xz = 0.05f;
            else if (s_xz > 5.0f)
                s_xz = 5.0f;
            if (s_oy < 0.05f)
                s_oy = 0.05f;
            else if (s_oy > 5.0f)
                s_oy = 5.0f;
            *(float *)(ad + 0x378) = s_xz;
            *(float *)(ad + 0x37C) = s_oy;
            patched_spd = 1;
        }
    }

    g_orig_crane_ik(ctrl, addon, chain_idx, p4, dt, active);

    if (patched_spd) {
        *(float *)(ad + 0x378) = orig_378;
        *(float *)(ad + 0x37C) = orig_37c;
    }

    if (!ptr_ok((uintptr_t)ctrl) || !ptr_ok((uintptr_t)ad) || chain_idx < 0 || chain_idx >= 16) return;

    chains_beg = *(const uintptr_t *)(ad + 0x358);
    chains_end = *(const uintptr_t *)(ad + 0x360);
    if (!ptr_ok(chains_beg) || chains_end <= chains_beg || chains_end > 0x00007FFFFFFFFFFFULL) return;
    if (((chains_end - chains_beg) % 0xA0u) != 0) return;
    chain_cnt = (size_t)((chains_end - chains_beg) / 0xA0u);
    if ((size_t)chain_idx >= chain_cnt) return;

    entry = chains_beg + (size_t)chain_idx * 0xA0u;
    ik_chain = *(const uintptr_t *)(entry + 0x20);
    if (!ptr_ok(ik_chain)) return;

    c_beg = *(const uintptr_t *)(ik_chain + 0xA0);
    c_end = *(const uintptr_t *)(ik_chain + 0xA8);
    if (!ptr_ok(c_beg) || c_end <= c_beg || c_end > 0x00007FFFFFFFFFFFULL) return;
    if (((c_end - c_beg) & 0xFu) != 0) return;
    count = (size_t)((c_end - c_beg) >> 4);
    if (count < 1 || count > 64) return;

    CraneOwner owner = { (uintptr_t)ctrl,
                         *(const uintptr_t *)((uintptr_t)ctrl + 8),
                         (uintptr_t)ad,
                         chains_beg,
                         entry,
                         ik_chain,
                         c_beg,
                         0,
                         0,
                         0,
                         0 };
    if (!active || *(const int32_t *)(entry + 0x88) == 2) {
        for (i = 0; i < count; i++) {
            uintptr_t motor = crane_resolve_owner(&owner, i);
            if (motor) crane_restore_current(motor, &owner);
        }
        return;
    }

    ci0 = *(const uintptr_t *)(c_beg + 8);
    ci_last = *(const uintptr_t *)(c_beg + (count - 1) * 0x10u + 8);
    if (!ptr_ok(ci0) || !ptr_ok(ci_last)) return;

    int0 = *(const uintptr_t *)(ci0 + 0x60);
    intL = *(const uintptr_t *)(ci_last + 0x60);
    if (!ptr_ok(int0) || !ptr_ok(intL)) return;

    bA0 = *(const uintptr_t *)(int0 + 0x08);
    bB0 = *(const uintptr_t *)(int0 + 0x10);
    bAL = *(const uintptr_t *)(intL + 0x08);
    bBL = *(const uintptr_t *)(intL + 0x10);
    if (count >= 2 && ptr_ok(bB0) && bB0 != bBL) {
        bx = *(const float *)(bB0 + OFF_BODY_POS);
        bz = *(const float *)(bB0 + OFF_BODY_POS + 8u);
        if (!isfinite(bx) || !isfinite(bz)) {
            if (!ptr_ok(bA0)) return;
            bx = *(const float *)(bA0 + OFF_BODY_POS);
            bz = *(const float *)(bA0 + OFF_BODY_POS + 8u);
            if (!isfinite(bx) || !isfinite(bz)) return;
        }
    } else {
        if (!ptr_ok(bA0)) return;
        bx = *(const float *)(bA0 + OFF_BODY_POS);
        bz = *(const float *)(bA0 + OFF_BODY_POS + 8u);
        if (!isfinite(bx) || !isfinite(bz)) return;
    }

    if (ptr_ok(bAL)) {
        float ax = *(const float *)(bAL + OFF_BODY_POS);
        float az = *(const float *)(bAL + OFF_BODY_POS + 8u);
        if (isfinite(ax) && isfinite(az)) {
            float d = sqrtf((ax - bx) * (ax - bx) + (az - bz) * (az - bz));
            if (isfinite(d) && d > r) r = d;
        }
    }
    if (ptr_ok(bBL)) {
        float tx = *(const float *)(bBL + OFF_BODY_POS);
        float tz = *(const float *)(bBL + OFF_BODY_POS + 8u);
        if (isfinite(tx) && isfinite(tz)) {
            float d = sqrtf((tx - bx) * (tx - bx) + (tz - bz) * (tz - bz));
            if (isfinite(d) && d > r) r = d;
        }
    }
    if (!isfinite(r) || r > 50.0f) return;

    ratio = (r > g_crane_ref_len) ? (r / g_crane_ref_len) : 1.0f;
    if (g_crane_len_comp <= 0.0f)
        len_mult = 1.0f;
    else if (g_crane_len_comp == 1.0f)
        len_mult = ratio;
    else
        len_mult = powf(ratio, g_crane_len_comp);

    mult = g_crane_force_mult * len_mult;
    if (!isfinite(mult)) return;
    if (mult < 0.1f) mult = 0.1f;
    if (mult > g_crane_max_mult) mult = g_crane_max_mult;

    for (i = 0; i < count; i++) {
        uintptr_t motor = crane_resolve_owner(&owner, i);
        uintptr_t ci = owner.ci, cdata = owner.data;
        float base_force, new_force;
        if (!motor) continue;
        if (ptr_ok(cdata)) {
            uintptr_t atoms = *(const uintptr_t *)(cdata + 0x20);
            if (ptr_ok(atoms) && *(const uint16_t *)atoms == 0x0002u) {
                uint8_t axis_idx = *(const uint8_t *)(atoms + 0xA3);
                if (axis_idx < 3u) {
                    uintptr_t cinfo = *(const uintptr_t *)(ci + 0x60);
                    uintptr_t bA = ptr_ok(cinfo) ? *(const uintptr_t *)(cinfo + 0x08) : 0;
                    if (ptr_ok(bA)) {
                        const float *hax = (const float *)(atoms + 0x10u + (uintptr_t)axis_idx * 0x10u);
                        const float *c0 = (const float *)(bA + OFF_BODY_XFORM_C0);
                        const float *c1 = (const float *)(bA + OFF_BODY_XFORM_C1);
                        const float *c2 = (const float *)(bA + OFF_BODY_XFORM_C2);
                        float ax_world_y = hax[0] * c0[1] + hax[1] * c1[1] + hax[2] * c2[1];
                        if (isfinite(ax_world_y) && fabsf(ax_world_y) > 0.70f) continue;
                    }
                }
            }
        }

        if (!crane_apply_motor(motor, &owner, mult, &base_force, &new_force)) continue;
        if (!modified) {
            first_base = base_force;
            first_new = new_force;
        }
        modified++;
    }

    if (g_event_log && modified > 0 && r > 0.5f && g_crane_log_count < 8) {
        LONG idx = InterlockedIncrement(&g_crane_log_count) - 1;
        if (idx < 8) {
            char line[192], *p = line;
            p = ps(p, "[CraneLift] #");
            p = pu(p, (unsigned int)(idx + 1));
            p = ps(p, ": r=");
            p = pf2(p, r);
            p = ps(p, "m mult=");
            p = pf2(p, mult);
            p = ps(p, "x hinges=");
            p = pu(p, (unsigned int)modified);
            p = ps(p, " force=");
            p = pf2(p, first_base);
            p = ps(p, "->");
            p = pf2(p, first_new);
            *p = 0;
            log_line(line);
        }
    }
}

TWK_HOOK_WRAP_VOID(crane_ik_hook, (void *ctrl, void *addon, int chain_idx, void *p4, float dt, unsigned char active),
                   (ctrl, addon, chain_idx, p4, dt, active))

static float quick_winch_score_hook_impl(void *world_20, uint32_t cand_idx, float score)
{
    uintptr_t beg, end, entry, plant_inst, brands_arr, plant_brand, plant_phys;
    size_t plant_cnt;
    uint16_t brand_idx;
    int i, found = 0;
    float break_thresh = 0.0f, chunks_thresh = 0.0f, penalty = 0.0f;

    if (!g_qw_plants_beg_ptr || !g_qw_plants_end_ptr || !ptr_ok((uintptr_t)world_20)) return score;

    beg = *g_qw_plants_beg_ptr;
    end = *g_qw_plants_end_ptr;
    if (!ptr_ok(beg) || end <= beg || end > 0x00007FFFFFFFFFFFULL) return score;
    if (((end - beg) % 0x30u) != 0) return score;

    plant_cnt = (size_t)((end - beg) / 0x30u);
    if ((size_t)cand_idx >= plant_cnt) return score;

    entry = beg + (size_t)cand_idx * 0x30u;
    plant_inst = *(const uintptr_t *)(entry + 0x28);
    if (!ptr_ok(plant_inst)) return score;

    brand_idx = *(const uint16_t *)(plant_inst + 0x16);
    brands_arr = *(const uintptr_t *)((const unsigned char *)world_20 + 0x280);
    {
        int32_t brand_cnt = *(const int32_t *)((const unsigned char *)world_20 + 0x288);
        if (!ptr_ok(brands_arr) || brand_cnt <= 0 || brand_cnt > 65536 || (int32_t)brand_idx >= brand_cnt) return score;
    }

    plant_brand = *(const uintptr_t *)(brands_arr + (size_t)brand_idx * 8u);
    if (!ptr_ok(plant_brand)) return score;

    plant_phys = *(const uintptr_t *)(plant_brand + 0x28);
    if (!ptr_ok(plant_phys)) return score;

    {
        float cur_chunks = *(const float *)(plant_phys + 0x70);
        uintptr_t xml_holder = *(const uintptr_t *)(plant_phys + 0x08);
        uintptr_t xml_root_u = 0;
        ULONGLONG now_ms, oldest = ~0ULL;
        int empty = -1, lru = 0, slot_idx = -1;

        if (!isfinite(cur_chunks) || cur_chunks < 0.0f) cur_chunks = 0.0f;
        if (ptr_ok(xml_holder)) {
            void *xr = *(void *const *)xml_holder;
            if (ptr_ok((uintptr_t)xr)) xml_root_u = (uintptr_t)xr;
        }

        spin_lock_acquire(&g_qw_lock);
        now_ms = GetTickCount64();
        for (i = 0; i < QW_CACHE_CAP; i++) {
            if (g_qw_cache[i].plant_phys == plant_phys && g_qw_cache[i].xml_root == xml_root_u &&
                g_qw_cache[i].last_ms != 0 && now_ms >= g_qw_cache[i].last_ms &&
                (now_ms - g_qw_cache[i].last_ms) <= 60000ULL &&
                fabsf(g_qw_cache[i].chunks_thresh - cur_chunks) <= 1e-3f) {
                break_thresh = g_qw_cache[i].break_thresh;
                chunks_thresh = g_qw_cache[i].chunks_thresh;
                g_qw_cache[i].last_ms = now_ms;
                found = 1;
                break;
            }
        }
        spin_lock_release(&g_qw_lock);

        if (!found) {
            chunks_thresh = cur_chunks;
            break_thresh = 0.0f;
            if (xml_root_u && g_qw_xml_child && g_qw_xml_float) {
                void *xml_root = (void *)xml_root_u;
                void *xml_body = NULL, *xml_con = NULL;
                g_qw_xml_child(&xml_root, &xml_body, "Body");
                if (ptr_ok((uintptr_t)xml_body)) {
                    g_qw_xml_child(&xml_body, &xml_con, "Constraint");
                    if (ptr_ok((uintptr_t)xml_con)) {
                        float bt = g_qw_xml_float(&xml_con, "BreakOffThreshold", 0.0f, 0);
                        if (isfinite(bt) && bt > 0.0f) break_thresh = bt;
                    }
                }
            }
            spin_lock_acquire(&g_qw_lock);
            now_ms = GetTickCount64();
            for (i = 0; i < QW_CACHE_CAP; i++) {
                if (g_qw_cache[i].plant_phys == plant_phys) {
                    slot_idx = i;
                    break;
                }
                if (empty < 0 && g_qw_cache[i].plant_phys == 0) empty = i;
                if (g_qw_cache[i].last_ms < oldest) {
                    oldest = g_qw_cache[i].last_ms;
                    lru = i;
                }
            }
            if (slot_idx < 0) slot_idx = (empty >= 0) ? empty : lru;
            g_qw_cache[slot_idx].plant_phys = plant_phys;
            g_qw_cache[slot_idx].xml_root = xml_root_u;
            g_qw_cache[slot_idx].last_ms = now_ms;
            g_qw_cache[slot_idx].break_thresh = break_thresh;
            g_qw_cache[slot_idx].chunks_thresh = chunks_thresh;
            spin_lock_release(&g_qw_lock);
        }
    }

    if ((break_thresh > 0.0f && break_thresh < g_qw_weak_thresh) || (break_thresh == 0.0f && chunks_thresh > 0.0f)) {
        penalty = g_qw_weak_penalty;
    } else if (break_thresh > 0.0f && break_thresh >= g_qw_weak_thresh && break_thresh < g_qw_strong_thresh) {
        penalty = g_qw_medium_penalty;
    } else {
        penalty = 0.0f;
    }

    if (g_event_log && !found && (penalty > 0.0f || break_thresh > 0.0f || chunks_thresh > 0.0f) &&
        g_qw_log_count < 16) {
        LONG idx = InterlockedIncrement(&g_qw_log_count) - 1;
        if (idx < 16) {
            char line[160], *p = line;
            p = ps(p, "[QuickWinch] plant #");
            p = pu(p, (unsigned int)(idx + 1));
            p = ps(p, ": break=");
            p = pf2(p, break_thresh);
            p = ps(p, " chunks=");
            p = pf2(p, chunks_thresh);
            p = ps(p, " pen=");
            p = pf2(p, penalty);
            *p = 0;
            log_line(line);
        }
    }

    return score + penalty;
}

TWK_HOOK_WRAP(float, quick_winch_score_hook, (void *world_20, uint32_t cand_idx, float score),
              (world_20, cand_idx, score))
