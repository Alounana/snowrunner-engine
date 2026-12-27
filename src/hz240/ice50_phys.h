#ifndef SR_ICE50_PHYS_H
#define SR_ICE50_PHYS_H

/* BDAFB0 receives terrain after a native terrain body transition.
 * BD09D0 receives the block before activation precomputation. */
static void ice50_phys(uintptr_t arg, unsigned key, unsigned phase)
{
    __atomic_add_fetch(&g_hook_inflight, 1, __ATOMIC_ACQUIRE);
    if (ice_diag_on(1) && ice_local() && ice_enabled() && ice_mud_region(key) && ptr_ok(arg) && phase <= 2) {
        unsigned x = key & 65535u, z = key >> 16;
        uintptr_t block = arg;
        if (phase != 2) {
            uintptr_t cells = ice_ptr(arg, 24);
            unsigned w = *(const unsigned *)(arg + 32), h = *(const unsigned *)(arg + 36);
            if (!ptr_ok(cells) || w > 65535u || h > 65535u || x >= w || z >= h) goto done;
            uintptr_t cell = cells + 144ull * (x + w * z);
            unsigned owner = *(const unsigned *)(cell + 136);
            if (owner && owner != GetCurrentThreadId()) goto done;
            block = ice_ptr(cell, 128);
        }
        if (!ptr_ok(block) || *(const unsigned *)(block + 80) != key) goto done;
        char line[384], *p = ice_mud_head(line, "[Ice50Phys] step=");
        p = ps(ps(p, " event="), phase == 2 ? "pre" : phase ? "enter" : "exit");
        p = pu(ps(p, " bx="), x);
        p = pu(ps(p, " bz="), z);
        p = scene_id(ps(p, " terrain="), ice_ptr(block, 0));
        p = scene_id(ps(p, " block="), block);
        p = scene_id(ps(p, " base="), ice_ptr(block, 40));
        p = scene_id(ps(p, " body0="), ice_ptr(block, 352));
        p = scene_id(ps(p, " body1="), ice_ptr(block, 360));
        p = pu(ps(p, " tid="), GetCurrentThreadId());
        *p = 0;
        log_line(line);
    }
done:
    __atomic_sub_fetch(&g_hook_inflight, 1, __ATOMIC_RELEASE);
}
#endif
