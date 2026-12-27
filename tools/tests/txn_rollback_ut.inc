static int test_txn_rollback(void)
{
    /* Writes A,B,C then restores C,B,A (skip C if blocked before writing). */
    static const struct {
        unsigned int block, read_fail, pending, changed;
    } cases[] = {
        { 1u << 3, 0, 0, 0 },
        { 0, 1u << 3, 0, 0 },
        { 1u << 4, 1u << 3, 4, 4 },
        { (1u << 3) | (1u << 4), 0, 2, 2 },
        { 0, (1u << 3) | (1u << 5), 2, 0 },
        { 1u << 5, 1u << 3, 2, 2 },
        { (1u << 4) | (1u << 6), 1u << 3, 5, 5 },
        { 0, 1u << 2, 0, 0 },
    };
    uint64_t *mem = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    const uint64_t orig[] = { 11, 22, 33 };
    unsigned int i, j;
    int bad = 0;
    if (!mem) return 1;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        SrPatchRecord recs[3];
        SrPatchTxn txn;
        unsigned int pending = 0;
        int fail = 0;
        memcpy(mem, orig, sizeof(orig));
        sr_txn_init(&txn, recs, 3);
        fail |= !sr_txn_add_imm4(&txn, 0, (unsigned char *)&mem[0], 111);
        fail |= !sr_txn_add_vtbl64(&txn, 1, &mem[1], 122);
        fail |= !sr_txn_add_imm4(&txn, 2, (unsigned char *)&mem[2], 133);
        txn_attempt = 0;
        txn_block_mask = cases[i].block;
        txn_read_mask = cases[i].read_fail;
        fail |= sr_txn_commit(&txn, 0);
        txn_block_mask = txn_read_mask = 0;
        fail |= txn.failed != 1 || txn.failed_site_idx != (i == 7 ? 1 : 2);
        for (j = 0; j < 3; j++) {
            int expected = !!(cases[i].pending & (1u << j));
            pending += expected;
            fail |= recs[j].applied != expected;
            fail |= mem[j] != orig[j] + ((cases[i].changed & (1u << j)) ? 100 : 0);
        }
        fail |= txn.applied != pending;
        if (fail)
            printf("[txn] case %u applied=%u expected=%u bytes=%llu,%llu,%llu\n", i, txn.applied, pending, mem[0],
                   mem[1], mem[2]);
        if (txn.applied) {
            fail |= sr_txn_commit(&txn, 0);
            txn_attempt = 0;
            txn_block_mask = ~0u;
            /* Failed readback can leave original bytes. A fresh read clears those without writing. */
            unsigned int changed = 0;
            for (j = 0; j < 3; j++)
                changed += !!(cases[i].changed & (1u << j));
            fail |= sr_txn_unpatch(&txn, NULL, 0, NULL, 0) != (changed == 0);
            txn_block_mask = 0;
            fail |= txn.applied != changed || txn_attempt != changed;
        }
        fail |= !sr_txn_unpatch(&txn, NULL, 0, NULL, 0);
        fail |= txn.applied != 0 || memcmp(mem, orig, sizeof(orig)) != 0;
        fail |= !sr_txn_commit(&txn, 0) || txn.applied != 3 || txn.failed || txn.failed_site_idx != -1;
        fail |= !sr_txn_fully_applied(&txn);
        txn_attempt = 0;
        if (i == 0) txn_read_mask = ~0u;
        else txn_block_mask = 1u << 2;
        fail |= sr_txn_unpatch(&txn, NULL, 0, NULL, 0);
        txn_read_mask = txn_block_mask = 0;
        fail |= sr_txn_fully_applied(&txn) || txn.applied != (i == 0 ? 3u : 1u);
        fail |= mem[0] != 11 || mem[1] != (i == 0 ? 22 : 122) || mem[2] != 33;
        fail |= !sr_txn_unpatch(&txn, NULL, 0, NULL, 0);
        fail |= txn.applied != 0 || memcmp(mem, orig, sizeof(orig)) != 0;
        bad |= fail;
    }
    VirtualFree(mem, 0, MEM_RELEASE);
    printf("[unit] test_txn_rollback: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

static int test_txn_ownership(void)
{
    uint64_t *mem = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    SrPatchRecord recs[3];
    SrPatchTxn txn;
    DWORD old;
    int bad = 0;
    if (!mem) return 1;
    sr_txn_init(&txn, recs, 3);
    bad |= !sr_txn_add_imm4(&txn, 0, (unsigned char *)&mem[0], 111);
    bad |= !sr_txn_add_vtbl64(&txn, 1, &mem[1], 122);
    bad |= !sr_txn_add_imm4(&txn, 2, (unsigned char *)&mem[2], 133);
    bad |= !sr_txn_commit(&txn, 0);
    mem[1] = 999;
    mem[2] = 0;
    txn_attempt = 0;
    txn_block_mask = 1u << 31; /* Count writes without failing the first three. */
    bad |= sr_txn_unpatch(&txn, NULL, 0, NULL, 0);
    txn_block_mask = 0;
    printf("[txn] ownership: writes=%u pending=%u slot=%llu\n", txn_attempt, txn.applied, mem[1]);
    bad |= txn_attempt != 1 || txn.applied != 1 || txn.committed || recs[0].applied || !recs[1].applied ||
           recs[2].applied || mem[0] || mem[1] != 999 || mem[2];
    bad |= sr_txn_unpatch(&txn, NULL, 0, NULL, 0) || sr_txn_commit(&txn, 0) || mem[1] != 999;
    if (VirtualProtect(mem, 4096, PAGE_NOACCESS, &old)) {
        bad |= sr_txn_unpatch(&txn, NULL, 0, NULL, 0) || txn.applied != 1;
        if (!VirtualProtect(mem, 4096, old, &old)) {
            VirtualFree(mem, 0, MEM_RELEASE);
            return 1;
        }
    } else bad = 1;
    mem[1] = 122;
    bad |= !sr_txn_unpatch(&txn, NULL, 0, NULL, 0) || txn.applied || mem[1];
    VirtualFree(mem, 0, MEM_RELEASE);
    printf("[unit] test_txn_ownership: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
