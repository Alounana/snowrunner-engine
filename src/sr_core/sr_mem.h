#ifndef SR_CORE_MEM_H
#define SR_CORE_MEM_H

/* ------------------------------------------------------------------ */
/* Shared +/-2GB cave memory allocator & atomic verified code writer  */
/* ------------------------------------------------------------------ */
typedef struct {
    ULONG_PTR lo, hi;
    ULONG_PTR align;
} SrAddrReq;
typedef struct {
    ULONG64 type_reserved;
    union {
        void *ptr;
        ULONG64 val;
    } u;
} SrExtParam;
typedef PVOID(WINAPI *PFN_SrVirtualAlloc2)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, SrExtParam *, ULONG);

static inline int rel_fits(const void *from, const void *to)
{
    int64_t d = (int64_t)((const unsigned char *)to - (const unsigned char *)from);
    return d > -0x7FFF0000LL && d < 0x7FFF0000LL;
}

static inline int sr_region_fits_sites(const unsigned char *region, SIZE_T size, const unsigned char *const *sites,
                                       int nsites)
{
    int i;
    if (!nsites || !sites) return 1;
    for (i = 0; i < nsites; i++) {
        if (!rel_fits(sites[i] + 5, region)) return 0;
        if (!rel_fits(region + size, sites[i] + 5)) return 0;
    }
    return 1;
}

static inline unsigned char *sr_alloc_near_sites(unsigned char *base, SIZE_T size, DWORD protect,
                                                 const unsigned char *const *sites, int nsites)
{
    HMODULE kb = GetModuleHandleW(L"kernelbase.dll");
    PFN_SrVirtualAlloc2 va2 = NULL;
    unsigned char *p = NULL;
    unsigned int i;

    if (kb) va2 = (PFN_SrVirtualAlloc2)(void *)GetProcAddress(kb, "VirtualAlloc2");
    if (!va2) {
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        if (k32) va2 = (PFN_SrVirtualAlloc2)(void *)GetProcAddress(k32, "VirtualAlloc2");
    }
    if (va2) {
        SrAddrReq req;
        SrExtParam ep;
        req.lo = (ULONG_PTR)base + 0x1000000;
        req.hi = (ULONG_PTR)base + 0x7000000;
        req.align = 0x1000;
        memset(&ep, 0, sizeof(ep));
        ep.type_reserved = 1; /* MemExtendedParameterAddressRequirements */
        ep.u.ptr = &req;
        p = (unsigned char *)va2(GetCurrentProcess(), NULL, size, MEM_COMMIT | MEM_RESERVE, protect, &ep, 1);
        if (p && sr_region_fits_sites(p, size, sites, nsites)) return p;
        if (p) {
            VirtualFree(p, 0, MEM_RELEASE);
            p = NULL;
        }
    }

    for (i = 0; i < 256; i++) {
        uintptr_t off = 0x1000000u + (uintptr_t)i * 0x200000u;
        uintptr_t cand[2];
        int k;
        cand[0] = (uintptr_t)base + off;
        cand[1] = (uintptr_t)base - off;
        for (k = 0; k < 2; k++) {
            p = (unsigned char *)VirtualAlloc((void *)cand[k], size, MEM_COMMIT | MEM_RESERVE, protect);
            if (p) {
                if (sr_region_fits_sites(p, size, sites, nsites)) return p;
                VirtualFree(p, 0, MEM_RELEASE);
                p = NULL;
            }
        }
    }

    p = (unsigned char *)VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, protect);
    if (p && sr_region_fits_sites(p, size, sites, nsites)) return p;
    if (p) VirtualFree(p, 0, MEM_RELEASE);
    return NULL;
}

typedef enum { SR_WRITE_NONE, SR_WRITE_VERIFIED, SR_WRITE_UNVERIFIED } SrWriteResult;

static inline SrWriteResult sr_write_mem_result(void *addr, const unsigned char *data, unsigned int len)
{
    uintptr_t a = (uintptr_t)addr;
    uintptr_t page = a & ~(uintptr_t)0xFFF;
    uintptr_t endp;
    DWORD old = 0, tmp = 0;
    unsigned char chk[64];
    SIZE_T got = 0;

    if (!len || len > sizeof(chk) || !addr || !data) return SR_WRITE_NONE;

    if (len <= 8u && ((a & 7u) + len) <= 8u) {
        uintptr_t aligned = a & ~(uintptr_t)7u;
        unsigned int shift = (unsigned int)((a & 7u) * 8u);
        uint64_t mask = (len == 8u) ? ~0ULL : (((1ULL << (len * 8u)) - 1ULL) << shift);
        uint64_t val_bits = 0;
        endp = (aligned + 8u + 0xFFF) & ~(uintptr_t)0xFFF;
        if (endp < (a + len + 0xFFF)) endp = (a + len + 0xFFF) & ~(uintptr_t)0xFFF;
        memcpy(&val_bits, data, len);
        val_bits <<= shift;
        if (!VirtualProtect((void *)page, (SIZE_T)(endp - page), PAGE_EXECUTE_READWRITE, &old)) return SR_WRITE_NONE;
        for (;;) {
            LONGLONG cur = *(volatile LONGLONG *)aligned;
            LONGLONG nxt = (LONGLONG)(((uint64_t)cur & ~mask) | val_bits);
            if (InterlockedCompareExchange64((volatile LONGLONG *)aligned, nxt, cur) == cur) break;
        }
    } else {
        endp = (a + len + 0xFFF) & ~(uintptr_t)0xFFF;
        if (!VirtualProtect((void *)page, (SIZE_T)(endp - page), PAGE_EXECUTE_READWRITE, &old)) return SR_WRITE_NONE;
        if (len >= 8u) {
            uint64_t head64 = 0;
            if (len > 8u) memcpy((unsigned char *)addr + 8, data + 8, len - 8u);
            memcpy(&head64, data, 8);
            for (;;) {
                LONGLONG cur = *(volatile LONGLONG *)addr;
                if (InterlockedCompareExchange64((volatile LONGLONG *)addr, (LONGLONG)head64, cur) == cur) break;
            }
        } else {
            memcpy(addr, data, len);
        }
    }

    FlushInstructionCache(GetCurrentProcess(), addr, len);
    VirtualProtect((void *)page, (SIZE_T)(endp - page), old, &tmp);

    if (!ReadProcessMemory(GetCurrentProcess(), addr, chk, len, &got) || got != len) return SR_WRITE_UNVERIFIED;
    return memcmp(chk, data, len) == 0 ? SR_WRITE_VERIFIED : SR_WRITE_UNVERIFIED;
}

static inline int sr_write_mem(void *addr, const unsigned char *data, unsigned int len)
{
    return sr_write_mem_result(addr, data, len) == SR_WRITE_VERIFIED;
}

static inline SrWriteResult sr_write_u64_atomic(void *addr, uint64_t val)
{
    uintptr_t a = (uintptr_t)addr;
    uintptr_t page = a & ~(uintptr_t)0xFFF;
    uintptr_t endp = (a + 8u + 0xFFF) & ~(uintptr_t)0xFFF;
    DWORD old = 0, tmp = 0;
    uint64_t chk = 0;
    SIZE_T got = 0;

    if (!addr || (a & 7u) != 0u) return SR_WRITE_NONE;
    if (!VirtualProtect((void *)page, (SIZE_T)(endp - page), PAGE_EXECUTE_READWRITE, &old)) return SR_WRITE_NONE;
    InterlockedExchange64((volatile LONGLONG *)addr, (LONGLONG)val);
    FlushInstructionCache(GetCurrentProcess(), addr, 8u);
    VirtualProtect((void *)page, (SIZE_T)(endp - page), old, &tmp);

    if (!ReadProcessMemory(GetCurrentProcess(), addr, &chk, 8u, &got) || got != 8u) return SR_WRITE_UNVERIFIED;
    return chk == val ? SR_WRITE_VERIFIED : SR_WRITE_UNVERIFIED;
}

typedef struct {
    unsigned char *base;
    unsigned char *code;
    unsigned char *consts;
    unsigned char *state;
    SIZE_T code_size;
    SIZE_T const_size;
    SIZE_T state_size;
    SIZE_T total_size;
} SrWxMem;

static inline int sr_wx_alloc(unsigned char *img_base, SIZE_T code_sz, SIZE_T const_sz, SIZE_T state_sz,
                              const unsigned char *const *sites, int nsites, SrWxMem *out)
{
    SIZE_T total;
    unsigned char *p;

    if (!out || code_sz == 0u || (code_sz & 0xFFFu) != 0u || (const_sz & 0xFFFu) != 0u || (state_sz & 0xFFFu) != 0u)
        return 0;

    memset(out, 0, sizeof(*out));
    total = code_sz + const_sz + state_sz;
    p = sr_alloc_near_sites(img_base, total, PAGE_READWRITE, sites, nsites);
    if (!p) return 0;

    out->base = p;
    out->code = p;
    out->consts = const_sz ? (p + code_sz) : NULL;
    out->state = state_sz ? (p + code_sz + const_sz) : NULL;
    out->code_size = code_sz;
    out->const_size = const_sz;
    out->state_size = state_sz;
    out->total_size = total;

    memset(out->code, 0xCC, code_sz);
    if (out->consts) memset(out->consts, 0, const_sz);
    if (out->state) memset(out->state, 0, state_sz);
    return 1;
}

static inline int sr_wx_protect_code_rx(SrWxMem *m)
{
    DWORD oldp = 0;
    if (!m || !m->code || !m->code_size) return 0;
    if (!VirtualProtect(m->code, m->code_size, PAGE_EXECUTE_READ, &oldp)) return 0;
    FlushInstructionCache(GetCurrentProcess(), m->code, m->code_size);
    return 1;
}

static inline int sr_wx_unprotect_code_rw(SrWxMem *m)
{
    DWORD oldp = 0;
    if (!m || !m->code || !m->code_size) return 0;
    if (!VirtualProtect(m->code, m->code_size, PAGE_READWRITE, &oldp)) return 0;
    memset(m->code, 0xCC, m->code_size);
    return 1;
}

static inline void sr_wx_free(SrWxMem *m)
{
    if (!m) return;
    if (m->base) VirtualFree(m->base, 0, MEM_RELEASE);
    memset(m, 0, sizeof(*m));
}

static inline int sr_mem_is_rw(uintptr_t addr, size_t len)
{
    uintptr_t cur, end;
    if (addr < 0x10000ULL || addr > 0x00007FFFFFFF0000ULL || len == 0u) return 0;
    end = addr + (uintptr_t)len;
    if (end < addr || end > 0x00007FFFFFFF0000ULL) return 0;
    cur = addr;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi;
        DWORD prot;
        uintptr_t region_end;
        if (VirtualQuery((LPCVOID)cur, &mbi, sizeof(mbi)) == 0) return 0;
        if (mbi.State != MEM_COMMIT) return 0;
        if ((mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0u) return 0;
        prot = mbi.Protect & 0xFFu;
        if (prot != PAGE_READWRITE && prot != PAGE_WRITECOPY && prot != PAGE_EXECUTE_READWRITE &&
            prot != PAGE_EXECUTE_WRITECOPY)
            return 0;
        region_end = (uintptr_t)mbi.BaseAddress + (uintptr_t)mbi.RegionSize;
        if (region_end <= cur) return 0;
        cur = region_end;
    }
    return 1;
}

#endif /* SR_CORE_MEM_H */
