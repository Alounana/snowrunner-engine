#ifndef SR_CORE_LDE_H
#define SR_CORE_LDE_H

/* ------------------------------------------------------------------ */
/* Lightweight x86-64 instruction length decoder & auto-trampoline    */
/* ------------------------------------------------------------------ */
enum {
    SR_INSN_RIP_REL     = 1u << 0, /* ModRM mod==0 && rm==5 ([rip+disp32]) */
    SR_INSN_CALL_REL32  = 1u << 1, /* E8 rel32 */
    SR_INSN_JMP_REL32   = 1u << 2, /* E9 rel32 */
    SR_INSN_JCC_REL32   = 1u << 3, /* 0F 80..8F rel32 */
    SR_INSN_JMP_REL8    = 1u << 4, /* EB rel8 */
    SR_INSN_JCC_REL8    = 1u << 5, /* 70..7F rel8 */
    SR_INSN_UNSAFE_CTRL = 1u << 6  /* ret / int3 / loop / jrcxz / jmp indirect */
};

typedef struct {
    uint8_t len;
    uint8_t flags;
    uint8_t disp_off;
    uint8_t disp_size;
    uint8_t opcode_off;
} SrInsnInfo;

static inline int sr_lde_is_legacy_prefix(uint8_t b)
{
    switch (b) {
    case 0x26: case 0x2E: case 0x36: case 0x3E:
    case 0x64: case 0x65: case 0x66: case 0x67:
    case 0xF0: case 0xF2: case 0xF3:
        return 1;
    default:
        return 0;
    }
}

static inline int sr_lde_map1_has_modrm(uint8_t op)
{
    if (op >= 0x80u && op <= 0x8Fu) return 0; /* Jcc rel32 */
    if (op >= 0xC8u && op <= 0xCFu) return 0; /* bswap */
    switch (op) {
    case 0x05: case 0x06: case 0x07: case 0x08: case 0x09: case 0x0B:
    case 0x0E: case 0x30: case 0x31: case 0x32: case 0x33: case 0x34:
    case 0x35: case 0x37: case 0x77: case 0xA0: case 0xA1: case 0xA2:
    case 0xA8: case 0xA9: case 0xAA:
        return 0;
    default:
        return 1;
    }
}

static inline uint8_t sr_lde_map1_imm_size(uint8_t op)
{
    switch (op) {
    case 0x70: case 0x71: case 0x72: case 0x73:
    case 0xA4: case 0xAC:
    case 0xBA:
    case 0xC2: case 0xC4: case 0xC5: case 0xC6:
        return 1u;
    default:
        return 0u;
    }
}

static inline uint8_t sr_lde_x64(const uint8_t *code, size_t max_len, SrInsnInfo *out)
{
    size_t pos = 0u;
    int has_66 = 0, has_67 = 0;
    uint8_t rex = 0u;
    int is_vex = 0;
    uint8_t map = 0u;
    uint8_t op = 0u;
    int has_modrm = 0;
    uint8_t modrm = 0u;
    uint8_t imm_sz = 0u;
    SrInsnInfo info;

    memset(&info, 0, sizeof(info));
    if (!code || max_len == 0u) {
        if (out) *out = info;
        return 0u;
    }

    while (pos < max_len && pos < 15u && sr_lde_is_legacy_prefix(code[pos])) {
        if (code[pos] == 0x66u) has_66 = 1;
        else if (code[pos] == 0x67u) has_67 = 1;
        pos++;
    }
    if (pos >= max_len || pos >= 15u) {
        if (out) *out = info;
        return 0u;
    }

    if ((code[pos] & 0xF0u) == 0x40u) {
        rex = code[pos++];
        if (pos >= max_len || pos >= 15u) {
            if (out) *out = info;
            return 0u;
        }
    } else if (code[pos] == 0xC5u) {
        if (pos + 2u >= max_len) {
            if (out) *out = info;
            return 0u;
        }
        is_vex = 1;
        map = 1u;
        pos += 2u;
    } else if (code[pos] == 0xC4u) {
        uint8_t b1, b2;
        if (pos + 3u >= max_len) {
            if (out) *out = info;
            return 0u;
        }
        b1 = code[pos + 1u];
        b2 = code[pos + 2u];
        is_vex = 1;
        map = (uint8_t)(b1 & 0x1Fu);
        if (b2 & 0x80u) rex |= 0x48u;
        if (map < 1u || map > 3u) {
            if (out) *out = info;
            return 0u;
        }
        pos += 3u;
    }

    if (pos >= max_len || pos >= 15u) {
        if (out) *out = info;
        return 0u;
    }

    if (!is_vex) {
        op = code[pos];
        if (op == 0x0Fu) {
            pos++;
            if (pos >= max_len || pos >= 15u) {
                if (out) *out = info;
                return 0u;
            }
            op = code[pos];
            if (op == 0x38u) {
                map = 2u;
                pos++;
            } else if (op == 0x3Au) {
                map = 3u;
                pos++;
            } else {
                map = 1u;
            }
            if (pos >= max_len || pos >= 15u) {
                if (out) *out = info;
                return 0u;
            }
        }
    }

    info.opcode_off = (uint8_t)pos;
    op = code[pos++];

    if (map == 0u) {
        uint8_t imm_z = (uint8_t)(has_66 ? 2u : 4u);
        if (op < 0x40u) {
            uint8_t lo = (uint8_t)(op & 7u);
            if (lo < 4u) {
                has_modrm = 1;
            } else if (lo == 4u) {
                imm_sz = 1u;
            } else if (lo == 5u) {
                imm_sz = imm_z;
            } else {
                /* 06/07/0E/16/17/1E/1F/27/2F/37/3F invalid in 64-bit mode */
                if (out) *out = info;
                return 0u;
            }
        } else if (op >= 0x50u && op <= 0x5Fu) {
            has_modrm = 0;
        } else if (op >= 0x60u && op <= 0x6Fu) {
            if (op == 0x63u) {
                has_modrm = 1;
            } else if (op == 0x68u) {
                imm_sz = imm_z;
            } else if (op == 0x69u) {
                has_modrm = 1;
                imm_sz = imm_z;
            } else if (op == 0x6Au) {
                imm_sz = 1u;
            } else if (op == 0x6Bu) {
                has_modrm = 1;
                imm_sz = 1u;
            } else if (op < 0x6Cu) {
                if (out) *out = info;
                return 0u;
            }
        } else if (op >= 0x70u && op <= 0x7Fu) {
            info.flags |= SR_INSN_JCC_REL8;
            info.disp_off = (uint8_t)pos;
            info.disp_size = 1u;
            imm_sz = 1u;
        } else if (op >= 0x80u && op <= 0x8Fu) {
            has_modrm = 1;
            if (op == 0x80u || op == 0x83u) imm_sz = 1u;
            else if (op == 0x81u) imm_sz = imm_z;
            else if (op == 0x82u) {
                if (out) *out = info;
                return 0u;
            }
        } else if (op >= 0x90u && op <= 0x9Fu) {
            if (op == 0x9Au) {
                if (out) *out = info;
                return 0u;
            }
        } else if (op >= 0xA0u && op <= 0xA3u) {
            imm_sz = (uint8_t)(has_67 ? 4u : 8u);
        } else if (op == 0xA8u) {
            imm_sz = 1u;
        } else if (op == 0xA9u) {
            imm_sz = imm_z;
        } else if (op >= 0xB0u && op <= 0xB7u) {
            imm_sz = 1u;
        } else if (op >= 0xB8u && op <= 0xBFu) {
            imm_sz = (rex & 0x08u) ? 8u : imm_z;
        } else if (op == 0xC0u || op == 0xC1u || op == 0xC6u) {
            has_modrm = 1;
            imm_sz = 1u;
        } else if (op == 0xC2u || op == 0xCAu) {
            info.flags |= SR_INSN_UNSAFE_CTRL;
            imm_sz = 2u;
        } else if (op == 0xC3u || op == 0xCBu || op == 0xCCu || op == 0xCFu) {
            info.flags |= SR_INSN_UNSAFE_CTRL;
        } else if (op == 0xC7u) {
            has_modrm = 1;
            imm_sz = imm_z;
        } else if (op == 0xC8u) {
            imm_sz = 3u;
        } else if (op == 0xCDu) {
            info.flags |= SR_INSN_UNSAFE_CTRL;
            imm_sz = 1u;
        } else if ((op >= 0xD0u && op <= 0xD3u) || (op >= 0xD8u && op <= 0xDFu)) {
            has_modrm = 1;
        } else if (op >= 0xE0u && op <= 0xE3u) {
            info.flags |= SR_INSN_UNSAFE_CTRL;
            imm_sz = 1u;
        } else if (op >= 0xE4u && op <= 0xE7u) {
            imm_sz = 1u;
        } else if (op == 0xE8u) {
            info.flags |= SR_INSN_CALL_REL32;
            info.disp_off = (uint8_t)pos;
            info.disp_size = 4u;
            imm_sz = 4u;
        } else if (op == 0xE9u) {
            info.flags |= SR_INSN_JMP_REL32;
            info.disp_off = (uint8_t)pos;
            info.disp_size = 4u;
            imm_sz = 4u;
        } else if (op == 0xEBu) {
            info.flags |= SR_INSN_JMP_REL8;
            info.disp_off = (uint8_t)pos;
            info.disp_size = 1u;
            imm_sz = 1u;
        } else if (op == 0xF1u || op == 0xF4u) {
            info.flags |= SR_INSN_UNSAFE_CTRL;
        } else if (op == 0xF6u || op == 0xF7u || op == 0xFEu || op == 0xFFu) {
            has_modrm = 1;
        }
    } else if (map == 1u) {
        if (op >= 0x80u && op <= 0x8Fu) {
            info.flags |= SR_INSN_JCC_REL32;
            info.disp_off = (uint8_t)pos;
            info.disp_size = 4u;
            imm_sz = 4u;
        } else {
            has_modrm = sr_lde_map1_has_modrm(op);
            imm_sz = sr_lde_map1_imm_size(op);
            if (op == 0x05u || op == 0x07u || op == 0x0Bu)
                info.flags |= SR_INSN_UNSAFE_CTRL;
        }
    } else if (map == 2u) {
        has_modrm = 1;
        imm_sz = 0u;
    } else { /* map == 3u (0F 3A xx) */
        has_modrm = 1;
        imm_sz = 1u;
    }

    if (has_modrm) {
        uint8_t mod, rm;
        if (pos >= max_len || pos >= 15u) {
            if (out) *out = info;
            return 0u;
        }
        modrm = code[pos++];
        mod = (uint8_t)((modrm >> 6) & 3u);
        rm  = (uint8_t)(modrm & 7u);

        if (map == 0u && (op == 0xF6u || op == 0xF7u)) {
            uint8_t reg = (uint8_t)((modrm >> 3) & 7u);
            if (reg <= 1u) imm_sz = (op == 0xF6u) ? 1u : (uint8_t)(has_66 ? 2u : 4u);
        } else if (map == 0u && op == 0xFFu) {
            uint8_t reg = (uint8_t)((modrm >> 3) & 7u);
            if (reg == 4u || reg == 5u) info.flags |= SR_INSN_UNSAFE_CTRL;
        }

        if (mod != 3u) {
            if (rm == 4u) {
                uint8_t sib;
                if (pos >= max_len || pos >= 15u) {
                    if (out) *out = info;
                    return 0u;
                }
                sib = code[pos++];
                if (mod == 0u && (sib & 7u) == 5u) {
                    info.disp_off = (uint8_t)pos;
                    info.disp_size = 4u;
                    pos += 4u;
                }
            } else if (mod == 0u && rm == 5u) {
                info.flags |= SR_INSN_RIP_REL;
                info.disp_off = (uint8_t)pos;
                info.disp_size = 4u;
                pos += 4u;
            }
            if (mod == 1u) {
                info.disp_off = (uint8_t)pos;
                info.disp_size = 1u;
                pos += 1u;
            } else if (mod == 2u) {
                info.disp_off = (uint8_t)pos;
                info.disp_size = 4u;
                pos += 4u;
            }
        }
    }

    pos += (size_t)imm_sz;
    if (pos == 0u || pos > max_len || pos > 15u) {
        if (out) {
            memset(out, 0, sizeof(*out));
        }
        return 0u;
    }

    info.len = (uint8_t)pos;
    if (out) *out = info;
    return info.len;
}

static inline unsigned int sr_lde_prologue_len(const uint8_t *fn, unsigned int min_bytes)
{
    unsigned int total = 0u;
    if (!fn || min_bytes == 0u || min_bytes > 32u) return 0u;
    while (total < min_bytes) {
        SrInsnInfo info;
        uint8_t ilen = sr_lde_x64(fn + total, 32u - total, &info);
        if (ilen == 0u) return 0u;
        if (info.flags & SR_INSN_UNSAFE_CTRL) return 0u;
        total += (unsigned int)ilen;
        if (total > 32u) return 0u;
    }
    return total;
}

static inline int sr_lde_emit_trampoline(unsigned char **cursor, const unsigned char *code_end,
                                         const unsigned char *target_fn, unsigned int min_stolen,
                                         unsigned int *out_stolen, unsigned char **out_tramp)
{
    unsigned int stolen;
    unsigned int off = 0u;
    unsigned char *dst;

    if (!cursor || !*cursor || !code_end || !target_fn) return 0;
    stolen = sr_lde_prologue_len(target_fn, min_stolen);
    if (stolen < min_stolen) return 0;

    dst = *cursor;
    while (off < stolen) {
        SrInsnInfo info;
        uint8_t ilen = sr_lde_x64(target_fn + off, stolen - off, &info);
        if (ilen == 0u) return 0;

        if (info.flags & (SR_INSN_JMP_REL8 | SR_INSN_JCC_REL8)) {
            int8_t rel8 = (int8_t)target_fn[off + info.disp_off];
            uintptr_t abs_tgt = (uintptr_t)(target_fn + off + ilen) + (intptr_t)rel8;
            unsigned int out_sz = (info.flags & SR_INSN_JMP_REL8) ? 5u : 6u;
            intptr_t diff;
            int32_t rel32;

            if (abs_tgt >= (uintptr_t)target_fn && abs_tgt < (uintptr_t)(target_fn + stolen))
                return 0; /* intra-prologue short branch cannot be safely relocated naively */
            if (dst + out_sz > code_end) return 0;

            diff = (intptr_t)(abs_tgt - (uintptr_t)(dst + out_sz));
            if (diff < INT32_MIN || diff > INT32_MAX) return 0;
            rel32 = (int32_t)diff;

            if (info.flags & SR_INSN_JMP_REL8) {
                dst[0] = 0xE9u;
                memcpy(dst + 1, &rel32, 4);
            } else {
                dst[0] = 0x0Fu;
                dst[1] = (uint8_t)(0x80u | (target_fn[off + info.opcode_off] & 0x0Fu));
                memcpy(dst + 2, &rel32, 4);
            }
            dst += out_sz;
        } else {
            if (dst + ilen > code_end) return 0;
            memcpy(dst, target_fn + off, ilen);

            if (info.flags & (SR_INSN_RIP_REL | SR_INSN_CALL_REL32 | SR_INSN_JMP_REL32 | SR_INSN_JCC_REL32)) {
                int32_t old_disp;
                uintptr_t abs_tgt;
                intptr_t diff;
                int32_t new_disp;
                if (info.disp_size != 4u || (unsigned int)info.disp_off + 4u > (unsigned int)ilen)
                    return 0;
                memcpy(&old_disp, target_fn + off + info.disp_off, 4);
                /* Note: for RIP-relative with trailing imm (e.g. mov/cmp [rip+d], imm), RIP is end of insn (target_fn + off + ilen). */
                abs_tgt = (uintptr_t)(target_fn + off + ilen) + (intptr_t)old_disp;
                diff = (intptr_t)(abs_tgt - (uintptr_t)(dst + ilen));
                if (diff < INT32_MIN || diff > INT32_MAX) return 0;
                new_disp = (int32_t)diff;
                memcpy(dst + info.disp_off, &new_disp, 4);
            }
            dst += ilen;
        }
        off += (unsigned int)ilen;
    }

    if (dst + 5u > code_end) return 0;
    {
        const unsigned char *ret_addr = target_fn + stolen;
        intptr_t diff = (intptr_t)((uintptr_t)ret_addr - (uintptr_t)(dst + 5u));
        int32_t rel32;
        if (diff < INT32_MIN || diff > INT32_MAX) return 0;
        rel32 = (int32_t)diff;
        dst[0] = 0xE9u;
        memcpy(dst + 1, &rel32, 4);
        dst += 5u;
    }

    if (out_tramp) *out_tramp = *cursor;
    if (out_stolen) *out_stolen = stolen;
    *cursor = dst;
    return 1;
}

static inline unsigned char *sr_lde_emit_detour_stub(unsigned char **cursor, const unsigned char *code_end,
                                                     const void *hook_fn)
{
    unsigned char *dst;
    uint64_t addr;
    if (!cursor || !*cursor || !code_end || !hook_fn || *cursor + 12u > code_end)
        return NULL;
    dst = *cursor;
    addr = (uint64_t)(uintptr_t)hook_fn;
    dst[0] = 0x48u;
    dst[1] = 0xB8u;
    memcpy(dst + 2, &addr, 8);
    dst[10] = 0xFFu;
    dst[11] = 0xE0u;
    *cursor = dst + 12u;
    return dst;
}

#endif /* SR_CORE_LDE_H */
