/* Passive ICE-55 observations. Cached addresses are comparison tokens only.
 * No allocation, game writes or logger calls while holding the table lock. */
static int ice_life_armed;
typedef struct {
    uintptr_t record, plant, body, ci, terrain;
    unsigned gen, seen, occupancy;
} IceLifeKey;
static IceLifeKey ice_lives[4096];
static volatile LONG ice_life_lock;
static unsigned ice_life_gen, ice_life_seq;

static int ice_life_on(void)
{
    return ice_life_armed && ice_local() && ice_enabled();
}

static uintptr_t ice_life_single(uintptr_t model, unsigned offset)
{
    if (!ptr_ok(model)) return 0;
    uintptr_t list = ice_ptr(model, offset);
    return ptr_ok(list) && ice_ptr(model, offset + 8) - list == 8 ? ice_ptr(list, 0) : 0;
}

/* A queued add can have endpoints without an island owner. */
static int ice_life_fixed(uintptr_t body, uintptr_t ci)
{
    if (!ptr_ok(body) || !ptr_ok(ci)) return 0;
    uintptr_t a = ice_ptr(ci, 40), b = ice_ptr(ci, 48);
    uintptr_t other = a == body ? b : b == body ? a : 0;
    uintptr_t world = ice_ptr(body, 16), owner = ice_ptr(ci, 16);
    return ptr_ok(world) && ptr_ok(other) && ptr_ok(owner) && other == ice_ptr(world, 56) &&
           ice_ptr(other, 16) == world && *(const unsigned char *)(other + 352) == 5 &&
           *(const unsigned char *)(body + 352) != 5 && owner == ice_ptr(body, 296);
}

static char *ice_life_matrix(char *p, uintptr_t matrix)
{
    for (unsigned i = 0; i < 4; ++i)
        p = ice_vec(p, (const void *)(matrix + 16 * i));
    return p;
}

static char *ice_life_head(char *line, const char *event, IceLifeKey key, unsigned seq)
{
    char *p = pu(ps(line, "[IceLife] step="), ice_step());
    p = ps(ps(p, " event="), event);
    p = scene_id(ps(p, " record="), key.record);
    p = scene_id(ps(p, " plant="), key.plant);
    p = scene_id(ps(p, " body="), key.body);
    p = scene_id(ps(p, " ci="), key.ci);
    p = pu(ps(p, " gen="), key.gen);
    p = pu(ps(p, " seq="), seq);
    return scene_id(ps(p, " terrain="), key.terrain);
}

/* Four-way set. Eviction sacrifices correlation, never an observation.
 * Only create assigns a generation. A lost create stays unknown. */
static unsigned ice_life_base(uintptr_t record)
{
    return ((record >> 4) ^ (record >> 14)) % 1024 * 4;
}

static void ice_active_create(IceLifeKey key);
static int ice_life_bind(IceLifeKey *key, int create, int retire, unsigned once, unsigned *seq)
{
    unsigned base = ice_life_base(key->record);
    spin_lock_acquire(&ice_life_lock);
    IceLifeKey *slot = &ice_lives[base];
    for (unsigned i = base; i < base + 4; ++i) {
        IceLifeKey *s = &ice_lives[i];
        if (s->record == key->record && s->terrain == key->terrain) {
            slot = s;
            break;
        }
        if (s->gen < slot->gen) slot = s;
    }
    int match = slot->record == key->record && slot->terrain == key->terrain;
    if (create) {
        key->gen = ++ice_life_gen;
        *slot = *key;
        ice_active_create(*key);
    } else if (match && retire) {
        key->gen = slot->gen;
        *slot = (IceLifeKey){ 0 };
    } else if (match && key->plant && slot->plant == key->plant && slot->body == key->body) {
        key->gen = slot->gen;
        if (slot->seen & once) {
            spin_lock_release(&ice_life_lock);
            return 0;
        }
        slot->seen |= once;
    } else if (once) {
        spin_lock_release(&ice_life_lock);
        return 0;
    }
    *seq = ++ice_life_seq;
    spin_lock_release(&ice_life_lock);
    return 1;
}

static void ice_life_event(const char *event, uintptr_t manager, uintptr_t record, uintptr_t plant, uintptr_t actual,
                           uintptr_t node, unsigned once)
{
    if (!ice_life_on() || !ice_manager(manager) || !ptr_ok(record)) return;
    IceLifeKey key = { .record = record, .terrain = ice_ptr(manager, 328), .plant = plant };
    int live = ptr_ok(plant) && ice_ptr(plant, 16) == manager;
    if (plant && !live) return;
    unsigned broken = live ? *(const unsigned char *)(plant + 25) : 2;
    if (live) {
        uintptr_t model = ice_ptr(plant, 0);
        key.body = ice_life_single(model, 584);
        if (actual && actual != key.body) return;
        if (!broken) key.ci = ice_life_single(model, 512);
    }
    unsigned seq;
    if (!ice_life_bind(&key, !strcmp(event, "create"), !strcmp(event, "retire"), once, &seq)) return;
    char line[640], *p = ice_life_head(line, event, key, seq);
    p = ice_vec(ps(p, " map="), (const void *)(record + 24));
    p = pu(ps(p, " broken="), broken);
    if (ptr_ok(key.body)) {
        p = pu(ps(p, " layer="), *(const unsigned *)(key.body + 76) & 31);
        p = ice_life_matrix(ps(p, " tm="), key.body + 0x170);
    }
    if (ptr_ok(node) && ice_ptr(node, 32) == record && ptr_ok(ice_ptr(node, 40)) &&
        ice_ptr(node, 48) - ice_ptr(node, 40) == 64) {
        p = ice_life_matrix(ps(p, " saved="), ice_ptr(node, 40));
        p = pu(ps(p, " fixed="), ice_life_fixed(key.body, key.ci));
    } else if (ptr_ok(key.ci)) {
        p = scene_id(ps(p, " a="), ice_ptr(key.ci, 40));
        p = scene_id(ps(p, " b="), ice_ptr(key.ci, 48));
        p = scene_id(ps(p, " owner="), ice_ptr(key.ci, 16));
        p = pu(ps(p, " fixed="), ice_life_fixed(key.body, key.ci));
    }
    *p = 0;
    log_line(line);
}

static void ice_life_endpoint(uintptr_t plant, uintptr_t body, uintptr_t ci, int callback)
{
    if (!ice_life_on()) return;
    IceLifeKey key = { .plant = plant, .body = body, .ci = ci };
    spin_lock_acquire(&ice_life_lock);
    for (unsigned i = 0; i < 4096; ++i) {
        IceLifeKey s = ice_lives[i];
        if (s.plant == plant && s.body == body && s.ci == ci && s.gen > key.gen) key = s;
    }
    unsigned seq = ++ice_life_seq;
    spin_lock_release(&ice_life_lock);
    char line[512], *p = ice_life_head(line, callback ? "break" : "over", key, seq);
    p = ice_life_matrix(ps(p, " tm="), body + 0x170);
    p = scene_id(ps(p, " a="), ice_ptr(ci, 40));
    p = scene_id(ps(p, " b="), ice_ptr(ci, 48));
    p = pu(ps(p, " fixed="), ice_life_fixed(body, ci));
    *p = 0;
    log_line(line);
}

/* Sample the occupancy transition in the same generation as the old body.
 * Block result has no live plant; report its return value without treating
 * that alone as proof of retirement. */
static void ice_life_check(uintptr_t manager, uintptr_t record, uintptr_t plant, uintptr_t object, unsigned value)
{
    if (!ice_manager(manager) || !ptr_ok(record)) return;
    IceLifeKey key = { .record = record, .terrain = ice_ptr(manager, 328), .plant = plant };
    unsigned base = ice_life_base(record);
    spin_lock_acquire(&ice_life_lock);
    for (unsigned i = base; i < base + 4; ++i) {
        IceLifeKey *s = &ice_lives[i];
        if (s->record != record || s->terrain != key.terrain || (plant && s->plant != plant)) continue;
        if (plant && (s->seen & 4) && s->occupancy == value) {
            spin_lock_release(&ice_life_lock);
            return;
        }
        if (plant) {
            s->seen |= 4;
            s->occupancy = value;
        }
        key.gen = s->gen;
        break;
    }
    if (plant && !key.gen) {
        spin_lock_release(&ice_life_lock);
        return;
    }
    unsigned seq = ++ice_life_seq;
    spin_lock_release(&ice_life_lock);
    char line[384], *p = ice_life_head(line, plant ? "occupancy" : "block", key, seq);
    p = scene_id(ps(p, plant ? " phantom=" : " block="), object);
    p = pu(ps(p, plant ? " count=" : " result="), value);
    if (plant) p = ice_vec(ps(p, " map="), (const void *)(record + 24));
    *p = 0;
    log_line(line);
}
