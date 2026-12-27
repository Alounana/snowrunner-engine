#ifndef SR_ICE_LOAD_H
#define SR_ICE_LOAD_H

static int ice_load_test, ice_ground_enabled;
static unsigned ice_load_total, ice_load_psi, ice_load_impulse;

static inline int ice_load_local(void)
{
#ifdef SR_ENGINE_MODULE
    return g_enabled && g_on[G_CORE];
#else
    return ice_local();
#endif
}

/* D41720 will accumulate this impulse at D419BA. Only replace its rejected
 * dynamic count, never the static count, material or penetration setting. */
static inline void ice_load_contact(uintptr_t listener, uintptr_t body, uintptr_t props, float y, float up,
                                    unsigned phase)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    /* Match ride_contact_flags: persistent PSI = 2, TOI notify = 0. */
    if ((!ice_load_test && !ice_ground_enabled) || !ice_load_local() || phase != 2) goto done;
    if (ice_load_test) __atomic_add_fetch(&ice_load_psi, 1, __ATOMIC_RELAXED);
    if (!ptr_ok(listener) || !ptr_ok(body) || !ptr_ok(props) || !(up > 0 && up <= 1.01f) || !isfinite(y) ||
        (*(const unsigned char *)(props + 19) & 9))
        goto done;
    float j = *(const float *)props, depth = *(const float *)(body + 0x88);
    float inv = *(const float *)(body + 0x22c);
    uintptr_t wheel = ice_ptr(listener, 0x98);
    if (!(j > 0 && j < 1e7f)) goto done;
    if (ice_load_test) __atomic_add_fetch(&ice_load_impulse, 1, __ATOMIC_RELAXED);
    if (!(depth >= .5f && isfinite(depth) && inv > 0 && isfinite(inv)) || !ptr_ok(wheel)) goto done;
    float center = *(const float *)(wheel + 0x140);
    if (!isfinite(center) || !(y < center)) goto done;
    IceIdentity id = ice_identity(body);
    if ((id.layer != 5 && id.layer != 6) || strcmp(id.type, "Ice")) goto done;
    uintptr_t table = ice_ptr(body, 0xb8);
    unsigned count = *(const unsigned *)(body + 0xc0);
    if (!ptr_ok(table) || count > 64) goto done;
    for (unsigned i = 0; i < count; ++i)
        if (*(const unsigned *)(table + 16 * i) == 119) goto done;

    if (!ice_load_local()) goto done;
    /* C24950 recomputes this byte on the main thread. Only assert support
     * inside the live contact callback. Never clear other ground sources. */
    if (ice_ground_enabled) __atomic_store_n((unsigned char *)(wheel + 0x1a4), 1, __ATOMIC_RELAXED);
    if (!ice_load_test) goto done;

    /* D419A0 runs under the native lock (D41974..D41C6B). D41AB6 uses this+8C. */
    int *dynamic = (int *)(listener + 0x8c);
    if (*dynamic >= 0 && *dynamic < 0x7fffffff && ice_load_local()) {
        ++*dynamic;
        __atomic_add_fetch(&ice_load_total, 1, __ATOMIC_RELAXED);
    }
done:
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}
#endif
