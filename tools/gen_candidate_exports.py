#!/usr/bin/env python3
"""Generate per-candidate export headers and .def files for hid/iphlpapi proxies.

Preserves named exports, ordinal-only (NONAME) slots, explicit ordinals, and forwarder
metadata from the host System32 DLL without modifying legacy universal_proxy outputs.
"""

from __future__ import annotations

import argparse
import os
import re
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

FLAG_ORDINAL_ONLY = 1
FLAG_FORWARDER = 2

CANDIDATE_DLLS = {
    "hid": "hid.dll",
    "iphlpapi": "iphlpapi.dll",
}

ASCII_PRINTABLE_RE = re.compile(r"^[A-Za-z0-9_@?$?.:-]+$")


@dataclass(frozen=True)
class ExportSlot:
    idx: int
    ordinal: int
    name: str | None
    flags: int
    forwarder: str | None
    rva: int
    alias_group: int


@dataclass(frozen=True)
class ExportTableInfo:
    dll_name: str
    base: int
    num_functions: int
    slots: tuple[ExportSlot, ...]
    empty_ordinals: tuple[int, ...]
    alias_groups: dict[int, tuple[int, ...]]


def _parse_pe_sections(data: bytes) -> tuple[int, int, list[tuple[int, int, int, int]]]:
    if len(data) < 0x40 or data[:2] != b"MZ":
        raise ValueError("Not a valid MZ/PE binary")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if pe + 24 > len(data) or data[pe : pe + 4] != b"PE\0\0":
        raise ValueError("Missing PE signature")
    machine, nsec = struct.unpack_from("<HH", data, pe + 4)
    optsz = struct.unpack_from("<H", data, pe + 20)[0]
    if machine != 0x8664:
        raise ValueError(f"Expected x64 PE (0x8664), got 0x{machine:04X}")
    opt = pe + 24
    if opt + optsz > len(data) or optsz < 120:
        raise ValueError("Truncated PE optional header")
    magic = struct.unpack_from("<H", data, opt)[0]
    if magic != 0x20B:
        raise ValueError(f"Expected PE32+ optional header (0x20B), got 0x{magic:04X}")
    num_dd = struct.unpack_from("<I", data, opt + 108)[0]
    if num_dd < 1:
        raise ValueError("PE has no data directories")
    exp_rva, exp_sz = struct.unpack_from("<II", data, opt + 112)
    if exp_rva == 0 or exp_sz < 40:
        raise ValueError("PE has no valid export directory")

    sec_off = opt + optsz
    if sec_off + nsec * 40 > len(data):
        raise ValueError("Truncated PE section table")
    secs: list[tuple[int, int, int, int]] = []
    for i in range(nsec):
        o = sec_off + i * 40
        vsz, vrva, rsz, rptr = struct.unpack_from("<IIII", data, o + 8)
        span = max(vsz, rsz)
        secs.append((vrva, span, rptr, rsz))
    return exp_rva, exp_sz, secs


def _rva_to_off(rva: int, secs: list[tuple[int, int, int, int]], data_len: int) -> int:
    for vrva, span, rptr, rsz in secs:
        if vrva <= rva < vrva + span:
            delta = rva - vrva
            if delta >= rsz:
                raise ValueError(f"RVA 0x{rva:X} lies outside raw section bytes")
            off = rptr + delta
            if off >= data_len:
                raise ValueError(f"Raw offset 0x{off:X} out of file bounds")
            return off
    raise ValueError(f"Unmapped RVA 0x{rva:X}")


def _read_cstr(data: bytes, off: int, max_len: int = 512) -> str:
    end = data.find(b"\0", off, min(len(data), off + max_len))
    if end < 0 or end == off:
        raise ValueError(f"Unterminated or empty export string at offset 0x{off:X}")
    raw = data[off:end]
    text = raw.decode("ascii")
    if not ASCII_PRINTABLE_RE.match(text):
        raise ValueError(f"Unexpected characters in export string: {text!r}")
    return text


def read_export_table(path: Path, dll_name: str | None = None) -> ExportTableInfo:
    data = path.read_bytes()
    exp_rva, exp_sz, secs = _parse_pe_sections(data)
    eo = _rva_to_off(exp_rva, secs, len(data))
    if eo + 40 > len(data):
        raise ValueError("Truncated IMAGE_EXPORT_DIRECTORY")
    base, nfuncs, nnames, funcs_rva, names_rva, ords_rva = struct.unpack_from("<IIIIII", data, eo + 16)
    if nfuncs == 0 or nfuncs > 65535 or nnames > 65535:
        raise ValueError(f"Invalid export counts: funcs={nfuncs}, names={nnames}")

    fo = _rva_to_off(funcs_rva, secs, len(data))
    if fo + nfuncs * 4 > len(data):
        raise ValueError("Truncated AddressOfFunctions")

    idx_to_names: dict[int, list[str]] = {}
    if nnames:
        no = _rva_to_off(names_rva, secs, len(data))
        oo = _rva_to_off(ords_rva, secs, len(data))
        if no + nnames * 4 > len(data) or oo + nnames * 2 > len(data):
            raise ValueError("Truncated export name or ordinal table")
        seen_names: set[str] = set()
        for i in range(nnames):
            name_rva = struct.unpack_from("<I", data, no + i * 4)[0]
            func_idx = struct.unpack_from("<H", data, oo + i * 2)[0]
            if func_idx >= nfuncs:
                raise ValueError(f"Export ordinal index {func_idx} >= {nfuncs}")
            name = _read_cstr(data, _rva_to_off(name_rva, secs, len(data)))
            if name in seen_names:
                raise ValueError(f"Duplicate export name: {name}")
            seen_names.add(name)
            idx_to_names.setdefault(func_idx, []).append(name)

    rva_to_ords: dict[int, list[int]] = {}
    raw_slots: list[tuple[int, str | None, int, str | None, int]] = []
    empty_ordinals: list[int] = []

    for func_idx in range(nfuncs):
        rva = struct.unpack_from("<I", data, fo + func_idx * 4)[0]
        ordinal = base + func_idx
        if rva == 0:
            empty_ordinals.append(ordinal)
            continue
        is_fwd = exp_rva <= rva < exp_rva + exp_sz
        fwd_str = _read_cstr(data, _rva_to_off(rva, secs, len(data))) if is_fwd else None
        if not is_fwd:
            rva_to_ords.setdefault(rva, []).append(ordinal)
        names = idx_to_names.get(func_idx, [])
        if names:
            flags = FLAG_FORWARDER if is_fwd else 0
            for nm in names:
                raw_slots.append((ordinal, nm, flags, fwd_str, rva))
        else:
            flags = FLAG_ORDINAL_ONLY | (FLAG_FORWARDER if is_fwd else 0)
            raw_slots.append((ordinal, None, flags, fwd_str, rva))

    alias_rva_id: dict[int, int] = {}
    alias_groups: dict[int, tuple[int, ...]] = {}
    next_gid = 1
    for rva, ords in sorted(rva_to_ords.items()):
        if len(ords) > 1:
            alias_rva_id[rva] = next_gid
            alias_groups[next_gid] = tuple(ords)
            next_gid += 1

    slots = tuple(
        ExportSlot(
            idx=i,
            ordinal=ordinal,
            name=name,
            flags=flags,
            forwarder=fwd_str,
            rva=rva,
            alias_group=0 if (flags & FLAG_FORWARDER) else alias_rva_id.get(rva, 0),
        )
        for i, (ordinal, name, flags, fwd_str, rva) in enumerate(raw_slots)
    )
    if not slots:
        raise ValueError(f"No active exports found in {path}")
    return ExportTableInfo(
        dll_name=(dll_name or path.name).lower(),
        base=base,
        num_functions=nfuncs,
        slots=slots,
        empty_ordinals=tuple(empty_ordinals),
        alias_groups=alias_groups,
    )


def leaders(info: ExportTableInfo) -> list[int]:
    # One untyped tail jump per shared code RVA. Keep all names and ordinals.
    first: dict[int, int] = {}
    return [first.setdefault(s.rva, s.idx) if s.alias_group else s.idx for s in info.slots]


def render_header(info: ExportTableInfo) -> str:
    named_count = sum(1 for s in info.slots if not (s.flags & FLAG_ORDINAL_ONLY))
    ord_only_count = sum(1 for s in info.slots if (s.flags & FLAG_ORDINAL_ONLY))
    fwd_count = sum(1 for s in info.slots if (s.flags & FLAG_FORWARDER))

    lines = [
        "/* auto-generated by tools/gen_candidate_exports.py -- do not edit */",
        "#pragma once",
        "",
        f'#define SR_CAND_DLL_NAME_W L"{info.dll_name}"',
        f'#define SR_CAND_DLL_NAME_A "{info.dll_name}"',
        f"#define SR_CAND_EXPORT_BASE {info.base}u",
        f"#define SR_CAND_EXPORT_COUNT {len(info.slots)}u",
        f"#define SR_CAND_NAMED_COUNT {named_count}u",
        f"#define SR_CAND_ORDINAL_ONLY_COUNT {ord_only_count}u",
        f"#define SR_CAND_FORWARDER_COUNT {fwd_count}u",
        f"#define SR_CAND_ALIAS_GROUP_COUNT {len(info.alias_groups)}u",
        "",
        "/* X(idx, ordinal, flags, name_literal_or_null, leader, unavailable_result) */",
        "#define SR_CAND_EXPORT_LIST(X) \\",
    ]
    shared = leaders(info)
    status = {"GetAdaptersInfo", "GetAdaptersAddresses", "ConvertInterfaceIndexToLuid"}
    for i, slot in enumerate(info.slots):
        sep = " \\" if i + 1 < len(info.slots) else ""
        name_lit = f'"{slot.name}"' if slot.name is not None else "NULL"
        error = "ERROR_PROC_NOT_FOUND" if info.dll_name == "iphlpapi.dll" and slot.name in status else "0"
        lines.append(f"    X({slot.idx}, {slot.ordinal}u, {slot.flags}u, {name_lit}, {shared[i]}u, {error}){sep}")

    lines.append("")
    lines.append("/* T(idx) */")
    lines.append("#define SR_CAND_THUNK_LIST(T) \\")
    for i, slot in enumerate(info.slots):
        sep = " \\" if i + 1 < len(info.slots) else ""
        lines.append(f"    T({slot.idx}){sep}")
    lines.append("")
    return "\n".join(lines)


def render_def(info: ExportTableInfo) -> str:
    lines = [
        "; auto-generated by tools/gen_candidate_exports.py -- do not edit",
        f"LIBRARY {info.dll_name}",
        "EXPORTS",
    ]
    for slot, leader in zip(info.slots, leaders(info)):
        sym = f"sr_cand_thunk_{leader}"
        if slot.name is not None:
            lines.append(f"    {slot.name}={sym} @{slot.ordinal}")
        else:
            lines.append(f"    sr_ord_{slot.ordinal}={sym} @{slot.ordinal} NONAME")
    lines.append("")
    return "\n".join(lines)


def resolve_system_dll(target: str) -> Path:
    sys32 = Path(os.environ.get("SystemRoot", r"C:\Windows")) / "System32"
    return sys32 / CANDIDATE_DLLS[target]


def generate_candidate(target: str, dll_path: Path | None, header_out: Path, def_out: Path) -> ExportTableInfo:
    src = dll_path if dll_path is not None else resolve_system_dll(target)
    info = read_export_table(src, dll_name=CANDIDATE_DLLS[target])
    header_out.parent.mkdir(parents=True, exist_ok=True)
    def_out.parent.mkdir(parents=True, exist_ok=True)
    header_out.write_text(render_header(info), encoding="utf-8", newline="\n")
    def_out.write_text(render_def(info), encoding="utf-8", newline="\n")
    return info


def _build_synthetic_pe(
    *,
    base: int,
    func_rvas: list[int],
    named: list[tuple[str, int]],
    forwarders: dict[int, bytes],
) -> bytes:
    """Build a minimal valid x64 PE image with an export section for parser self-tests."""
    sec_rva = 0x1000
    sec_raw = 0x200
    exp_dir_size = 40
    func_off = exp_dir_size
    name_ptr_off = func_off + len(func_rvas) * 4
    ord_off = name_ptr_off + len(named) * 4
    str_off = ord_off + len(named) * 2
    if str_off % 4:
        str_off += 4 - (str_off % 4)

    str_blob = bytearray()
    name_rvas: list[int] = []
    for nm, _ in named:
        name_rvas.append(sec_rva + str_off + len(str_blob))
        str_blob.extend(nm.encode("ascii") + b"\0")

    patched_funcs = list(func_rvas)
    for idx, fwd in forwarders.items():
        patched_funcs[idx] = sec_rva + str_off + len(str_blob)
        str_blob.extend(fwd + b"\0")

    exp_total_sz = str_off + len(str_blob)
    sec_bytes = bytearray(exp_total_sz)
    struct.pack_into(
        "<IIIIII",
        sec_bytes,
        16,
        base,
        len(patched_funcs),
        len(named),
        sec_rva + func_off,
        sec_rva + name_ptr_off,
        sec_rva + ord_off,
    )
    for i, rva in enumerate(patched_funcs):
        struct.pack_into("<I", sec_bytes, func_off + i * 4, rva)
    for i, rva in enumerate(name_rvas):
        struct.pack_into("<I", sec_bytes, name_ptr_off + i * 4, rva)
    for i, (_, fidx) in enumerate(named):
        struct.pack_into("<H", sec_bytes, ord_off + i * 2, fidx)
    sec_bytes[str_off : str_off + len(str_blob)] = str_blob

    hdr = bytearray(sec_raw)
    hdr[0:2] = b"MZ"
    pe = 0x80
    struct.pack_into("<I", hdr, 0x3C, pe)
    hdr[pe : pe + 4] = b"PE\0\0"
    struct.pack_into("<HH", hdr, pe + 4, 0x8664, 1)  # AMD64, 1 section
    struct.pack_into("<H", hdr, pe + 20, 0xF0)  # SizeOfOptionalHeader
    opt = pe + 24
    struct.pack_into("<H", hdr, opt, 0x20B)  # PE32+
    struct.pack_into("<I", hdr, opt + 108, 16)  # NumberOfRvaAndSizes
    struct.pack_into("<II", hdr, opt + 112, sec_rva, exp_total_sz)
    sec_hdr = opt + 0xF0
    hdr[sec_hdr : sec_hdr + 8] = b".edata\0\0"
    struct.pack_into("<IIII", hdr, sec_hdr + 8, len(sec_bytes), sec_rva, len(sec_bytes), sec_raw)
    return bytes(hdr) + bytes(sec_bytes)


def run_self_test() -> int:
    if __package__:
        from . import tool_temp
    else:
        import tool_temp

    with tool_temp.scratch(prefix="sr_cand_exp_") as tmp_dir:
        tmp = Path(tmp_dir)
        # 1. Synthetic PE with named, ordinal-only, empty slot, alias group, and forwarder
        syn_path = tmp / "synthetic.dll"
        syn_bytes = _build_synthetic_pe(
            base=1101,
            func_rvas=[
                0x2000,  # #1101 ordinal-only, aliased with #1103
                0x0000,  # #1102 empty slot
                0x2000,  # #1103 named Alpha, aliased with #1101
                0x0000,  # #1104 forwarder -> dbgcore.Beta
            ],
            named=[("Alpha", 2), ("Beta", 3)],
            forwarders={3: b"dbgcore.Beta"},
        )
        syn_path.write_bytes(syn_bytes)
        info = read_export_table(syn_path, dll_name="synthetic.dll")
        assert info.base == 1101 and info.num_functions == 4
        assert info.empty_ordinals == (1102,)
        assert len(info.slots) == 3
        assert info.slots[0].ordinal == 1101 and info.slots[0].name is None
        assert info.slots[0].flags == FLAG_ORDINAL_ONLY
        assert info.slots[1].ordinal == 1103 and info.slots[1].name == "Alpha"
        assert info.slots[1].alias_group == info.slots[0].alias_group != 0
        assert info.slots[2].ordinal == 1104 and info.slots[2].name == "Beta"
        assert info.slots[2].flags == FLAG_FORWARDER and info.slots[2].forwarder == "dbgcore.Beta"

        def_text = render_def(info)
        hdr_text = render_header(info)
        assert "sr_ord_1101=sr_cand_thunk_0 @1101 NONAME" in def_text
        assert "Alpha=sr_cand_thunk_0 @1103" in def_text
        assert "Beta=sr_cand_thunk_2 @1104" in def_text
        assert "#define SR_CAND_ORDINAL_ONLY_COUNT 1u" in hdr_text
        assert "#define SR_CAND_FORWARDER_COUNT 1u" in hdr_text

        # 2. Reject invalid PE
        bad_path = tmp / "bad.dll"
        bad_path.write_bytes(b"NOT_A_PE")
        try:
            read_export_table(bad_path)
        except ValueError:
            pass
        else:
            raise AssertionError("Invalid PE was not rejected")

        # 3. Verify live System32 candidate DLLs when available on Windows
        if os.name == "nt":
            for target in CANDIDATE_DLLS:
                sys_dll = resolve_system_dll(target)
                assert sys_dll.is_file(), f"Missing host system DLL: {sys_dll}"
                tinfo = read_export_table(sys_dll, dll_name=CANDIDATE_DLLS[target])
                assert len(tinfo.slots) > 0
                if target == "hid":
                    assert any(s.name == "HidD_GetHidGuid" for s in tinfo.slots)
                elif target == "iphlpapi":
                    assert any(s.name == "GetAdaptersInfo" for s in tinfo.slots)
                    assert any(s.name == "GetAdaptersAddresses" for s in tinfo.slots)

    print("[gen_candidate_exports self-test] PASS")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate candidate proxy exports header and .def")
    parser.add_argument("--target", choices=sorted(CANDIDATE_DLLS.keys()))
    parser.add_argument("--dll", type=Path, default=None, help="Optional override PE path")
    parser.add_argument("--header-out", type=Path, default=None)
    parser.add_argument("--def-out", type=Path, default=None)
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()

    if args.self_test:
        return run_self_test()

    if not args.target or not args.header_out or not args.def_out:
        parser.error("--target, --header-out, and --def-out are required unless --self-test is set")

    info = generate_candidate(args.target, args.dll, args.header_out, args.def_out)
    ord_only = sum(1 for s in info.slots if s.flags & FLAG_ORDINAL_ONLY)
    fwds = sum(1 for s in info.slots if s.flags & FLAG_FORWARDER)
    print(
        f"[gen_candidate_exports] {info.dll_name}: {len(info.slots)} exports "
        f"(base={info.base}, ord_only={ord_only}, forwarders={fwds}, alias_groups={len(info.alias_groups)})"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
