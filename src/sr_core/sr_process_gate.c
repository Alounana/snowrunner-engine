/* Read-only host process gate. Zero disk I/O, no build-number lock-in. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <wchar.h>
#include <windows.h>
#include "sr_process_gate.h"

#define SR_PG_BIT_D3D11 0x1u
#define SR_PG_BIT_DINPUT8 0x2u
#define SR_PG_BIT_GAME_RT 0x4u
#define SR_PG_REQUIRED_MASK (SR_PG_BIT_D3D11 | SR_PG_BIT_DINPUT8 | SR_PG_BIT_GAME_RT)
#define SR_PG_MAX_IMPORTS 256u
#define SR_PG_MAX_DLL_NAME 128u

static char pg_alower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static WCHAR pg_wlower(WCHAR c)
{
    return (c >= L'A' && c <= L'Z') ? (WCHAR)(c + 32) : c;
}

static int pg_aieq(const char *a, const char *b)
{
    while (*a && *b) {
        if (pg_alower(*a) != pg_alower(*b)) return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int pg_wieq(const WCHAR *a, const WCHAR *b)
{
    while (*a && *b) {
        if (pg_wlower(*a) != pg_wlower(*b)) return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int pg_fold_path(const WCHAR *src, WCHAR *dst, DWORD cap)
{
    DWORD out = 0;
    if (!src || !*src || !dst || cap == 0) return 0;
    if (src[0] == L'\\' && src[1] == L'\\' && src[2] == L'?' && src[3] == L'\\' && src[4] && src[5] == L':') {
        src += 4;
    }
    while (*src) {
        if (out + 1 >= cap) return 0;
        WCHAR c = *src++;
        if (c == L'/') c = L'\\';
        dst[out++] = c;
        if (c == L'\\') {
            while (src[0] == L'.' && (src[1] == L'\\' || src[1] == L'/'))
                src += 2;
        }
    }
    dst[out] = 0;
    return 1;
}

static int pg_extract_dir(const WCHAR *full_path, WCHAR *out_dir, DWORD cap)
{
    WCHAR folded[MAX_PATH];
    if (!pg_fold_path(full_path, folded, MAX_PATH)) return 0;
    WCHAR *slash = wcsrchr(folded, L'\\');
    if (!slash || slash == folded) return 0;
    size_t len = (size_t)(slash - folded);
    if (len + 1 > (size_t)cap) return 0;
    memcpy(out_dir, folded, len * sizeof(WCHAR));
    out_dir[len] = 0;
    return 1;
}

static const WCHAR *pg_leaf_name(const WCHAR *path)
{
    const WCHAR *leaf = path;
    while (*path) {
        if (*path == L'\\' || *path == L'/') leaf = path + 1;
        path++;
    }
    return leaf;
}

static int pg_rva_to_offset(const unsigned char *base, size_t image_size, const IMAGE_SECTION_HEADER *secs,
                            unsigned int nsec, DWORD rva, int is_mapped_image, size_t *out_off)
{
    if (is_mapped_image) {
        if ((size_t)rva >= image_size) return 0;
        *out_off = (size_t)rva;
        return 1;
    }
    for (unsigned int i = 0; i < nsec; i++) {
        DWORD vrva = secs[i].VirtualAddress;
        DWORD vsz = secs[i].Misc.VirtualSize;
        DWORD rsz = secs[i].SizeOfRawData;
        DWORD span = vsz > rsz ? vsz : rsz;
        if (rva >= vrva && (rva - vrva) < span) {
            DWORD delta = rva - vrva;
            if (delta >= rsz) return 0;
            size_t off = (size_t)secs[i].PointerToRawData + (size_t)delta;
            if (off >= image_size) return 0;
            *out_off = off;
            return 1;
        }
    }
    (void)base;
    return 0;
}

static unsigned int pg_classify_import(const char *name)
{
    if (pg_aieq(name, "d3d11.dll")) return SR_PG_BIT_D3D11;
    if (pg_aieq(name, "dinput8.dll")) return SR_PG_BIT_DINPUT8;
    if (pg_aieq(name, "hffbsdk.dll") || pg_aieq(name, "xaudio2_9redist.dll") ||
        pg_aieq(name, "eossdk-win64-shipping.dll"))
        return SR_PG_BIT_GAME_RT;
    return 0u;
}

int sr_process_match_game_image(const WCHAR *exe_path, const void *image_base, size_t image_size, int is_mapped_image)
{
    if (!exe_path || !*exe_path || !image_base || image_size < sizeof(IMAGE_DOS_HEADER) + sizeof(IMAGE_NT_HEADERS64))
        return 0;
    if (!pg_wieq(pg_leaf_name(exe_path), L"SnowRunner.exe")) return 0;

    const unsigned char *base = (const unsigned char *)image_base;
    IMAGE_DOS_HEADER dos;
    memcpy(&dos, base, sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < (LONG)sizeof(IMAGE_DOS_HEADER)) return 0;

    size_t nt_off = (size_t)dos.e_lfanew;
    if (nt_off > image_size || image_size - nt_off < sizeof(IMAGE_NT_HEADERS64)) return 0;

    IMAGE_NT_HEADERS64 nt;
    memcpy(&nt, base + nt_off, sizeof(nt));
    if (nt.Signature != IMAGE_NT_SIGNATURE) return 0;
    if (nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) return 0;
    if (nt.FileHeader.Characteristics & IMAGE_FILE_DLL) return 0;
    if (nt.FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER64)) return 0;
    if (nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return 0;
    if (nt.OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) return 0;

    DWORD imp_rva = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    DWORD imp_sz = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size;
    if (!imp_rva || imp_sz < sizeof(IMAGE_IMPORT_DESCRIPTOR)) return 0;

    unsigned int nsec = nt.FileHeader.NumberOfSections;
    size_t sec_off = nt_off + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) + nt.FileHeader.SizeOfOptionalHeader;
    if (nsec == 0 || sec_off > image_size || (size_t)nsec > (image_size - sec_off) / sizeof(IMAGE_SECTION_HEADER))
        return 0;
    const IMAGE_SECTION_HEADER *secs = (const IMAGE_SECTION_HEADER *)(base + sec_off);

    size_t imp_off = 0;
    if (!pg_rva_to_offset(base, image_size, secs, nsec, imp_rva, is_mapped_image, &imp_off)) return 0;

    unsigned int mask = 0u;
    for (unsigned int i = 0; i < SR_PG_MAX_IMPORTS; i++) {
        size_t desc_off = imp_off + (size_t)i * sizeof(IMAGE_IMPORT_DESCRIPTOR);
        if (desc_off > image_size || image_size - desc_off < sizeof(IMAGE_IMPORT_DESCRIPTOR)) break;

        IMAGE_IMPORT_DESCRIPTOR desc;
        memcpy(&desc, base + desc_off, sizeof(desc));
        if (desc.OriginalFirstThunk == 0 && desc.TimeDateStamp == 0 && desc.ForwarderChain == 0 && desc.Name == 0 &&
            desc.FirstThunk == 0)
            break;
        if (desc.Name == 0) continue;

        size_t name_off = 0;
        if (!pg_rva_to_offset(base, image_size, secs, nsec, desc.Name, is_mapped_image, &name_off)) continue;

        char dll_name[SR_PG_MAX_DLL_NAME];
        size_t max_copy = image_size - name_off;
        if (max_copy > SR_PG_MAX_DLL_NAME) max_copy = SR_PG_MAX_DLL_NAME;
        size_t len = 0;
        while (len < max_copy && base[name_off + len] != 0) {
            dll_name[len] = (char)base[name_off + len];
            len++;
        }
        if (len == 0 || len >= max_copy) continue;
        dll_name[len] = 0;

        mask |= pg_classify_import(dll_name);
        if ((mask & SR_PG_REQUIRED_MASK) == SR_PG_REQUIRED_MASK) return 1;
    }
    return 0;
}

int sr_process_is_game_host(HMODULE self_mod, WCHAR *out_dir, DWORD cap)
{
    WCHAR exe_path[MAX_PATH], self_path[MAX_PATH], exe_dir[MAX_PATH], self_dir[MAX_PATH];
    if (out_dir && cap > 0) out_dir[0] = 0;
    if (!self_mod) return 0;

    DWORD en = GetModuleFileNameW(NULL, exe_path, MAX_PATH);
    DWORD sn = GetModuleFileNameW(self_mod, self_path, MAX_PATH);
    if (!en || en >= MAX_PATH || !sn || sn >= MAX_PATH) return 0;
    if (!pg_extract_dir(exe_path, exe_dir, MAX_PATH) || !pg_extract_dir(self_path, self_dir, MAX_PATH)) return 0;
    if (!pg_wieq(exe_dir, self_dir)) return 0;

    const unsigned char *base = (const unsigned char *)GetModuleHandleW(NULL);
    if (!base) return 0;

    IMAGE_DOS_HEADER dos;
    memcpy(&dos, base, sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < (LONG)sizeof(IMAGE_DOS_HEADER) || dos.e_lfanew > 0x100000)
        return 0;

    IMAGE_NT_HEADERS64 nt;
    memcpy(&nt, base + (size_t)dos.e_lfanew, sizeof(nt));
    if (nt.Signature != IMAGE_NT_SIGNATURE || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return 0;

    size_t img_sz = (size_t)nt.OptionalHeader.SizeOfImage;
    if (img_sz < sizeof(IMAGE_DOS_HEADER) + sizeof(IMAGE_NT_HEADERS64)) return 0;
    if (!sr_process_match_game_image(exe_path, base, img_sz, 1)) return 0;

    if (out_dir) {
        size_t dir_len = wcslen(exe_dir);
        if (dir_len + 1 > (size_t)cap) return 0;
        memcpy(out_dir, exe_dir, (dir_len + 1) * sizeof(WCHAR));
    }
    return 1;
}
