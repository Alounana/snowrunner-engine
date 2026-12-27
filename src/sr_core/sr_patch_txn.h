#ifndef SR_CORE_PATCH_TXN_H
#define SR_CORE_PATCH_TXN_H

#include <tlhelp32.h>

/* ------------------------------------------------------------------ */
/* Generic transactional patch engine (freeze / commit / unpatch)     */
/* ------------------------------------------------------------------ */
#define SR_PATCH_MAX_BYTES 32u
#define SR_TXN_MAX_THREADS 256u

typedef enum {
    SR_PK_DISP32 = 0,
    SR_PK_IMM4,
    SR_PK_INLINE,
    SR_PK_REL32_JMP,
    SR_PK_REL32_CALL,
    SR_PK_VTBL64
} SrPatchKind;

typedef struct {
    int site_idx;
    unsigned char *addr;
    unsigned int len;
    unsigned char orig[SR_PATCH_MAX_BYTES];
    unsigned char patched[SR_PATCH_MAX_BYTES];
    int applied; /* Includes unverified writes until restoration is verified. */
    SrPatchKind kind;
} SrPatchRecord;

typedef struct {
    SrPatchRecord *recs;
    unsigned int cap;
    unsigned int count;
    unsigned int applied;
    unsigned int skipped;
    unsigned int failed;
    int failed_site_idx;
    int committed; /* Cleared before any restore, even if every readback fails. */
} SrPatchTxn;

typedef struct {
    HANDLE handles[SR_TXN_MAX_THREADS];
    unsigned int count;
} SrThreadFreeze;

static inline void sr_txn_init(SrPatchTxn *txn, SrPatchRecord *recs, unsigned int cap)
{
    txn->recs = recs;
    txn->cap = cap;
    txn->committed = 0;
    txn->count = 0u;
    txn->applied = 0u;
    txn->skipped = 0u;
    txn->failed = 0u;
    txn->failed_site_idx = -1;
    if (recs && cap) memset(recs, 0, sizeof(SrPatchRecord) * cap);
}

static inline int sr_txn_add_disp32(SrPatchTxn *txn, int site_idx, unsigned char *site, const void *target)
{
    SrPatchRecord *rec;
    int32_t disp;
    if (!txn || !txn->recs || txn->count >= txn->cap || !site || !target || !rel_fits(site + 4, target)) {
        if (txn) txn->failed_site_idx = site_idx;
        return 0;
    }
    rec = &txn->recs[txn->count];
    memset(rec, 0, sizeof(*rec));
    rec->site_idx = site_idx;
    rec->addr = site;
    rec->len = 4u;
    rec->kind = SR_PK_DISP32;
    memcpy(rec->orig, site, 4u);
    disp = (int32_t)((const unsigned char *)target - (site + 4));
    memcpy(rec->patched, &disp, 4u);
    txn->count++;
    return 1;
}

static inline int sr_txn_add_imm4(SrPatchTxn *txn, int site_idx, unsigned char *site, uint32_t imm)
{
    SrPatchRecord *rec;
    if (!txn || !txn->recs || txn->count >= txn->cap || !site) {
        if (txn) txn->failed_site_idx = site_idx;
        return 0;
    }
    rec = &txn->recs[txn->count];
    memset(rec, 0, sizeof(*rec));
    rec->site_idx = site_idx;
    rec->addr = site;
    rec->len = 4u;
    rec->kind = SR_PK_IMM4;
    memcpy(rec->orig, site, 4u);
    memcpy(rec->patched, &imm, 4u);
    txn->count++;
    return 1;
}

static inline int sr_txn_add_inline(SrPatchTxn *txn, int site_idx, unsigned char *site, const unsigned char *bytes,
                                    unsigned int len)
{
    SrPatchRecord *rec;
    if (!txn || !txn->recs || txn->count >= txn->cap || !site || !bytes || len == 0u || len > SR_PATCH_MAX_BYTES) {
        if (txn) txn->failed_site_idx = site_idx;
        return 0;
    }
    rec = &txn->recs[txn->count];
    memset(rec, 0, sizeof(*rec));
    rec->site_idx = site_idx;
    rec->addr = site;
    rec->len = len;
    rec->kind = SR_PK_INLINE;
    memcpy(rec->orig, site, len);
    memcpy(rec->patched, bytes, len);
    txn->count++;
    return 1;
}

static inline int sr_txn_add_rel32(SrPatchTxn *txn, int site_idx, unsigned char *site, unsigned int patch_len,
                                   const void *cave, int is_call)
{
    SrPatchRecord *rec;
    int32_t disp;
    unsigned int j;
    if (!txn || !txn->recs || txn->count >= txn->cap || !site || !cave || patch_len < 5u ||
        patch_len > SR_PATCH_MAX_BYTES || !rel_fits(site + 5, cave)) {
        if (txn) txn->failed_site_idx = site_idx;
        return 0;
    }
    rec = &txn->recs[txn->count];
    memset(rec, 0, sizeof(*rec));
    rec->site_idx = site_idx;
    rec->addr = site;
    rec->len = patch_len;
    rec->kind = is_call ? SR_PK_REL32_CALL : SR_PK_REL32_JMP;
    memcpy(rec->orig, site, patch_len);
    rec->patched[0] = is_call ? 0xE8u : 0xE9u;
    disp = (int32_t)((const unsigned char *)cave - (site + 5));
    memcpy(rec->patched + 1, &disp, 4u);
    for (j = 5u; j < patch_len; j++)
        rec->patched[j] = 0x90u;
    txn->count++;
    return 1;
}

static inline int sr_txn_add_vtbl64(SrPatchTxn *txn, int site_idx, void *slot_addr, uint64_t new_fn)
{
    SrPatchRecord *rec;
    if (!txn || !txn->recs || txn->count >= txn->cap || !slot_addr || (((uintptr_t)slot_addr & 7u) != 0u)) {
        if (txn) txn->failed_site_idx = site_idx;
        return 0;
    }
    rec = &txn->recs[txn->count];
    memset(rec, 0, sizeof(*rec));
    rec->site_idx = site_idx;
    rec->addr = (unsigned char *)slot_addr;
    rec->len = 8u;
    rec->kind = SR_PK_VTBL64;
    memcpy(rec->orig, slot_addr, 8u);
    memcpy(rec->patched, &new_fn, 8u);
    txn->count++;
    return 1;
}

static inline SrWriteResult sr_txn_write_rec(const SrPatchRecord *rec, const unsigned char *data)
{
    if (rec->kind == SR_PK_VTBL64) {
        uint64_t v = 0;
        if (rec->len != 8u) return SR_WRITE_NONE;
        memcpy(&v, data, 8u);
        return sr_write_u64_atomic(rec->addr, v);
    }
    return sr_write_mem_result(rec->addr, data, rec->len);
}

static inline int sr_txn_rip_in_range(DWORD64 rip, const SrPatchTxn *txn, const unsigned char *code_lo, SIZE_T code_cap)
{
    unsigned int i;
    for (i = 0u; i < txn->count; i++) {
        uintptr_t lo, hi;
        if (txn->recs[i].kind == SR_PK_VTBL64) continue;
        lo = (uintptr_t)txn->recs[i].addr;
        hi = lo + (uintptr_t)txn->recs[i].len;
        if (rip >= (DWORD64)lo && rip < (DWORD64)hi) return 1;
    }
    if (code_lo && code_cap) {
        uintptr_t clo = (uintptr_t)code_lo;
        uintptr_t chi = clo + (uintptr_t)code_cap;
        if (rip >= (DWORD64)clo && rip < (DWORD64)chi) return 1;
    }
    return 0;
}

static inline void sr_txn_thaw_threads(SrThreadFreeze *tf)
{
    unsigned int i;
    for (i = 0u; i < tf->count; i++) {
        if (tf->handles[i]) {
            ResumeThread(tf->handles[i]);
            CloseHandle(tf->handles[i]);
            tf->handles[i] = NULL;
        }
    }
    tf->count = 0u;
}

static inline int sr_txn_freeze_threads(const SrPatchTxn *txn, const unsigned char *code_lo, SIZE_T code_cap,
                                        volatile LONG *inflight_ptr, SrThreadFreeze *tf)
{
    DWORD pid = GetCurrentProcessId();
    DWORD self_tid = GetCurrentThreadId();
    int attempt;

    memset(tf, 0, sizeof(*tf));
    for (attempt = 0; attempt < 16; attempt++) {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        THREADENTRY32 te;
        int collision = 0;
        unsigned int i;

        if (snap == INVALID_HANDLE_VALUE) return 0;
        memset(tf, 0, sizeof(*tf));
        te.dwSize = sizeof(te);
        if (Thread32First(snap, &te)) {
            do {
                if (te.dwSize >= FIELD_OFFSET(THREADENTRY32, th32OwnerProcessID) + sizeof(te.th32OwnerProcessID) &&
                    te.th32OwnerProcessID == pid && te.th32ThreadID != self_tid) {
                    if (tf->count < SR_TXN_MAX_THREADS) {
                        HANDLE th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, te.th32ThreadID);
                        if (th) {
                            if (SuspendThread(th) != (DWORD)-1) {
                                tf->handles[tf->count++] = th;
                            } else {
                                CloseHandle(th);
                            }
                        }
                    }
                }
                te.dwSize = sizeof(te);
            } while (Thread32Next(snap, &te));
        }
        CloseHandle(snap);

        for (i = 0u; i < tf->count; i++) {
            CONTEXT ctx;
            memset(&ctx, 0, sizeof(ctx));
            ctx.ContextFlags = CONTEXT_CONTROL;
            if (GetThreadContext(tf->handles[i], &ctx) && sr_txn_rip_in_range(ctx.Rip, txn, code_lo, code_cap)) {
                collision = 1;
                break;
            }
        }
        if (!collision && inflight_ptr != NULL && __atomic_load_n(inflight_ptr, __ATOMIC_ACQUIRE) != 0) {
            collision = 1;
        }
        if (!collision) return 1;
        sr_txn_thaw_threads(tf);
        Sleep(1);
    }
    return 0;
}

/* A changed branch may still point into our cave. Only a verified original
 * or a successful restore of our entire patch permits dropping this record. */
static inline int sr_txn_restore_rec(const SrPatchRecord *rec)
{
    unsigned char live[SR_PATCH_MAX_BYTES];
    SIZE_T got = 0;
    if (!rec->addr || !rec->len || rec->len > sizeof(live) ||
        !ReadProcessMemory(GetCurrentProcess(), rec->addr, live, rec->len, &got) || got != rec->len)
        return 0;
    if (!memcmp(live, rec->orig, rec->len)) return 1;
    if (memcmp(live, rec->patched, rec->len)) return 0;
    return sr_txn_write_rec(rec, rec->orig) == SR_WRITE_VERIFIED;
}

/* Caller holds the freeze, if requested. Continue past failures so independent
 * sites can be restored. Keep every unconfirmed record for unpatch retry. */
static inline void sr_txn_restore(SrPatchTxn *txn, unsigned int end)
{
    txn->committed = 0;
    while (end) {
        SrPatchRecord *rec = &txn->recs[--end];
        if (rec->applied && sr_txn_restore_rec(rec)) {
            rec->applied = 0;
            txn->applied--;
        }
    }
}

static inline int sr_txn_fully_applied(const SrPatchTxn *txn)
{
    return txn->committed && !txn->failed && txn->count && txn->applied == txn->count;
}

static inline int sr_txn_commit(SrPatchTxn *txn, int freeze_threads)
{
    SrThreadFreeze tf;
    unsigned int k;

    if (!txn || txn->count == 0u) return 1;
    if (txn->applied) return 0;
    txn->failed = 0u;
    txn->failed_site_idx = -1;
    if (freeze_threads && !sr_txn_freeze_threads(txn, NULL, 0u, NULL, &tf)) return 0;

    for (k = 0u; k < txn->count; k++) {
        SrPatchRecord *rec = &txn->recs[k];
        SrWriteResult result = sr_txn_write_rec(rec, rec->patched);
        if (result != SR_WRITE_NONE) {
            rec->applied = 1;
            txn->applied++;
        }
        if (result != SR_WRITE_VERIFIED) {
            txn->failed++;
            txn->failed_site_idx = rec->site_idx;
            sr_txn_restore(txn, k + 1u);
            break;
        }
    }

    if (freeze_threads) sr_txn_thaw_threads(&tf);
    txn->committed = txn->failed == 0u;
    return txn->committed;
}

static inline int sr_txn_unpatch(SrPatchTxn *txn, const unsigned char *code_lo, SIZE_T code_cap,
                                 volatile LONG *inflight_ptr, int freeze_threads)
{
    SrThreadFreeze tf;
    if (!txn || txn->applied == 0u) return 1;
    if (freeze_threads && !sr_txn_freeze_threads(txn, code_lo, code_cap, inflight_ptr, &tf)) {
        return 0;
    }

    sr_txn_restore(txn, txn->count);
    if (freeze_threads) sr_txn_thaw_threads(&tf);
    return txn->applied == 0u;
}

#endif /* SR_CORE_PATCH_TXN_H */
