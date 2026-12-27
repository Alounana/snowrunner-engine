#!/usr/bin/env python3
"""Auto-generate and verify BUILD_MANIFEST.md from build outputs, schemas, and sources."""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from pathlib import Path


ARTIFACTS = [
    ("build/SR_Engine.asi", "`Bin\\SR_Engine.asi`"),
    ("build/winmm.dll", "自有 version / dinput8 载荷"),
    ("build/candidates/hid.dll", "自有 HID 入口"),
    ("build/candidates/iphlpapi.dll", "自有 IPHLPAPI 入口"),
    ("build/240Hz.asi", "独立兼容版"),
    ("build/SR_Tweaks.asi", "独立兼容版"),
    ("build/SR_Coop.asi", "独立兼容版"),
]

GEN_OUTPUTS = [
    ("build/gen/hz240_cfg_gen.h", "240Hz C 配置头"),
    ("build/gen/240Hz.default.ini", "240Hz 默认 INI"),
    ("build/gen/tweaks_cfg_gen.h", "SR_Tweaks C 配置头"),
    ("build/gen/SR_Tweaks.default.ini", "SR_Tweaks 默认 INI"),
    ("build/gen/coop_cfg_gen.h", "SR_Coop C 配置头"),
    ("build/gen/SR_Coop.default.ini", "SR_Coop 默认 INI"),
]


def file_stats(path: Path) -> tuple[int, str]:
    if not path.is_file():
        raise FileNotFoundError(f"Missing required build output: {path}")
    h = hashlib.sha256()
    size = 0
    with path.open("rb") as f:
        while True:
            chunk = f.read(65536)
            if not chunk:
                break
            size += len(chunk)
            h.update(chunk)
    return size, h.hexdigest().upper()


def strip_c_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def extract_macro_str(path: Path, macro_name: str) -> str:
    text = path.read_text(encoding="utf-8")
    m = re.search(rf'^\s*#\s*define\s+{re.escape(macro_name)}\s+"([^"]+)"', text, flags=re.M)
    if not m:
        raise ValueError(f"Could not find macro {macro_name} in {path}")
    return m.group(1)


def count_enum_items(path: Path, sentinel: str) -> int:
    clean = strip_c_comments(path.read_text(encoding="utf-8"))
    for m in re.finditer(r"\benum\s*\{([^}]*)\}\s*;", clean, flags=re.S):
        body = m.group(1)
        sm = re.search(rf"\b{re.escape(sentinel)}\b", body)
        if not sm:
            continue
        before = body[: sm.start()]
        items = []
        for part in before.split(","):
            ident = part.split("=", 1)[0].strip()
            if ident:
                items.append(ident)
        return len(items)
    raise ValueError(f"Could not find enum sentinel {sentinel} in {path}")


def load_schema_counts(path: Path) -> tuple[int, int]:
    if path.is_dir():
        groups = 0
        fields = 0
        files = sorted(path.glob("*.json"))
        if not files:
            raise ValueError(f"No JSON schema slices found in {path}")
        for jf in files:
            data = json.loads(jf.read_text(encoding="utf-8"))
            groups += len(data.get("groups", []))
            fields += len(data.get("fields", []))
        return groups, fields
    if path.is_file():
        data = json.loads(path.read_text(encoding="utf-8"))
        return len(data.get("groups", [])), len(data.get("fields", []))
    raise FileNotFoundError(f"Schema path not found: {path}")


def compute_build_id(root: Path) -> str:
    """Deterministic 8-hex source/schema/build fingerprint invariant across git commits."""
    h = hashlib.sha256()
    candidates: list[Path] = []
    build_zig = root / "build.zig"
    if build_zig.is_file():
        candidates.append(build_zig)
    src_dir = root / "src"
    if src_dir.is_dir():
        for p in src_dir.rglob("*"):
            if p == src_dir / "cargo3x3_safe.c" or src_dir / "cargo" in p.parents:
                continue
            if p.is_file() and p.suffix in {".c", ".h", ".S", ".def"}:
                candidates.append(p)
    schema_dir = root / "schema"
    if schema_dir.is_dir():
        for p in schema_dir.rglob("*.json"):
            if p.is_file():
                candidates.append(p)
    for name in ("export_config_ui.py", "config_ui_rules.py", "config_ui/catalog/rules.txt",
                 "config_ui/catalog/choices.txt"):
        path = root / "tools" / name
        if path.is_file():
            candidates.append(path)
    for p in sorted(candidates, key=lambda x: x.relative_to(root).as_posix()):
        rel = p.relative_to(root).as_posix().encode("utf-8")
        raw = p.read_bytes().replace(b"\r\n", b"\n")
        h.update(rel)
        h.update(b"\x00")
        h.update(raw)
        h.update(b"\x00")
    return h.hexdigest()[:8].upper()


def build_manifest(root: Path) -> str:
    build_id = compute_build_id(root)
    artifact_rows = []
    for rel, deploy_target in ARTIFACTS:
        size, digest = file_stats(root / rel)
        artifact_rows.append((f"`{rel}`", f"{size:,} B", f"`{digest}`", deploy_target))

    gen_rows = []
    for rel, desc in GEN_OUTPUTS:
        size, digest = file_stats(root / rel)
        gen_rows.append((f"`{rel}`", desc, f"{size:,} B", f"`{digest}`"))

    engine_ver = extract_macro_str(root / "src/engine/sr_engine.h", "SR_ENGINE_VER")
    hz_ver = extract_macro_str(root / "src/240hz.c", "PLUGIN_VER")
    twk_ver = extract_macro_str(root / "src/tweaks/tweaks_internal.h", "PLUGIN_VER")
    coop_ver = extract_macro_str(root / "src/coop/coop_internal.h", "PLUGIN_VER")

    hz_groups, hz_fields = load_schema_counts(root / "schema/hz240.cfg.json")
    twk_schema = root / "schema/tweaks" if (root / "schema/tweaks").is_dir() else root / "schema/tweaks.cfg.json"
    twk_groups, twk_fields = load_schema_counts(twk_schema)
    coop_groups, coop_fields = load_schema_counts(root / "schema/coop.cfg.json")

    hz_sites = count_enum_items(root / "src/hz240/layout.h", "S_COUNT")
    twk_sites = count_enum_items(root / "src/tweaks/tweaks_internal.h", "S_COUNT")
    coop_sites = count_enum_items(root / "src/coop/coop_internal.h", "S_COUNT")
    coop_probes = count_enum_items(root / "src/coop/coop_internal.h", "DP_COUNT")
    total_sites = hz_sites + twk_sites + coop_sites

    lines = [
        "<!-- AUTO-GENERATED by tools/gen_manifest.py — DO NOT EDIT MANUALLY -->",
        "",
        "# SnowRunner 插件工程 · 构建产物与模块清单 (`BUILD_MANIFEST.md`)",
        "",
        "> 本文件由 `tools/gen_manifest.py` 自动提取构建产物、Schema 与源码站点统计生成，**严禁手工修改**。",
        f"> 构建指纹：`SR_BUILD_ID = {build_id}` · 站点总计：**{total_sites} 修复站 + {coop_probes} 只读探针**",
        "> 更新命令：`python tools/gen_manifest.py` · 校验命令：`python tools/gen_manifest.py --check`",
        "",
        f"## 1. 编译产物清单（{len(ARTIFACTS)} 产物）",
        "",
        "| 产物路径 | 大小 | SHA-256 | 部署位置 |",
        "|---|---:|---|---|",
    ]
    for path_col, size_col, hash_col, target_col in artifact_rows:
        lines.append(f"| {path_col} | {size_col} | {hash_col} | {target_col} |")

    lines.extend(
        [
            "",
            "## 2. 模块、Schema 与站点统计",
            "",
            "| 模块 | 版本 | Schema 组数 / 字段数 | 修复站 / 探针数 | 说明 |",
            "|---|---|---|---|---|",
            f"| `SR_Engine` | `{engine_ver}` | — | — | 统一微内核（集成 `240Hz` + `SR_Tweaks` + `SR_Coop`） |",
            f"| `240Hz` | `{hz_ver}` | {hz_groups} 组 / {hz_fields} 字段 | {hz_sites} 站点 | 物理步频与核心修复（16 KB 三区 W^X） |",
            f"| `SR_Tweaks` | `{twk_ver}` | {twk_groups} 组 / {twk_fields} 字段 | {twk_sites} 站点 | 玩法/传动/悬挂/接触扩展（20 KB 三区 W^X） |",
            f"| `SR_Coop` | `{coop_ver}` | {coop_groups} 组 / {coop_fields} 字段 | {coop_sites} 修复站 + {coop_probes} 只读探针 | 联机网码与远端同步（16 KB 三区 W^X） |",
            "",
            "## 3. 配置代码生成物清单（`build/gen/`）",
            "",
            "| 生成路径 | 用途 | 大小 | SHA-256 |",
            "|---|---|---:|---|",
        ]
    )
    for path_col, desc_col, size_col, hash_col in gen_rows:
        lines.append(f"| {path_col} | {desc_col} | {size_col} | {hash_col} |")

    lines.extend(
        [
            "",
            "---",
            "",
            r"如需在修改构建产物或 Schema 后刷新本清单，请运行：`python tools/gen_manifest.py`（或运行门禁 `.\tools\check.ps1 -UpdateManifest`）。",
            "",
        ]
    )
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate or verify BUILD_MANIFEST.md")
    parser.add_argument(
        "--out",
        default=None,
        help="Output markdown path (default: <repo_root>/BUILD_MANIFEST.md)",
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Verify existing manifest matches freshly generated content",
    )
    parser.add_argument(
        "--print-build-id",
        action="store_true",
        help="Print deterministic 8-hex SR_BUILD_ID for current src/schema/build.zig and exit",
    )
    args = parser.parse_args()

    root = Path(__file__).resolve().parent.parent
    if args.print_build_id:
        print(compute_build_id(root))
        return 0
    out_path = Path(args.out) if args.out else (root / "BUILD_MANIFEST.md")

    try:
        rendered = build_manifest(root)
    except Exception as exc:
        print(f"[gen_manifest] ERROR: {exc}", file=sys.stderr)
        return 1

    if args.check:
        if not out_path.is_file():
            print(f"[gen_manifest] FAIL: missing manifest {out_path}", file=sys.stderr)
            return 1
        existing = out_path.read_text(encoding="utf-8")
        if existing != rendered:
            print(
                f"[gen_manifest] FAIL: {out_path} is out of date. Run: python tools/gen_manifest.py",
                file=sys.stderr,
            )
            return 1
        print(f"[gen_manifest] PASS: {out_path.name} matches current build artifacts and schemas.")
        return 0

    with out_path.open("w", encoding="utf-8", newline="\n") as f:
        f.write(rendered)
    print(f"[gen_manifest] Wrote {out_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
