#ifndef HZ240_MEM_WX_H
#define HZ240_MEM_WX_H

/* ------------------------------------------------------------------ */
/* W^X memory allocation near the module (delegates to sr_mem.h)      */
/* ------------------------------------------------------------------ */
static inline SrWxMem hz_as_wx(const HzMem *m)
{
    SrWxMem wx;
    wx.base       = m->base;
    wx.code       = m->code;
    wx.consts     = (unsigned char *)m->consts;
    wx.state      = (unsigned char *)m->state;
    wx.code_size  = m->code_cap;
    wx.const_size = HZ_MEM_CONST_SIZE;
    wx.state_size = HZ_MEM_STATE_SIZE;
    wx.total_size = m->total_size;
    return wx;
}

static int alloc_hz_mem(unsigned char *base, const Locate *L, HzMem *out)
{
    const unsigned char *sites[S_COUNT];
    SrWxMem wx;
    int n = 0, i;

    memset(out, 0, sizeof(*out));
    for (i = 0; i < S_COUNT; i++) {
        if (L->s[i].site) sites[n++] = L->s[i].site;
    }
    if (!sr_wx_alloc(base, HZ_MEM_CODE_SIZE, HZ_MEM_CONST_SIZE, HZ_MEM_STATE_SIZE,
                     sites, n, &wx)) {
        return 0;
    }

    out->base       = wx.base;
    out->code       = wx.code;
    out->consts     = (SharedConsts *)wx.consts;
    out->state      = (RuntimeState *)wx.state;
    out->total_size = wx.total_size;
    out->code_cap   = wx.code_size;
    return 1;
}

static int protect_hz_code_rx(HzMem *m)
{
    SrWxMem wx;
    if (!m) return 0;
    wx = hz_as_wx(m);
    return sr_wx_protect_code_rx(&wx);
}

static int unprotect_hz_code_rw(HzMem *m)
{
    SrWxMem wx;
    if (!m) return 0;
    wx = hz_as_wx(m);
    return sr_wx_unprotect_code_rw(&wx);
}

static void free_hz_mem(HzMem *m)
{
    SrWxMem wx;
    if (!m) return;
    wx = hz_as_wx(m);
    sr_wx_free(&wx);
    memset(m, 0, sizeof(*m));
}

static int write_mem(void *addr, const unsigned char *data, unsigned int len)
{
    return sr_write_mem(addr, data, len);
}

static void log_patch_fail(unsigned char *base, const Locate *L, int site_idx)
{
    char buf[160], *p = buf;
    p = ps(p, "[FAIL] ");
    p = ps(p, g_sites[site_idx].name);
    p = ps(p, " @ RVA 0x");
    p = px(p, (unsigned int)(L->s[site_idx].site - base), 8);
    *p = 0;
    log_line(buf);
}

#endif /* HZ240_MEM_WX_H */
