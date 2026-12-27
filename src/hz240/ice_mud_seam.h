#ifndef SR_ICE_MUD_SEAM_H
#define SR_ICE_MUD_SEAM_H

/* The loop also visits missing targets. Only close an already opened
 * observation on this context and tile. Retain our own texture reference
 * across the draws, never follow a saved engine wrapper at loop exit. */
/* Keep at least half the slots available to the four-phase reader. */
static MudSlot *mud_seam_open(void)
{
    MudSlot *slot = NULL;
    spin_lock_acquire(&mud_lock);
    for (unsigned i = MUD_READERS; i > 12; --i) {
        if (mud_slots[i - 1].state == MUD_FREE) {
            slot = &mud_slots[i - 1];
            slot->state = MUD_BUSY;
            break;
        }
    }
    spin_lock_release(&mud_lock);
    return slot;
}

static MudSlot *mud_seam_take(uintptr_t owner, unsigned key)
{
    MudSlot *s = NULL;
    spin_lock_acquire(&mud_lock);
    for (unsigned i = 0; i < MUD_TOTAL; i++) {
        MudSlot *t = &mud_slots[i];
        if (t->state == MUD_SEAM_NEXT && t->b.owner == owner && t->b.key == key) {
            t->state = MUD_BUSY;
            s = t;
            break;
        }
    }
    spin_lock_release(&mud_lock);
    return s;
}

static void mud_seam_copy(MudSlot *s, ID3D11DeviceContext *ctx, int finish)
{
    MudBatch *b = &s->b;
    if (b->staging)
        ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)b->staging, 0, 0, finish ? 256 : 0, 0,
                                           (ID3D11Resource *)b->seam_source, 0, NULL);
    if (finish) {
        guard_end(b, ctx, b->seam_source);
        b->seam_source->lpVtbl->Release(b->seam_source);
        b->seam_source = NULL;
        if (!b->staging) {
            mud_unmeasured(s);
            return;
        }
    }
    spin_lock_acquire(&mud_lock);
    s->state = finish ? (b->deferred ? MUD_RECORD : MUD_READ) : MUD_SEAM_NEXT;
    spin_lock_release(&mud_lock);
}

static void mud_seam(uintptr_t tile, uintptr_t render, unsigned phase, uintptr_t coords)
{
    unsigned x = (unsigned)coords, z = (unsigned)(coords >> 32);
    if (x >= 84 || z >= 84 || !ptr_ok(render)) return;
    unsigned key = x | (z << 16);
    if (!mud_mask_find(key)) return;
    uintptr_t native = ice_ptr(render, 16);
    if (!ptr_ok(native)) return;
    uintptr_t method = ice_ptr(ice_ptr(native, 0), 648);
    if (!ptr_ok(method) || !hexcmp((const unsigned char *)method, "488b89702400004d8bc84c8b8240010000", 17)) return;
    uintptr_t owner = ice_ptr(native, 9328);
    if (!ptr_ok(owner)) return;
    ID3D11DeviceContext *ctx = (ID3D11DeviceContext *)owner;
    if (phase == 5) {
        MudSlot *s = mud_seam_take(owner, key);
        if (s) {
            if (mud_active())
                mud_seam_copy(s, ctx, 1);
            else
                mud_release(s);
        }
        return;
    }
    if (!mud_active() || !ptr_ok(tile)) return;
    uintptr_t src = ice_ptr(tile, 0);
    uintptr_t image = ptr_ok(src) ? ice_ptr(src, 24) : 0;
    uintptr_t tex = ptr_ok(image) ? ice_ptr(image, 320) : 0;
    if (!ptr_ok(tex)) return;
    if (ctx->lpVtbl->GetType(ctx) == D3D11_DEVICE_CONTEXT_IMMEDIATE) mud_read(ctx);
    MudSlot *s = mud_seam_open();
    if (!s) {
        mud_miss("seamFull", key);
        s = mud_reserve(key);
        if (!s) return;
    }
    MudBatch *b = &s->b;
    memset(b, 0, sizeof(*b));
    b->seam = 1;
    b->id = (unsigned)InterlockedIncrement(&mud_serial);
    b->key = key;
    b->step = ice_step();
    b->view = (unsigned)ice_view_seq;
    b->src = src;
    spin_lock_acquire(&ice_bridge.lock);
    b->gen = ice_bridge.generation;
    spin_lock_release(&ice_bridge.lock);
    if (!mud_prepare(s, ctx, (ID3D11Texture2D *)tex)) {
        mud_release(s);
        return;
    }
    b->seam_source = (ID3D11Texture2D *)tex;
    b->seam_source->lpVtbl->AddRef(b->seam_source);
    guard_begin(b, ctx, b->seam_source);
    mud_seam_copy(s, ctx, 0);
}
#endif
