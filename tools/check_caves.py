#!/usr/bin/env python3
"""
Compile all assembly cave tables (caves.S) into COFF objects and audit:
  1. Zero COFF relocations in the object file (checked via llvm-objdump -r).
  2. Blob size > 0 and <= per-module W^X code page budget.
  3. SrCaveDesc (<HHI) bounds: non-empty unique cave IDs, offset + size <= len(blob).
  4. SrCaveReloc (<HHHBB) bounds: valid cave ID, kind in {1,2}, patch_off + width <= desc.size,
     next_off <= desc.size.
  5. Disassembly sanity via llvm-objdump -d --disassemble-all -j <blob_sec>:
     zero <unknown>, ud2, or int3 instructions inside any [offset, offset + size) descriptor range.

Usage:
  python tools/check_caves.py
  python tools/check_caves.py --self-test
"""
from __future__ import annotations

import argparse
import re
import shutil
import struct
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

if __package__:
    from . import tool_temp
    from .zig_env import zig_environment
else:
    import tool_temp
    from zig_env import zig_environment

ROOT = Path(__file__).resolve().parent.parent
ZIG_EXE = ROOT / "build" / "zig" / "zig-x86_64-windows-0.14.1" / "zig.exe"
LLVM_OBJDUMP_FALLBACK = Path(r"D:\RE-Tools\LLVM\bin\llvm-objdump.exe")

SR_RK_RIP32 = 1
SR_RK_ABS64 = 2


@dataclass(frozen=True)
class CaveModuleSpec:
    name: str
    asm_rel: str
    include_dirs: tuple[str, ...]
    blob_sec: str
    desc_sec: str
    rel_sec: str
    code_budget: int


CAVE_MODULES: tuple[CaveModuleSpec, ...] = (
    CaveModuleSpec(
        name="240Hz",
        asm_rel="src/hz240/caves.S",
        include_dirs=("src/hz240", "src/sr_core"),
        blob_sec=".rdata$cblob",
        desc_sec=".rdata$cdesc",
        rel_sec=".rdata$crel",
        code_budget=0x3000,
    ),
    CaveModuleSpec(
        name="SR_Tweaks",
        asm_rel="src/tweaks/caves.S",
        include_dirs=("src/tweaks", "src/sr_core"),
        blob_sec=".rdata$twkblob",
        desc_sec=".rdata$twkdesc",
        rel_sec=".rdata$twkrel",
        code_budget=0x3000,
    ),
    CaveModuleSpec(
        name="SR_Coop",
        asm_rel="src/coop/caves.S",
        include_dirs=("src/coop", "src/sr_core"),
        blob_sec=".rdata$coopblob",
        desc_sec=".rdata$coopdesc",
        rel_sec=".rdata$cooprel",
        code_budget=0x4000,
    ),
)


def resolve_tool(name: str, fallback: Path) -> str:
    found = shutil.which(name)
    if found:
        return found
    if fallback.is_file():
        return str(fallback)
    raise FileNotFoundError(f"Required tool '{name}' not found on PATH or at {fallback}")


def parse_coff_sections(data: bytes) -> dict[str, bytes]:
    if len(data) < 20:
        raise ValueError("COFF object shorter than IMAGE_FILE_HEADER")
    _machine, num_sec, _td, sym_off, num_syms, opt_hdr_sz, _chars = struct.unpack_from("<HHIIIHH", data, 0)
    sec_off = 20 + opt_hdr_sz
    strtab_off = sym_off + num_syms * 18 if sym_off and num_syms else 0
    strtab_sz = struct.unpack_from("<I", data, strtab_off)[0] if strtab_off and strtab_off + 4 <= len(data) else 0

    sections: dict[str, bytes] = {}
    for i in range(num_sec):
        off = sec_off + i * 40
        if off + 40 > len(data):
            raise ValueError(f"Truncated COFF section header #{i}")
        raw_name, _vsz, _va, raw_sz, ptr_raw, _p_rel, _p_ln, _n_rel, _n_ln, _s_chars = struct.unpack_from(
            "<8sIIIIIIHHI", data, off
        )
        raw_name_z = raw_name.split(b"\x00", 1)[0]
        if raw_name_z.startswith(b"/") and raw_name_z[1:].isdigit() and strtab_off:
            idx = int(raw_name_z[1:].decode("ascii"))
            if idx >= strtab_sz:
                raise ValueError(f"COFF string table offset out of range: /{idx}")
            end = data.find(b"\x00", strtab_off + idx, strtab_off + strtab_sz)
            if end < 0:
                end = strtab_off + strtab_sz
            sec_name = data[strtab_off + idx : end].decode("utf-8", errors="replace")
        else:
            sec_name = raw_name_z.decode("utf-8", errors="replace")
        sec_bytes = data[ptr_raw : ptr_raw + raw_sz] if ptr_raw and raw_sz else b""
        sections[sec_name] = sec_bytes
    return sections


def validate_cave_tables(
    mod_name: str,
    blob: bytes,
    desc_bytes: bytes,
    rel_bytes: bytes,
    code_budget: int,
) -> tuple[dict[int, tuple[int, int]], int]:
    if not blob:
        raise ValueError(f"{mod_name}: empty cave blob")
    if len(blob) > code_budget:
        raise ValueError(f"{mod_name}: cave blob {len(blob)} B exceeds budget {code_budget} B")
    if not desc_bytes or (len(desc_bytes) % 8) != 0:
        raise ValueError(f"{mod_name}: invalid descriptor table length {len(desc_bytes)}")
    if (len(rel_bytes) % 8) != 0:
        raise ValueError(f"{mod_name}: invalid relocation table length {len(rel_bytes)}")

    descs: dict[int, tuple[int, int]] = {}
    for off in range(0, len(desc_bytes), 8):
        cave_id, size, blob_off = struct.unpack_from("<HHI", desc_bytes, off)
        if size == 0:
            raise ValueError(f"{mod_name}: cave id={cave_id} has zero size")
        if cave_id in descs:
            raise ValueError(f"{mod_name}: duplicate cave descriptor id={cave_id}")
        if blob_off + size > len(blob):
            raise ValueError(
                f"{mod_name}: cave id={cave_id} range [{blob_off}, {blob_off + size}) exceeds blob {len(blob)}"
            )
        descs[cave_id] = (blob_off, size)

    rel_count = len(rel_bytes) // 8
    for off in range(0, len(rel_bytes), 8):
        cave_id, patch_off, next_off, kind, target_id = struct.unpack_from("<HHHBB", rel_bytes, off)
        if cave_id not in descs:
            raise ValueError(f"{mod_name}: reloc references unknown cave id={cave_id}")
        _blob_off, size = descs[cave_id]
        if kind == SR_RK_RIP32:
            width = 4
        elif kind == SR_RK_ABS64:
            width = 8
        else:
            raise ValueError(f"{mod_name}: reloc cave id={cave_id} has invalid kind={kind}")
        if patch_off + width > size:
            raise ValueError(
                f"{mod_name}: reloc cave id={cave_id} target={target_id} patch [{patch_off}, {patch_off + width}) exceeds cave size {size}"
            )
        if next_off > size:
            raise ValueError(
                f"{mod_name}: reloc cave id={cave_id} target={target_id} next_off={next_off} exceeds cave size {size}"
            )
    return descs, rel_count


_INSN_LINE_RE = re.compile(r"^\s*([0-9a-fA-F]+):\s+((?:[0-9a-fA-F]{2}\s)+)\s*(.*)$")


def check_objdump_relocs_and_disasm(
    mod_name: str,
    obj_path: Path,
    objdump_exe: str,
    blob_sec: str,
    descs: dict[int, tuple[int, int]],
) -> None:
    env = tool_temp.child_env()
    r_res = subprocess.run([objdump_exe, "-r", str(obj_path)], env=env, capture_output=True, text=True, check=False)
    if r_res.returncode != 0:
        raise RuntimeError(f"{mod_name}: llvm-objdump -r failed: {r_res.stderr.strip()}")
    for line in r_res.stdout.splitlines():
        s = line.strip()
        if not s or s.startswith("RELOCATION RECORDS FOR") or s.startswith("OFFSET"):
            continue
        if s.endswith(".o:\tfile format coff-x86-64") or "file format " in s:
            continue
        raise ValueError(f"{mod_name}: unexpected COFF relocation entry: {s}")

    for cave_id, (start, size) in sorted(descs.items(), key=lambda kv: kv[1][0]):
        d_res = subprocess.run(
            [
                objdump_exe,
                "-d",
                "--disassemble-all",
                "-j",
                blob_sec,
                f"--start-address=0x{start:x}",
                f"--stop-address=0x{start + size:x}",
                str(obj_path),
            ],
            env=env,
            capture_output=True,
            text=True,
            check=False,
        )
        if d_res.returncode != 0:
            raise RuntimeError(
                f"{mod_name}: llvm-objdump -d failed on cave id={cave_id} [{start:#x}, {start + size:#x}): "
                f"{d_res.stderr.strip()}"
            )

        insns = 0
        for line in d_res.stdout.splitlines():
            m = _INSN_LINE_RE.match(line)
            if not m:
                continue
            insns += 1
            addr = int(m.group(1), 16)
            mnemonic = m.group(3).strip().lower()
            if "<unknown>" in mnemonic or mnemonic.startswith("ud2") or mnemonic.startswith("int3"):
                raise ValueError(
                    f"{mod_name}: suspicious instruction in cave id={cave_id} at +0x{addr:x}: {line.strip()}"
                )
        if insns == 0:
            raise ValueError(f"{mod_name}: llvm-objdump produced no instructions for cave id={cave_id}")


def audit_module(spec: CaveModuleSpec, zig_exe: str, objdump_exe: str, out_dir: Path) -> str:
    asm_path = ROOT / spec.asm_rel
    if not asm_path.is_file():
        raise FileNotFoundError(f"Missing assembly source: {asm_path}")
    obj_path = out_dir / f"{spec.name}_caves.o"
    cmd = [zig_exe, "cc", "-target", "x86_64-windows-gnu", "-c"]
    for inc in spec.include_dirs:
        cmd.extend(["-I", str(ROOT / inc)])
    cmd.extend([str(asm_path), "-o", str(obj_path)])
    c_res = subprocess.run(cmd, cwd=str(ROOT), env=zig_environment(create=True),
                           capture_output=True, text=True, check=False)
    if c_res.returncode != 0:
        raise RuntimeError(f"{spec.name}: zig cc failed compiling {spec.asm_rel}: {c_res.stderr.strip()}")

    secs = parse_coff_sections(obj_path.read_bytes())
    for sec in (spec.blob_sec, spec.desc_sec, spec.rel_sec):
        if sec not in secs:
            raise ValueError(f"{spec.name}: missing COFF section {sec} (found: {sorted(secs.keys())})")

    descs, rel_cnt = validate_cave_tables(
        spec.name, secs[spec.blob_sec], secs[spec.desc_sec], secs[spec.rel_sec], spec.code_budget
    )
    check_objdump_relocs_and_disasm(spec.name, obj_path, objdump_exe, spec.blob_sec, descs)
    return (
        f"[cave_audit] {spec.name:<13} caves={len(descs):2d} relocs={rel_cnt:3d} "
        f"blob={len(secs[spec.blob_sec]):4d}/{spec.code_budget} B (COFF relocs=0, objdump ok)"
    )


def run_self_test() -> int:
    ok_blob = b"\x90" * 16
    ok_desc = struct.pack("<HHI", 1, 16, 0)
    ok_rel = struct.pack("<HHHBB", 1, 2, 6, SR_RK_RIP32, 3)
    descs, rel_cnt = validate_cave_tables("selftest", ok_blob, ok_desc, ok_rel, 64)
    assert len(descs) == 1 and rel_cnt == 1

    # Exceeds blob size
    bad_desc = struct.pack("<HHI", 1, 20, 0)
    try:
        validate_cave_tables("selftest", ok_blob, bad_desc, b"", 64)
        raise AssertionError("expected out-of-bounds cave descriptor failure")
    except ValueError:
        pass

    # Reloc out of cave bounds
    bad_rel = struct.pack("<HHHBB", 1, 14, 18, SR_RK_RIP32, 1)
    try:
        validate_cave_tables("selftest", ok_blob, ok_desc, bad_rel, 64)
        raise AssertionError("expected out-of-bounds reloc failure")
    except ValueError:
        pass

    # Invalid reloc kind
    bad_kind = struct.pack("<HHHBB", 1, 2, 6, 99, 1)
    try:
        validate_cave_tables("selftest", ok_blob, ok_desc, bad_kind, 64)
        raise AssertionError("expected invalid reloc kind failure")
    except ValueError:
        pass

    print("[check_caves self-test] PASS")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Audit SnowRunner assembly cave sections via llvm-objdump")
    ap.add_argument("--self-test", action="store_true", help="Run internal boundary-validation self-tests")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    zig_exe = str(ZIG_EXE) if ZIG_EXE.is_file() else resolve_tool("zig", ZIG_EXE)
    objdump_exe = resolve_tool("llvm-objdump", LLVM_OBJDUMP_FALLBACK)
    out_dir = ROOT / "build" / "cave_audit"
    out_dir.mkdir(parents=True, exist_ok=True)

    for spec in CAVE_MODULES:
        line = audit_module(spec, zig_exe, objdump_exe, out_dir)
        print(line)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:
        print(f"[cave_audit FAIL] {exc}", file=sys.stderr)
        sys.exit(1)
