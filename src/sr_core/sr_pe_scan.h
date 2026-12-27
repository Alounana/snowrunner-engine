#ifndef SR_CORE_PE_SCAN_H
#define SR_CORE_PE_SCAN_H

/* ------------------------------------------------------------------ */
/* Shared PE header inspection & single-pass multi-pattern engine      */
/* ------------------------------------------------------------------ */
typedef struct {
    unsigned char b[96];
    unsigned char m[96];
    int n;
} Pat;

enum { ST_BAD = 0, ST_OLD = 1, ST_NEW = 2 };

typedef struct {
    unsigned char *site;
    int found;
    int state;
} Found;

static inline unsigned int image_timestamp(unsigned char *base)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nt;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    return nt->FileHeader.TimeDateStamp;
}

static inline unsigned int image_size(unsigned char *base)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nt;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    return nt->OptionalHeader.SizeOfImage;
}

static inline int text_range(unsigned char *base, unsigned char **out, SIZE_T *outn)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nt;
    IMAGE_SECTION_HEADER *sh;
    unsigned int i;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    sh = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, sh++) {
        if (!memcmp(sh->Name, ".text", 5)) {
            *out = base + sh->VirtualAddress;
            *outn = sh->Misc.VirtualSize < sh->SizeOfRawData
                        ? sh->Misc.VirtualSize : sh->SizeOfRawData;
            return (*outn > 0x1000);
        }
    }
    return 0;
}

static inline int image_ok(unsigned char *base, unsigned int img, unsigned char *p, unsigned int n)
{
    return p >= base && p + n <= base + img;
}

static inline int rd_u32(const unsigned char *p, unsigned int *v)
{
    memcpy(v, p, 4);
    return 1;
}

static inline int hexnib(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static inline int hexcmp(const unsigned char *p, const char *hex, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        int hi = hexnib(hex[i * 2]), lo = hexnib(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return 0;
        if (p[i] != (unsigned char)((hi << 4) | lo)) return 0;
    }
    return 1;
}

static inline int state_disp_u32(unsigned char *base, unsigned int img, unsigned char *site,
                                 unsigned int old_bits, unsigned int new_bits, int allow_new, int allow_ext)
{
    int32_t d;
    unsigned char *t;
    unsigned int fb;
    memcpy(&d, site, 4);
    t = site + 4 + d;
    if (!image_ok(base, img, t, 4)) return allow_ext ? ST_NEW : ST_BAD;
    rd_u32(t, &fb);
    if (fb == old_bits) return ST_OLD;
    if (allow_new && fb == new_bits) return ST_NEW;
    return ST_BAD;
}

static inline int pat_parse(const char *s, Pat *p)
{
    int n = 0;
    while (*s && n < 96) {
        while (*s == ' ' || *s == '\t') s++;
        if (!*s) break;
        if (s[0] == '?' && s[1] == '?') {
            p->b[n] = 0; p->m[n] = 0; n++; s += 2; continue;
        }
        {
            int hi = hexnib(s[0]), lo = hexnib(s[1]);
            if (hi < 0 || lo < 0) return 0;
            p->b[n] = (unsigned char)((hi << 4) | lo);
            p->m[n] = 0xFF;
            n++; s += 2;
        }
    }
    p->n = n;
    return n > 0;
}

static inline int pat_byte_weight(unsigned char b)
{
    switch (b) {
    case 0x00: case 0xCC: case 0x90: case 0xFF:
        return 3;
    case 0x48: case 0x8B: case 0x0F: case 0x24: case 0xF3: case 0x89:
    case 0x4C: case 0x49: case 0x41: case 0x44: case 0x45: case 0x83:
    case 0x85: case 0x74: case 0x75: case 0xE8: case 0x01: case 0x02:
    case 0x04: case 0x08: case 0x10: case 0x20: case 0x30: case 0x40:
        return 2;
    case 0x05: case 0x0D: case 0x15: case 0x1D:
        return 1;
    default:
        return 0;
    }
}

static inline int pat_pick_anchor(const Pat *p, int *out_c2)
{
    int anchor = -1, best_w = 999;
    int c2 = -1, c2_w = 999;
    int j;
    for (j = 0; j < p->n; j++) {
        int w;
        if (!p->m[j]) continue;
        w = pat_byte_weight(p->b[j]);
        if (w < best_w) {
            best_w = w;
            anchor = j;
            if (w == 0) break;
        }
    }
    if (anchor < 0) {
        if (out_c2) *out_c2 = 0;
        return -1;
    }
    for (j = 0; j < p->n; j++) {
        int w;
        if (!p->m[j] || j == anchor) continue;
        w = pat_byte_weight(p->b[j]);
        if (w < c2_w) {
            c2_w = w;
            c2 = j;
            if (w == 0) break;
        }
    }
    if (out_c2) *out_c2 = (c2 >= 0) ? c2 : anchor;
    return anchor;
}

static inline int pat_find(const Pat *p, unsigned char *t, SIZE_T n, unsigned char **hit)
{
    int cnt = 0, anchor, c2 = 0;
    unsigned char *h = NULL;
    SIZE_T pos, end_pos;
    unsigned char ab, b2;

    if (p->n <= 0 || (SIZE_T)p->n > n) { *hit = NULL; return 0; }
    anchor = pat_pick_anchor(p, &c2);
    if (anchor < 0) { *hit = NULL; return 0; }
    ab = p->b[anchor];
    b2 = p->b[c2];
    pos = (SIZE_T)anchor;
    end_pos = n - (SIZE_T)(p->n - anchor) + 1u;

    while (pos < end_pos) {
        const unsigned char *m = (const unsigned char *)memchr(t + pos, ab, end_pos - pos);
        SIZE_T hit_pos, i;
        int j, ok = 1;
        if (!m) break;
        hit_pos = (SIZE_T)(m - t);
        i = hit_pos - (SIZE_T)anchor;
        if (t[i + (SIZE_T)c2] == b2) {
            for (j = 0; j < p->n; j++) {
                if (p->m[j] && t[i + (SIZE_T)j] != p->b[j]) { ok = 0; break; }
            }
            if (ok) {
                cnt++;
                if (!h) h = t + i;
                if (cnt >= 2) break;
            }
        }
        pos = hit_pos + 1u;
    }
    *hit = h;
    return cnt;
}

static inline void sr_pat_find_batch(const Pat *pats, int npats, unsigned char *t, SIZE_T n,
                                     unsigned char **hits, int *cnts)
{
    uint64_t byte_mask[256][4];
    int anchor[256], c2[256];
    int base_idx;

    if (npats <= 0 || !pats || !t || !hits || !cnts) return;

    for (base_idx = 0; base_idx < npats; base_idx += 256) {
        int chunk = npats - base_idx;
        int k;
        SIZE_T pos;
        if (chunk > 256) chunk = 256;

        memset(byte_mask, 0, sizeof(byte_mask));
        memset(anchor, 0, sizeof(anchor));
        memset(c2, 0, sizeof(c2));
        for (k = 0; k < chunk; k++) {
            const Pat *p = &pats[base_idx + k];
            hits[base_idx + k] = NULL;
            cnts[base_idx + k] = 0;
            if (p->n <= 0 || (SIZE_T)p->n > n) continue;
            anchor[k] = pat_pick_anchor(p, &c2[k]);
            if (anchor[k] >= 0) {
                byte_mask[p->b[anchor[k]]][k >> 6] |= (1ULL << (k & 63));
            }
        }

        for (pos = 0; pos < n; pos++) {
            unsigned char cur = t[pos];
            unsigned int w;
            if (!(byte_mask[cur][0] | byte_mask[cur][1] | byte_mask[cur][2] | byte_mask[cur][3]))
                continue;
            for (w = 0u; w < 4u; w++) {
                uint64_t m = byte_mask[cur][w];
                while (m) {
                    unsigned int bit = (unsigned int)__builtin_ctzll(m);
                    unsigned int local_idx = (w << 6) | bit;
                    unsigned int pidx = (unsigned int)base_idx + local_idx;
                    const Pat *p = &pats[pidx];
                    SIZE_T start;
                    int a = anchor[local_idx], j, ok = 1;
                    m &= m - 1u;
                    if (pos < (SIZE_T)a) continue;
                    start = pos - (SIZE_T)a;
                    if (start + (SIZE_T)p->n > n) continue;
                    if (t[start + (SIZE_T)c2[local_idx]] != p->b[c2[local_idx]]) continue;
                    for (j = 0; j < p->n; j++) {
                        if (p->m[j] && t[start + (SIZE_T)j] != p->b[j]) { ok = 0; break; }
                    }
                    if (ok) {
                        cnts[pidx]++;
                        if (cnts[pidx] == 1) {
                            hits[pidx] = t + start;
                        } else {
                            byte_mask[p->b[a]][w] &= ~(1ULL << bit);
                        }
                    }
                }
            }
        }
    }
}

static inline void pat_find_batch(const Pat *pats, int npats, unsigned char *t, SIZE_T n,
                                  unsigned char **hits, int *cnts)
{
    sr_pat_find_batch(pats, npats, t, n, hits, cnts);
}

static inline int sr_find_near(const char *pat_str, unsigned char *anchor,
                               ptrdiff_t rel_lo, ptrdiff_t rel_hi,
                               unsigned char *img_base, unsigned int img_size,
                               unsigned char **out_hit)
{
    Pat p;
    uintptr_t img_lo, img_hi, lo, hi;
    intptr_t s_lo, s_hi;

    if (out_hit) *out_hit = NULL;
    if (!pat_str || !anchor || !img_base || !img_size || rel_hi <= rel_lo) return 0;
    if (!pat_parse(pat_str, &p)) return 0;

    img_lo = (uintptr_t)img_base;
    img_hi = img_lo + (uintptr_t)img_size;
    s_lo = (intptr_t)(uintptr_t)anchor + (intptr_t)rel_lo;
    s_hi = (intptr_t)(uintptr_t)anchor + (intptr_t)rel_hi;

    lo = (s_lo < (intptr_t)img_lo) ? img_lo : (uintptr_t)s_lo;
    hi = (s_hi > (intptr_t)img_hi) ? img_hi : (uintptr_t)s_hi;
    if (lo < img_lo || hi > img_hi || hi <= lo) return 0;

    return pat_find(&p, (unsigned char *)lo, (SIZE_T)(hi - lo), out_hit);
}

static inline int sr_wait_for_pattern(unsigned char *base, const char *pat_str,
                                        unsigned int max_polls, unsigned int poll_ms)
{
    Pat pat;
    unsigned int i;
    if (!base || !pat_str || !pat_parse(pat_str, &pat)) return 0;
    for (i = 0u; i < max_polls; i++) {
        unsigned char *text = NULL;
        SIZE_T tlen = 0;
        unsigned char *hit = NULL;
        if (text_range(base, &text, &tlen)) {
            if (pat_find(&pat, text, tlen, &hit) == 1) return 1;
        }
        Sleep(poll_ms);
    }
    return 0;
}

#endif /* SR_CORE_PE_SCAN_H */
