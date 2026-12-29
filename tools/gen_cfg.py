#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
gen_cfg.py — Single-source-of-truth config schema generator for SnowRunner plugins.

Generates:
  1. C11 header (`--out`):
     - Feature group enum + g_group_ini[]
     - <StructName> config struct, *_defaults, runtime instance, and g_* compatibility macros
     - Data-driven parser table (<prefix>_parse_ini / <prefix>_apply_key)
     - Cross-field constraint claming (<prefix>_cfg_apply_constraints)
     - UTF-8 BOM + CRLF g_default_ini[]
     - <TopoName> topology struct + <prefix>_capture_topology / <prefix>_topology_equal
     - <prefix>_cfg_log_dump(emit_fn) grouped startup logging
  2. Standalone default INI (`--ini-out`, optional, exact bytes matching g_default_ini[])
  3. Built-in `--self-test` validating duplicate/range/reference rejection
"""
import argparse
import datetime
import json
import math
import os
import re
import sys
from pathlib import Path

if __package__:
    from . import tool_temp
else:
    import tool_temp

ALLOWED_FIELD_KINDS = {
    "bool": "SR_CFG_BOOL",
    "int": "SR_CFG_INT",
    "int_lt": "SR_CFG_INT_LT",
    "int_zero_or": "SR_CFG_INT_ZERO_OR",
    "hz": "SR_CFG_HZ",
    "coop_hz": "SR_CFG_COOP_HZ",
    "float": "SR_CFG_FLOAT",
    "float_zero_or": "SR_CFG_FLOAT_ZERO_OR",
}

HZ_ALLOWED = (60, 120, 180, 240, 300, 360)


class SchemaError(ValueError):
    pass


def c_str_literal(s: str) -> str:
    out = ['"']
    for ch in s:
        o = ord(ch)
        if ch == '"':
            out.append('\\"')
        elif ch == '\\':
            out.append("\\\\")
        elif ch == '\r':
            out.append("\\r")
        elif ch == '\n':
            out.append("\\n")
        elif ch == '\t':
            out.append("\\t")
        elif o < 0x20 or o == 0x7F:
            out.append(f"\\{o:03o}")
        else:
            out.append(ch)
    out.append('"')
    return "".join(out)


def fmt_c_float(val: float) -> str:
    if not math.isfinite(val):
        raise SchemaError(f"Non-finite float value: {val}")
    if float(val).is_integer():
        return f"{val:.1f}f"
    s = repr(float(val))
    if "e" not in s and "." not in s:
        s += ".0"
    return s + "f"


def fmt_ini_val(field: dict) -> str:
    if "ini_default" in field:
        return str(field["ini_default"])
    v = field["default"]
    if field["type"] == "int":
        return str(int(round(v)))
    decimals = field.get("decimals", 2)
    return f"{float(v):.{decimals}f}"


def constraint_code(rule, fields):
    """Generate the same C comparison and assignment as the original parser."""
    src = fields[rule["source"]]["macro"]
    dst = fields[rule["target"]]["macro"]
    if not rule["gap"]:
        return f"if ({src} > {dst}) {dst} = {src};"
    low = f"{src} + {rule['gap']}f"
    value = low
    if "cap" in rule:
        cap = f"{float(rule['cap'])}f"
        value = f"({low} <= {cap}) ? ({low}) : {cap}"
    return f"if ({dst} < {low}) {dst} = {value};"


def validate_schema(schema: dict) -> dict:
    for req in ("module", "prefix", "struct_name", "topo_name", "section", "groups", "fields", "ini_items"):
        if req not in schema:
            raise SchemaError(f"Missing required schema key: {req}")

    groups = schema["groups"]
    fields = schema["fields"]

    if not groups:
        raise SchemaError("groups cannot be empty")

    group_enums = set()
    group_inis = set()
    group_by_enum = {}
    for g in groups:
        ge = g["enum"]
        gi = g["ini"]
        gd = g.get("default", 1)
        if ge in group_enums:
            raise SchemaError(f"Duplicate group enum: {ge}")
        if gi in group_inis:
            raise SchemaError(f"Duplicate group ini name: {gi}")
        if gd not in (0, 1):
            raise SchemaError(f"Invalid group default for {ge}: {gd}")
        group_enums.add(ge)
        group_inis.add(gi)
        group_by_enum[ge] = g

    field_keys = set(group_inis)
    field_names = set()
    field_macros = set()
    field_by_key = {}
    field_by_name = {}
    follow_targets = set()

    for f in fields:
        for kreq in ("key", "field", "macro", "type", "kind", "default"):
            if kreq not in f:
                raise SchemaError(f"Field missing '{kreq}': {f}")
        key = f["key"]
        name = f["field"]
        macro = f["macro"]
        ftype = f["type"]
        kind = f["kind"]
        dval = f["default"]

        if "retired" in f or not isinstance(f.get("restart_only", False), bool):
            raise SchemaError(f"Invalid release field metadata: {key}")
        if ftype not in ("int", "float"):
            raise SchemaError(f"Unsupported field type '{ftype}' for {key}")
        if kind not in ALLOWED_FIELD_KINDS:
            raise SchemaError(f"Unsupported field kind '{kind}' for {key}")
        if key in field_keys:
            raise SchemaError(f"Duplicate INI key '{key}'")
        if name in field_names or name == "on":
            raise SchemaError(f"Duplicate struct member '{name}'")
        if macro in field_macros or macro == "g_on":
            raise SchemaError(f"Duplicate compatibility macro '{macro}'")

        lo = float(f.get("min", 0.0))
        hi = float(f.get("max", 1.0))
        if kind in ("int_zero_or", "float_zero_or"):
            if not (float(dval) == 0.0 or (lo <= float(dval) <= hi)):
                raise SchemaError(f"Default {dval} out of {kind} range [0 | {lo}..{hi}] for {key}")
        elif kind == "hz":
            if schema.get("frequencies") != list(HZ_ALLOWED) or dval not in HZ_ALLOWED:
                raise SchemaError(f"Default {dval} not in {sorted(HZ_ALLOWED)} for {key}")
        elif kind == "coop_hz":
            if schema.get("rate_floor") != 20 or not (dval == 0 or (20 <= dval <= hi)):
                raise SchemaError(f"Default {dval} out of coop_hz range [0 | 20..{hi}] for {key}")
        elif kind == "int_lt":
            if not (lo <= float(dval) < hi):
                raise SchemaError(f"Default {dval} out of int_lt range [{lo}..{hi}) for {key}")
        elif kind == "bool":
            if int(dval) not in (0, 1):
                raise SchemaError(f"Invalid bool default {dval} for {key}")
        else:
            if not (lo <= float(dval) <= hi):
                raise SchemaError(f"Default {dval} out of range [{lo}..{hi}] for {key}")

        field_keys.add(key)
        field_names.add(name)
        field_macros.add(macro)
        field_by_key[key] = f
        field_by_name[name] = f

    for f in fields:
        if "follow" in f and f["follow"]:
            tgt = f["follow"]["field"]
            if tgt not in field_by_name:
                raise SchemaError(f"Follow target '{tgt}' on '{f['key']}' does not exist")
            if field_by_name[tgt]["type"] != "float":
                raise SchemaError(f"Follow target '{tgt}' must be float")
            follow_targets.add(tgt)

    if schema.get("aliases"):
        raise SchemaError("INI aliases are no longer supported")
    seen_ini_keys = set()
    seen_ini_groups = set()
    for item in schema["ini_items"]:
        ik = item["kind"]
        if ik == "comment":
            pass
        elif ik == "field":
            k = item["key"]
            if k not in field_by_key:
                raise SchemaError(f"ini_items references unknown field key '{k}'")
            if k in seen_ini_keys:
                raise SchemaError(f"ini_items emits field '{k}' twice")
            seen_ini_keys.add(k)
        elif ik == "group":
            ge = item["enum"]
            if ge not in group_by_enum:
                raise SchemaError(f"ini_items references unknown group '{ge}'")
            if ge in seen_ini_groups:
                raise SchemaError(f"ini_items emits group '{ge}' twice")
            seen_ini_groups.add(ge)
        else:
            raise SchemaError(f"Unknown ini_items kind '{ik}'")

    for kind in ("constraints", "runtime_constraints"):
        for rule in schema.get(kind, []):
            if (rule["source"] == rule["target"] or rule["gap"] < 0 or
                    any(field_by_key.get(rule[k], {}).get("kind") != "float" for k in ("source", "target"))):
                raise SchemaError(f"Invalid {kind}: {rule}")
    missing_g = group_enums - seen_ini_groups
    if missing_g:
        raise SchemaError(f"Groups omitted from ini_items: {sorted(missing_g)}")

    return {
        "group_by_enum": group_by_enum,
        "field_by_key": field_by_key,
        "field_by_name": field_by_name,
        "follow_targets": sorted(follow_targets),
    }


def build_ini_lines(schema: dict, meta: dict) -> list[str]:
    lines = []
    lines.extend(schema.get("ini_header", []))
    lines.append(f"[{schema['section']}]")
    for item in schema["ini_items"]:
        ik = item["kind"]
        if ik == "comment":
            lines.extend(item.get("lines", []))
        elif ik == "field":
            f = meta["field_by_key"][item["key"]]
            lines.append(f"{f['key']}={fmt_ini_val(f)}")
        elif ik == "group":
            g = meta["group_by_enum"][item["enum"]]
            lines.append(f"{g['ini']}={g.get('default', 1)}")
    return lines


def load_en_ini_metadata(repo_root: Path | None = None) -> dict:
    root = repo_root or Path(__file__).resolve().parent.parent
    headers_path = root / "schema" / "i18n" / "en_headers.json"
    rules_path = root / "tools" / "config_ui" / "catalog" / "en" / "rules.txt"
    headers = json.loads(headers_path.read_text(encoding="utf-8-sig")) if headers_path.is_file() else {}
    rules: dict[str, dict[str, str]] = {}
    if rules_path.is_file():
        sec = None
        for raw in rules_path.read_text(encoding="utf-8-sig").splitlines():
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            if line.startswith("[") and line.endswith("]"):
                sec = line[1:-1]
                rules.setdefault(sec, {})
                continue
            if sec is None or " | " not in line:
                raise SchemaError(f"Invalid en/rules.txt row: {line}")
            k, effect = line.split(" | ", 1)
            k = k.strip()
            if k in rules[sec]:
                raise SchemaError(f"Duplicate en/rules.txt entry: {sec}/{k}")
            rules[sec][k] = effect.strip()
    return {"headers": headers, "rules": rules}


def _fmt_num_compact(val: float) -> str:
    if float(val).is_integer():
        return str(int(round(val)))
    return f"{float(val):g}"


def _en_field_meta_tag(f: dict | None, default_str: str) -> str:
    if f is None or f["kind"] == "bool":
        return f"[0=Off, 1=On | Default: {default_str}]"
    kind = f["kind"]
    restart = " | Restart Game" if f.get("restart_only") else ""
    if kind == "hz":
        return f"[60/120/180/240/300/360 Hz | Default: {default_str}{restart}]"
    lo = _fmt_num_compact(f.get("min", 0.0))
    hi = _fmt_num_compact(f.get("max", 1.0))
    if kind in ("int_zero_or", "float_zero_or"):
        rng = f"0 or {lo}..{hi}"
    elif kind == "int_lt":
        rng = f"{lo}..{hi} (excl. max)"
    elif kind == "coop_hz":
        rng = f"0 or 20..{hi} Hz"
    else:
        rng = f"{lo}..{hi}"
    return f"[Range: {rng} | Default: {default_str}{restart}]"


def build_ini_lines_en(schema: dict, meta: dict, en_meta: dict | None = None) -> list[str]:
    en_meta = en_meta if en_meta is not None else load_en_ini_metadata()
    section = schema["section"]
    sec_hdr = en_meta["headers"].get(section)
    sec_rules = en_meta["rules"].get(section)
    if sec_hdr is None or sec_rules is None:
        return build_ini_lines(schema, meta)

    lines: list[str] = []
    lines.extend(sec_hdr.get("header", []))
    lines.append(f"[{section}]")
    sec_banners = sec_hdr.get("sections", {})

    for item in schema["ini_items"]:
        ik = item["kind"]
        if ik == "comment":
            continue
        if ik == "field":
            f = meta["field_by_key"][item["key"]]
            key = f["key"]
            val_str = fmt_ini_val(f)
            f_obj = f
        else:
            g = meta["group_by_enum"][item["enum"]]
            key = g["ini"]
            val_str = str(g.get("default", 1))
            f_obj = None

        if key in sec_banners:
            lines.append("")
            lines.append("; ----------------------------------------------------------------------------")
            lines.append(f"; [{sec_banners[key]}]")
            lines.append("; ----------------------------------------------------------------------------")

        effect = sec_rules.get(key)
        if not effect:
            raise SchemaError(f"Missing English INI description for {section}/{key} in catalog/en/rules.txt")
        lines.append(f"; {effect}")
        lines.append(f";   {_en_field_meta_tag(f_obj, val_str)}")
        lines.append(f"{key}={val_str}")
    return lines


def build_default_ini_bytes(schema: dict, lang: str = "zh", repo_root: Path | None = None) -> bytes:
    meta = validate_schema(schema)
    if lang == "en":
        en_meta = load_en_ini_metadata(repo_root)
        lines = build_ini_lines_en(schema, meta, en_meta)
    else:
        lines = build_ini_lines(schema, meta)
    return b"\xEF\xBB\xBF" + ("\r\n".join(lines) + "\r\n").encode("utf-8")


def load_page_disable_map(schema: dict, meta: dict, pages_path: Path | None) -> tuple[int, dict[int, list[str]]]:
    """Build per-page (0..7 -> [101..108]) C reset statements from pages.txt."""
    section = schema["section"]
    mod_bit_idx = {"240Hz": 0, "SR_Tweaks": 1, "SR_Coop": 2}.get(section, -1)
    if mod_bit_idx < 0 or pages_path is None or not pages_path.is_file():
        return mod_bit_idx, {}

    group_by_ini = {g["ini"]: g["enum"] for g in schema["groups"]}
    field_by_key = meta["field_by_key"]
    by_page: dict[int, list[str]] = {}
    cur_sec = None
    for raw in pages_path.read_text(encoding="utf-8-sig").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("[") and line.endswith("]"):
            cur_sec = line[1:-1]
            continue
        if cur_sec != section:
            continue
        parts = line.split()
        page = int(parts[0])
        if page < 0 or page > 7:
            continue
        key = parts[1]
        children = parts[4:]
        stmts = by_page.setdefault(page, [])
        if key in group_by_ini:
            stmts.append(f"g_on[{group_by_ini[key]}] = 0;")
        elif key in field_by_key and field_by_key[key]["kind"] == "bool":
            stmts.append(f"{field_by_key[key]['macro']} = 0;")
        else:
            raise SchemaError(f"Unmapped disable-mask card key '{key}' in [{section}] page {page}")
        for child in children:
            cf = field_by_key.get(child)
            if not cf:
                continue
            if cf["kind"] == "bool":
                stmts.append(f"{cf['macro']} = 0;")
            elif child == "FrameTorsionDamping":
                stmts.append(f"{cf['macro']} = 0.0f;")
    return mod_bit_idx, by_page


def generate_header(schema: dict, pages_path: Path | None = None) -> tuple[str, bytes]:
    meta = validate_schema(schema)
    prefix = schema["prefix"]
    struct_name = schema["struct_name"]
    topo_name = schema["topo_name"]
    guard = schema.get("include_guard", f"{schema['module'].upper()}_CFG_GEN_H")
    groups = schema["groups"]
    fields = schema["fields"]
    follow_targets = meta["follow_targets"]
    cfg_var = f"g_{prefix}_cfg"
    def_var = f"g_{prefix}_cfg_defaults"
    grp_ini_var = f"g_{prefix}_group_ini"
    def_ini_var = f"g_{prefix}_default_ini"
    def_ini_en_var = f"g_{prefix}_default_ini_en"
    strip_c = 1 if schema.get("ini_strip_inline_comment", False) else 0

    ini_lines = build_ini_lines(schema, meta)
    ini_bytes = b"\xEF\xBB\xBF" + ("\r\n".join(ini_lines) + "\r\n").encode("utf-8")
    ini_c_len = len(ini_bytes) + 1

    ini_en_lines = build_ini_lines_en(schema, meta)
    ini_en_bytes = b"\xEF\xBB\xBF" + ("\r\n".join(ini_en_lines) + "\r\n").encode("utf-8")
    ini_en_c_len = len(ini_en_bytes) + 1

    out = []
    w = out.append

    def emit_parser_and_storage(storage_qual: str, fn_qual: str, emit_ini_size: bool) -> None:
        w(f"{storage_qual}const char *const {grp_ini_var}[G_COUNT] = {{")
        for i in range(0, len(groups), 4):
            chunk = ", ".join(c_str_literal(g["ini"]) for g in groups[i:i + 4])
            comma = "," if i + 4 < len(groups) else ""
            w(f"    {chunk}{comma}")
        w("};")
        w("")
        w(f"{storage_qual}const {struct_name} {def_var} = {{")
        on_vals = ", ".join(str(g.get("default", 1)) for g in groups)
        w(f"    .on = {{ {on_vals} }},")
        for idx, f in enumerate(fields):
            val_str = str(int(round(f["default"]))) if f["type"] == "int" else fmt_c_float(f["default"])
            has_more = (idx + 1 < len(fields)) or bool(follow_targets)
            comma = "," if has_more else ""
            w(f"    .{f['field']} = {val_str}{comma}")
        for idx, ft in enumerate(follow_targets):
            comma = "," if idx + 1 < len(follow_targets) else ""
            w(f"    .{ft}_set = 0{comma}")
        w("};")
        w("")
        w(f"{storage_qual}{struct_name} {cfg_var} = {{")
        w(f"    .on = {{ {on_vals} }},")
        for idx, f in enumerate(fields):
            val_str = str(int(round(f["default"]))) if f["type"] == "int" else fmt_c_float(f["default"])
            has_more = (idx + 1 < len(fields)) or bool(follow_targets)
            comma = "," if has_more else ""
            w(f"    .{f['field']} = {val_str}{comma}")
        for idx, ft in enumerate(follow_targets):
            comma = "," if idx + 1 < len(follow_targets) else ""
            w(f"    .{ft}_set = 0{comma}")
        w("};")
        w("")
        w(f"static const SrCfgField g_{prefix}_cfg_table[] = {{")
        total_rows = len(fields)
        row_i = 0
        for f in fields:
            row_i += 1
            kind_c = ALLOWED_FIELD_KINDS[f["kind"]]
            lo = fmt_c_float(f.get("min", 0.0))
            hi = fmt_c_float(f.get("max", 1.0))
            set_off = f"offsetof({struct_name}, {f['field']}_set)" if f["field"] in follow_targets else "SR_CFG_NO_OFF"
            flw = f.get("follow")
            if flw:
                flw_off = f"offsetof({struct_name}, {flw['field']})"
                flw_set = f"offsetof({struct_name}, {flw['field']}_set)"
                flw_flr = fmt_c_float(flw.get("floor", 0.0))
            else:
                flw_off = "SR_CFG_NO_OFF"
                flw_set = "SR_CFG_NO_OFF"
                flw_flr = "0.0f"
            comma = "," if row_i < total_rows else ""
            w(f"    {{ {c_str_literal(f['key'])}, {kind_c}, offsetof({struct_name}, {f['field']}), "
              f"{lo}, {hi}, {set_off}, {flw_off}, {flw_set}, {flw_flr} }}{comma}")
        w("};")
        w("")
        w(f"typedef struct {{ {struct_name} *cfg; int valid, invalid_enabled, hot; }} {prefix}_parse_ctx;")
        w(f"static void {prefix}_apply_key(const char *k, unsigned int kn, const char *v, unsigned int vn, void *arg)")
        w("{")
        w(f"    {prefix}_parse_ctx *ctx = ({prefix}_parse_ctx *)arg;")
        w("    int b = ctx->hot ? sr_ini_bool_token(v, vn) : parse_bool(v, vn);")
        w("    unsigned char *base = (unsigned char *)ctx->cfg;")
        w("    unsigned int ci;")
        w("    int g;")
        w("")
        w(f"    for (ci = 0u; ci < (unsigned int)(sizeof(g_{prefix}_cfg_table) / sizeof(g_{prefix}_cfg_table[0])); ci++) {{")
        w(f"        const SrCfgField *e = &g_{prefix}_cfg_table[ci];")
        w("        float f;")
        w("        if (!key_is(k, kn, e->key)) continue;")
        w("        if (e->kind == SR_CFG_BOOL) {")
        w("            if (b < 0) {")
        w('                if (key_is(k, kn, "Enabled")) ctx->invalid_enabled = 1;')
        w("                return;")
        w("            }")
        w("            *(int *)(base + e->off) = b;")
        w("        } else if ((!ctx->hot || sr_ini_decimal_token(v, vn)) && parse_float(v, vn, &f) && isfinite(f)) {")
        w("            if (e->kind == SR_CFG_HZ) {")
        w("                if (f < e->lo || f > e->hi) return;")
        w("                int hz = (int)(f + 0.5f);")
        w("                if (" + " || ".join(f"hz == {v}" for v in schema.get("frequencies", HZ_ALLOWED)) + ")")
        w("                    *(int *)(base + e->off) = hz;")
        w("                else return;")
        w("            } else if (e->kind == SR_CFG_COOP_HZ) {")
        w("                if (f >= e->lo && f <= e->hi) {")
        w("                    int iv = (int)(f + 0.5f);")
        w("                    if (iv == 0) *(int *)(base + e->off) = 0;")
        w("                    else {")
        floor = schema.get("rate_floor", 20)
        w(f"                        if (iv < {floor}) iv = {floor};")
        w("                        if (iv > (int)e->hi) iv = (int)e->hi;")
        w("                        *(int *)(base + e->off) = iv;")
        w("                    }")
        w("                } else return;")
        w("            } else if (e->kind == SR_CFG_INT_ZERO_OR) {")
        w("                if (f != 0.0f && (f < e->lo || f > e->hi)) return;")
        w("                int n = (int)(f + 0.5f);")
        w("                if (n == 0 || (f >= e->lo && f <= e->hi && n >= (int)e->lo && n <= (int)e->hi))")
        w("                    *(int *)(base + e->off) = n;")
        w("                else return;")
        w("            } else if (e->kind == SR_CFG_INT) {")
        w("                if (f >= e->lo && f <= e->hi)")
        w("                    *(int *)(base + e->off) = (int)(f + 0.5f);")
        w("                else return;")
        w("            } else if (e->kind == SR_CFG_INT_LT) {")
        w("                if (f >= e->lo && f < e->hi)")
        w("                    *(int *)(base + e->off) = (int)(f + 0.5f);")
        w("                else return;")
        w("            } else if (e->kind == SR_CFG_FLOAT_ZERO_OR) {")
        w("                if (f == 0.0f || (f >= e->lo && f <= e->hi))")
        w("                    *(float *)(base + e->off) = f;")
        w("                else return;")
        w("            } else { /* SR_CFG_FLOAT */")
        w("                if (f >= e->lo && f <= e->hi) {")
        w("                    *(float *)(base + e->off) = f;")
        w("                    if (e->set_off != SR_CFG_NO_OFF) *(int *)(base + e->set_off) = 1;")
        w("                    if (e->follow_off != SR_CFG_NO_OFF &&")
        w("                        (e->follow_set_off == SR_CFG_NO_OFF || !*(const int *)(base + e->follow_set_off))) {")
        w("                        *(float *)(base + e->follow_off) = (f < e->follow_floor) ? e->follow_floor : f;")
        w("                    }")
        w("                } else return;")
        w("            }")
        w("        } else return;")
        w("        ctx->valid = 1;")
        w("        return;")
        w("    }")
        w("")
        w("    for (g = 0; g < G_COUNT; g++) {")
        w(f"        if (key_is(k, kn, {grp_ini_var}[g])) {{")
        w("            if (b >= 0) { ctx->cfg->on[g] = b; ctx->valid = 1; }")
        w("            return;")
        w("        }")
        w("    }")
        w("}")
        w("")
        w(f"{fn_qual}void {prefix}_parse_ini(const char *buf, DWORD n)")
        w("{")
        w(f"    {prefix}_parse_ctx ctx = {{ &{cfg_var}, 0, 0, 0 }};")
        w(f"    sr_parse_ini_ctx(buf, n, {strip_c}, {prefix}_apply_key, &ctx);")
        w("}")
        w("")
        w(f"{fn_qual}int {prefix}_parse_hot_ini(const char *buf, DWORD n)")
        w("{")
        w(f"    {struct_name} candidate = {def_var};")
        w(f"    {prefix}_parse_ctx ctx = {{ &candidate, 0, 0, 1 }};")
        w(f"    sr_parse_ini_ctx(buf, n, 1, {prefix}_apply_key, &ctx);")
        w("    if (!ctx.valid || ctx.invalid_enabled) return 0;")
        for field in fields:
            if field.get("restart_only"):
                name = field["field"]
                w(f"    candidate.{name} = {cfg_var}.{name};")
        w(f"    {cfg_var} = candidate;")
        w("    return 1;")
        w("}")
        w("")
        arr_dim = str(ini_c_len) if emit_ini_size else ""
        w(f"{storage_qual}const char {def_ini_var}[{arr_dim}] =")
        w('    "\\xEF\\xBB\\xBF"')
        for idx, line in enumerate(ini_lines):
            lit = c_str_literal(line + "\r\n")
            if idx + 1 == len(ini_lines):
                w(f"    {lit};")
            else:
                w(f"    {lit}")
        w("")
        arr_en_dim = str(ini_en_c_len) if emit_ini_size else ""
        w(f"{storage_qual}const char {def_ini_en_var}[{arr_en_dim}] =")
        w('    "\\xEF\\xBB\\xBF"')
        for idx, line in enumerate(ini_en_lines):
            lit = c_str_literal(line + "\r\n")
            if idx + 1 == len(ini_en_lines):
                w(f"    {lit};")
            else:
                w(f"    {lit}")
        w("")

    w(f"#ifndef {guard}")
    w(f"#define {guard}")
    w("")
    w("/* AUTO-GENERATED by tools/gen_cfg.py from schema — DO NOT EDIT BY HAND */")
    w("")

    # 1. Feature groups enum
    w("/* ------------------------------------------------------------------ */")
    w("/* feature groups                                                      */")
    w("/* ------------------------------------------------------------------ */")
    enum_items = [g["enum"] for g in groups] + ["G_COUNT"]
    w("enum {")
    for i in range(0, len(enum_items), 6):
        chunk = ", ".join(enum_items[i:i + 6])
        comma = "," if i + 6 < len(enum_items) else ""
        w(f"    {chunk}{comma}")
    w("};")
    w("")

    # 2. Config struct + SrCfgField descriptor types
    w("/* ------------------------------------------------------------------ */")
    w("/* schema config struct & parser metadata                              */")
    w("/* ------------------------------------------------------------------ */")
    w("typedef struct {")
    w("    int on[G_COUNT];")
    for f in fields:
        ctype = "int" if f["type"] == "int" else "float"
        w(f"    {ctype} {f['field']};")
    for ft in follow_targets:
        w(f"    int {ft}_set;")
    w(f"}} {struct_name};")
    w("")
    w("typedef enum {")
    w("    SR_CFG_BOOL = 0,")
    w("    SR_CFG_INT,")
    w("    SR_CFG_INT_LT,")
    w("    SR_CFG_INT_ZERO_OR,")
    w("    SR_CFG_HZ,")
    w("    SR_CFG_COOP_HZ,")
    w("    SR_CFG_FLOAT,")
    w("    SR_CFG_FLOAT_ZERO_OR,")
    w("} SrCfgKind;")
    w("")
    w("typedef struct {")
    w("    const char *key;")
    w("    SrCfgKind   kind;")
    w("    size_t      off;")
    w("    float       lo;")
    w("    float       hi;")
    w("    size_t      set_off;")
    w("    size_t      follow_off;")
    w("    size_t      follow_set_off;")
    w("    float       follow_floor;")
    w("} SrCfgField;")
    w("")
    w("#define SR_CFG_NO_OFF ((size_t)-1)")
    w("")

    # 3. Single-TU static storage OR multi-TU extern / SR_CFG_IMPL storage
    log_groups = schema.get("log_groups", [])
    w("#if !defined(SR_CFG_EXTERN)")
    emit_parser_and_storage("static ", "static inline ", False)
    w("#else")
    w(f"extern const char *const {grp_ini_var}[G_COUNT];")
    w(f"extern const {struct_name} {def_var};")
    w(f"extern {struct_name} {cfg_var};")
    w(f"extern const char {def_ini_var}[{ini_c_len}];")
    w(f"extern const char {def_ini_en_var}[{ini_en_c_len}];")
    w(f"void {prefix}_parse_ini(const char *buf, DWORD n);")
    w(f"int {prefix}_parse_hot_ini(const char *buf, DWORD n);")
    if log_groups:
        w(f"void {prefix}_cfg_log_dump(void (*emit_line)(const char *, unsigned int));")
    w("#ifdef SR_CFG_IMPL")
    emit_parser_and_storage("", "", True)
    w("#endif /* SR_CFG_IMPL */")
    w("#endif /* SR_CFG_EXTERN */")
    w("")

    # 4. Reset helper
    w(f"static inline void {prefix}_cfg_reset_defaults(void)")
    w("{")
    w(f"    {cfg_var} = {def_var};")
    for stmt in schema.get("extra_reset_stmts", []):
        w(f"    {stmt}")
    w("}")
    w("")
    w(f"static inline void {prefix}_cfg_reset_hot_defaults(void)")
    w("{")
    w(f"    {struct_name} candidate = {def_var};")
    for field in fields:
        if field.get("restart_only"):
            name = field["field"]
            w(f"    candidate.{name} = {cfg_var}.{name};")
    w(f"    {cfg_var} = candidate;")
    w("}")
    w("")

    # 5. Backwards-compatible macros
    w("/* ------------------------------------------------------------------ */")
    w("/* backwards-compatible g_* aliases                                    */")
    w("/* ------------------------------------------------------------------ */")
    w(f"#define g_on ({cfg_var}.on)")
    w(f"#define g_group_ini {grp_ini_var}")
    w(f"#define g_default_ini {def_ini_var}")
    w(f"#define g_default_ini_en {def_ini_en_var}")
    for f in fields:
        w(f"#define {f['macro']} ({cfg_var}.{f['field']})")
    for ft in follow_targets:
        w(f"#define g_{ft}_set ({cfg_var}.{ft}_set)")
    w("")

    # 6. Constraints & Topology
    w(f"static inline void {prefix}_cfg_apply_constraints(void)")
    w("{")
    for cstmt in schema.get("constraints", []):
        w("    " + constraint_code(cstmt, meta["field_by_key"]))
    w("}")
    w("")

    if pages_path is None:
        default_pages = Path(__file__).resolve().parent / "config_ui" / "catalog" / "pages.txt"
        pages_path = default_pages if default_pages.is_file() else None
    mod_bit_idx, page_disable_map = load_page_disable_map(schema, meta, pages_path)
    w(f"static inline void {prefix}_cfg_apply_disable_mask(unsigned int mask)")
    w("{")
    if mod_bit_idx < 0 or not page_disable_map:
        w("    (void)mask;")
    else:
        w("    if (!mask) return;")
        for page in sorted(page_disable_map):
            w(f"    /* [10{page + 1}] page {page} (bit {8 + page}) or module bit {mod_bit_idx} */")
            w(f"    if (mask & ((1u << {mod_bit_idx}u) | (1u << {8 + page}u))) {{")
            for stmt in page_disable_map[page]:
                w(f"        {stmt}")
            w("    }")
    w("}")
    w("")

    topo_fields = [f for f in fields if f.get("topology", False)]
    derived_topo = schema.get("derived_topology", [])
    w("typedef struct {")
    w("    int on[G_COUNT];")
    for tf in topo_fields:
        ctype = "int" if tf["type"] == "int" else "float"
        w(f"    {ctype} {tf['field']};")
    for dt in derived_topo:
        w(f"    {dt['type']} {dt['name']};")
    w(f"}} {topo_name};")
    w("")
    w(f"static inline void {prefix}_capture_topology({topo_name} *t)")
    w("{")
    w("    int i;")
    w("    memset(t, 0, sizeof(*t));")
    w(f"    for (i = 0; i < G_COUNT; i++) t->on[i] = {cfg_var}.on[i];")
    for tf in topo_fields:
        w(f"    t->{tf['field']} = {cfg_var}.{tf['field']};")
    for dt in derived_topo:
        w(f"    t->{dt['name']} = ({dt['expr']});")
    w("}")
    w("")
    w(f"static inline int {prefix}_topology_equal(const {topo_name} *a, const {topo_name} *b)")
    w("{")
    w("    return memcmp(a, b, sizeof(*a)) == 0;")
    w("}")
    w("")

    # 7. Startup config logger
    if log_groups:
        w("#if !defined(SR_CFG_EXTERN) || defined(SR_CFG_IMPL)")
        w("#if !defined(SR_CFG_EXTERN)")
        w("static inline")
        w("#endif")
        w(f"void {prefix}_cfg_log_dump(void (*emit_line)(const char *, unsigned int))")
        w("{")
        w("    char line[1024], *p;")
        w("    if (!emit_line) return;")
        for lg in log_groups:
            w("    p = line;")
            for step in lg["steps"]:
                sk = step["op"]
                if sk == "s":
                    w(f"    p = ps(p, {c_str_literal(step['text'])});")
                elif sk == "u":
                    w(f"    p = pu(p, (unsigned int)({step['expr']}));")
                elif sk == "f2":
                    w(f"    p = pf2(p, (float)({step['expr']}));")
                else:
                    raise SchemaError(f"Unknown log step op '{sk}'")
            w("    emit_line(line, (unsigned int)(p - line));")
        w("}")
        w("#endif")
        w("")

    w(f"#endif /* {guard} */")
    return "\n".join(out) + "\n", ini_bytes


def _apply_order(items: list, key_fn, order_list: list[str] | None, label: str) -> list:
    if order_list is None:
        return items
    seen_ord = set()
    for k in order_list:
        if k in seen_ord:
            raise SchemaError(f"Duplicate {label} '{k}' in order list")
        seen_ord.add(k)
    by_key = {}
    for item in items:
        k = key_fn(item)
        if k is not None:
            by_key[k] = item
    for k in order_list:
        if k not in by_key:
            raise SchemaError(f"Unknown {label} '{k}' in order list")
    ordered = [by_key[k] for k in order_list]
    tail = [item for item in items if key_fn(item) not in seen_ord]
    return ordered + tail


def load_schema(path: str) -> dict:
    if os.path.isfile(path):
        with open(path, "r", encoding="utf-8") as f:
            return json.load(f)
    if not os.path.isdir(path):
        raise SchemaError(f"Schema path not found: {path}")

    meta_path = os.path.join(path, "_meta.json")
    if not os.path.isfile(meta_path):
        raise SchemaError(f"Directory schema missing _meta.json: {path}")

    with open(meta_path, "r", encoding="utf-8") as f:
        meta_doc = json.load(f)

    slices = meta_doc.get("slices")
    if not isinstance(slices, list) or not slices:
        raise SchemaError(f"_meta.json must define a non-empty 'slices' list: {meta_path}")

    seen_slices = set()
    for sname in slices:
        if not isinstance(sname, str) or not sname.endswith(".json") or sname == "_meta.json":
            raise SchemaError(f"Invalid slice entry '{sname}' in {meta_path}")
        if sname in seen_slices:
            raise SchemaError(f"Duplicate slice '{sname}' in {meta_path}")
        seen_slices.add(sname)
        spath = os.path.join(path, sname)
        if not os.path.isfile(spath):
            raise SchemaError(f"Missing slice file '{sname}' referenced by {meta_path}")

    actual_jsons = {
        fn for fn in os.listdir(path)
        if fn.endswith(".json") and os.path.isfile(os.path.join(path, fn))
    }
    stray = sorted(actual_jsons - ({"_meta.json"} | seen_slices))
    if stray:
        raise SchemaError(f"Unreferenced JSON file(s) in {path}: {', '.join(stray)}")

    sources = [("_meta.json", meta_doc)]
    for sname in slices:
        with open(os.path.join(path, sname), "r", encoding="utf-8") as f:
            sources.append((sname, json.load(f)))

    merged_groups = []
    merged_fields = []
    merged_constraints = []
    merged_derived_topo = []
    merged_extra_reset = []
    merged_log_groups = []
    raw_ini_items = []

    seen_group_enum = {}
    seen_group_ini = {}
    seen_key = {}
    seen_field = {}
    seen_macro = {}
    seen_blocks = {}
    blocks = {}
    seen_log_ids = {}

    for fname, doc in sources:
        for g in doc.get("groups", []):
            ge = g["enum"]
            gi = g["ini"]
            if ge in seen_group_enum:
                raise SchemaError(
                    f"Duplicate group enum '{ge}' in {fname} (already defined in {seen_group_enum[ge]})"
                )
            if gi in seen_group_ini:
                raise SchemaError(
                    f"Duplicate group ini '{gi}' in {fname} (already defined in {seen_group_ini[gi]})"
                )
            if gi in seen_key:
                raise SchemaError(
                    f"Group ini '{gi}' in {fname} collides with key in {seen_key[gi]}"
                )
            seen_group_enum[ge] = fname
            seen_group_ini[gi] = fname
            merged_groups.append(g)

        for fld in doc.get("fields", []):
            key = fld["key"]
            name = fld["field"]
            macro = fld["macro"]
            if key in seen_group_ini:
                raise SchemaError(
                    f"Field key '{key}' in {fname} collides with group ini in {seen_group_ini[key]}"
                )
            if key in seen_key:
                raise SchemaError(
                    f"Duplicate field key '{key}' in {fname} (already defined in {seen_key[key]})"
                )
            if name == "on" or name in seen_field:
                prev = "<reserved>" if name == "on" else seen_field[name]
                raise SchemaError(
                    f"Duplicate field member '{name}' in {fname} (already defined in {prev})"
                )
            if macro == "g_on" or macro in seen_macro:
                prev = "<reserved>" if macro == "g_on" else seen_macro[macro]
                raise SchemaError(
                    f"Duplicate compatibility macro '{macro}' in {fname} (already defined in {prev})"
                )
            seen_key[key] = fname
            seen_field[name] = fname
            seen_macro[macro] = fname
            merged_fields.append(fld)

        if doc.get("aliases"):
            raise SchemaError(f"Remove aliases from {fname}")
        merged_constraints.extend(doc.get("constraints", []))
        merged_derived_topo.extend(doc.get("derived_topology", []))
        merged_extra_reset.extend(doc.get("extra_reset_stmts", []))
        raw_ini_items.extend(doc.get("ini_items", []))

        doc_blocks = doc.get("ini_blocks", {})
        if not isinstance(doc_blocks, dict):
            raise SchemaError(f"ini_blocks in {fname} must be a dict")
        for bid, blist in doc_blocks.items():
            if bid in seen_blocks:
                raise SchemaError(
                    f"Duplicate ini_block '{bid}' in {fname} (already defined in {seen_blocks[bid]})"
                )
            seen_blocks[bid] = fname
            blocks[bid] = list(blist)

        for lg in doc.get("log_groups", []):
            lg_copy = dict(lg)
            lid = lg_copy.get("id")
            if lid is not None:
                if lid in seen_log_ids:
                    raise SchemaError(
                        f"Duplicate log_group id '{lid}' in {fname} (already defined in {seen_log_ids[lid]})"
                    )
                seen_log_ids[lid] = fname
            merged_log_groups.append(lg_copy)

    if "ini_block_order" in meta_doc:
        block_order = meta_doc["ini_block_order"]
        seen_bo = set()
        for bid in block_order:
            if bid in seen_bo:
                raise SchemaError(f"Duplicate block '{bid}' in ini_block_order")
            seen_bo.add(bid)
            if bid not in blocks:
                raise SchemaError(f"Unknown block '{bid}' in ini_block_order")
        orphaned = sorted(set(blocks.keys()) - seen_bo)
        if orphaned:
            raise SchemaError(f"Orphaned ini_blocks omitted from ini_block_order: {', '.join(orphaned)}")
        merged_ini_items = []
        for bid in block_order:
            merged_ini_items.extend(blocks[bid])
    else:
        merged_ini_items = list(raw_ini_items)
        for blist in blocks.values():
            merged_ini_items.extend(blist)

    merged_groups = _apply_order(merged_groups, lambda g: g["enum"], meta_doc.get("group_order"), "group")
    merged_fields = _apply_order(merged_fields, lambda f: f["key"], meta_doc.get("field_order"), "field")
    merged_log_groups = _apply_order(
        merged_log_groups, lambda lg: lg.get("id"), meta_doc.get("log_group_order"), "log_group"
    )
    for lg in merged_log_groups:
        lg.pop("id", None)

    merged = {}
    for k in (
        "module",
        "prefix",
        "struct_name",
        "topo_name",
        "section",
        "ini_strip_inline_comment",
        "include_guard",
        "ini_header",
    ):
        if k in meta_doc:
            merged[k] = meta_doc[k]
    merged["groups"] = merged_groups
    merged["fields"] = merged_fields
    if merged_constraints:
        merged["constraints"] = merged_constraints
    if merged_derived_topo:
        merged["derived_topology"] = merged_derived_topo
    if merged_extra_reset:
        merged["extra_reset_stmts"] = merged_extra_reset
    merged["ini_items"] = merged_ini_items
    if merged_log_groups:
        merged["log_groups"] = merged_log_groups
    return merged


def run_self_test() -> int:
    base = {
        "module": "test",
        "prefix": "tst",
        "struct_name": "TstCfg",
        "topo_name": "TstTopo",
        "section": "Test",
        "groups": [{"enum": "G_A", "ini": "GroupA", "default": 1}],
        "fields": [
            {
                "key": "Alpha",
                "field": "alpha",
                "macro": "g_alpha",
                "type": "float",
                "kind": "float",
                "default": 1.0,
                "min": 0.5,
                "max": 2.0,
                "topology": True,
            },
            {
                "key": "Beta",
                "field": "beta",
                "macro": "g_beta",
                "type": "float",
                "kind": "float",
                "default": 1.0,
                "min": 0.5,
                "max": 4.0,
            },
        ],
        "ini_items": [
            {"kind": "group", "enum": "G_A"},
            {"kind": "field", "key": "Alpha"},
            {"kind": "field", "key": "Beta"},
        ],
    }
    hdr, ini_b = generate_header(base)
    expected_len = len(ini_b) + 1
    assert "TstCfg" in hdr and ini_b.startswith(b"\xEF\xBB\xBF")
    assert "#if !defined(SR_CFG_EXTERN)" in hdr
    assert "#ifdef SR_CFG_IMPL" in hdr
    assert f"{def_ini_var}[{expected_len}]" if False else f"g_tst_default_ini[{expected_len}]" in hdr
    assert "#define g_default_ini g_tst_default_ini" in hdr
    assert "#define g_group_ini g_tst_group_ini" in hdr

    # Expect failure on duplicate key
    bad_dup = json.loads(json.dumps(base))
    bad_dup["fields"].append(dict(bad_dup["fields"][0], field="alpha2", macro="g_alpha2"))
    try:
        validate_schema(bad_dup)
        raise AssertionError("Expected SchemaError for duplicate key")
    except SchemaError:
        pass

    # Expect failure on default out of range
    bad_rng = json.loads(json.dumps(base))
    bad_rng["fields"][0]["default"] = 9.0
    try:
        validate_schema(bad_rng)
        raise AssertionError("Expected SchemaError for out-of-range default")
    except SchemaError:
        pass

    # Expect failure on unknown follow target
    bad_flw = json.loads(json.dumps(base))
    bad_flw["fields"][0]["follow"] = {"field": "missing_field", "floor": 0.0}
    try:
        validate_schema(bad_flw)
        raise AssertionError("Expected SchemaError for bad follow target")
    except SchemaError:
        pass

    # Directory-mode slice assembly + conflict detection tests
    with tool_temp.scratch() as tmpd:
        def write_json(name: str, obj: dict) -> None:
            with open(os.path.join(tmpd, name), "w", encoding="utf-8") as jf:
                json.dump(obj, jf, indent=2)

        meta = {
            "module": "test",
            "prefix": "tst",
            "struct_name": "TstCfg",
            "topo_name": "TstTopo",
            "section": "Test",
            "slices": ["slice_a.json", "slice_b.json"],
            "group_order": ["G_A"],
            "field_order": ["Alpha", "Beta"],
            "ini_block_order": ["blk_a", "blk_b"],
            "log_group_order": ["lg_b", "lg_a"],
        }
        slice_a = {
            "groups": [{"enum": "G_A", "ini": "GroupA", "default": 1}],
            "fields": [dict(base["fields"][0])],
            "ini_blocks": {
                "blk_a": [{"kind": "group", "enum": "G_A"}, {"kind": "field", "key": "Alpha"}]
            },
            "log_groups": [{"id": "lg_a", "steps": [{"op": "s", "text": "a="}, {"op": "u", "expr": "1"}]}],
        }
        slice_b = {
            "groups": [],
            "fields": [dict(base["fields"][1])],
            "ini_blocks": {"blk_b": [{"kind": "field", "key": "Beta"}]},
            "log_groups": [{"id": "lg_b", "steps": [{"op": "s", "text": "b="}, {"op": "u", "expr": "2"}]}],
        }
        write_json("_meta.json", meta)
        write_json("slice_a.json", slice_a)
        write_json("slice_b.json", slice_b)

        merged = load_schema(tmpd)
        m_hdr, m_ini = generate_header(merged)
        mono = json.loads(json.dumps(base))
        mono["log_groups"] = [
            {"steps": [{"op": "s", "text": "b="}, {"op": "u", "expr": "2"}]},
            {"steps": [{"op": "s", "text": "a="}, {"op": "u", "expr": "1"}]},
        ]
        s_hdr, s_ini = generate_header(mono)
        assert m_hdr == s_hdr and m_ini == s_ini, "Directory mode must match monolithic output byte-for-byte"

        # Auto-append newly added field unlisted in field_order
        slice_b_ext = json.loads(json.dumps(slice_b))
        slice_b_ext["fields"].append({
            "key": "Gamma", "field": "gamma", "macro": "g_gamma",
            "type": "int", "kind": "bool", "default": 1, "min": 0.0, "max": 1.0,
        })
        slice_b_ext["ini_blocks"]["blk_b"].append({"kind": "field", "key": "Gamma"})
        write_json("slice_b.json", slice_b_ext)
        merged_ext = load_schema(tmpd)
        assert [f["key"] for f in merged_ext["fields"]] == ["Alpha", "Beta", "Gamma"]
        write_json("slice_b.json", slice_b)

        # Expect failure on cross-slice duplicate key / field / macro / group
        for bad_patch in (
            {"fields": [{"key": "Alpha", "field": "x", "macro": "g_x", "type": "int", "kind": "bool", "default": 1}]},
            {"fields": [{"key": "X", "field": "alpha", "macro": "g_x", "type": "int", "kind": "bool", "default": 1}]},
            {"fields": [{"key": "X", "field": "x", "macro": "g_alpha", "type": "int", "kind": "bool", "default": 1}]},
            {"groups": [{"enum": "G_A", "ini": "GroupX", "default": 1}]},
            {"groups": [{"enum": "G_X", "ini": "GroupA", "default": 1}]},
        ):
            bad_b = json.loads(json.dumps(slice_b))
            for pk, pv in bad_patch.items():
                bad_b[pk] = bad_b[pk] + pv
            write_json("slice_b.json", bad_b)
            try:
                load_schema(tmpd)
                raise AssertionError(f"Expected SchemaError for conflict: {bad_patch}")
            except SchemaError:
                pass
        write_json("slice_b.json", slice_b)

        # Expect failure on orphaned ini_block
        bad_b_blk = json.loads(json.dumps(slice_b))
        bad_b_blk["ini_blocks"]["orphan_blk"] = []
        write_json("slice_b.json", bad_b_blk)
        try:
            load_schema(tmpd)
            raise AssertionError("Expected SchemaError for orphaned ini_block")
        except SchemaError:
            pass
        write_json("slice_b.json", slice_b)

        # Expect failure on unknown block in ini_block_order
        bad_meta = json.loads(json.dumps(meta))
        bad_meta["ini_block_order"].append("missing_blk")
        write_json("_meta.json", bad_meta)
        try:
            load_schema(tmpd)
            raise AssertionError("Expected SchemaError for unknown ini_block_order entry")
        except SchemaError:
            pass
        write_json("_meta.json", meta)

        # Expect failure on unreferenced stray JSON file
        write_json("stray.json", {})
        try:
            load_schema(tmpd)
            raise AssertionError("Expected SchemaError for stray JSON file")
        except SchemaError:
            pass
        write_json("stray.json", {"_ignored": True}) if False else os.remove(os.path.join(tmpd, "stray.json"))

        # Test --diff-ini and --append-missing-ini
        live_ini = os.path.join(tmpd, "Live.ini")
        with open(live_ini, "w", encoding="utf-8-sig", newline="\r\n") as lif:
            lif.write("[Test]\r\nGroupA=1\r\nAlpha=2.0\r\nOldDeprecatedKey=99\r\n")
        diff_res = diff_ini_against_schema(base, live_ini)
        assert diff_res["missing"] == ["Beta"], f"Expected Beta missing, got {diff_res['missing']}"
        assert diff_res["unknown"] == ["OldDeprecatedKey"], f"Expected OldDeprecatedKey unknown, got {diff_res['unknown']}"
        assert len(diff_res["customized"]) == 1 and diff_res["customized"][0]["key"] == "Alpha"

        appended = append_missing_ini_keys(base, live_ini, today_str="2026-12-09")
        assert appended == ["Beta"], f"Expected Beta appended, got {appended}"
        diff_after = diff_ini_against_schema(base, live_ini)
        assert diff_after["missing"] == [], f"Expected 0 missing after append, got {diff_after['missing']}"
        live_text = Path(live_ini).read_text(encoding="utf-8-sig")
        assert "Alpha=2.0" in live_text and "OldDeprecatedKey=99" in live_text and "Beta=1.00" in live_text

        root = Path(__file__).resolve().parents[1] / "schema"
        for src, data, required in (
            ("hz240.cfg.json", "winchreelspeedscale=2\nDriveTorqueScale=1.5\nDriveOverspeedScale=1.7\n",
             {"WinchReelMaxSpeed", "DriveTorque", "DriveOverspeed"}),
            ("tweaks", "SuspDamperCurve=2\nSuspCompCurve=1\n", {"SuspRebCurve"}),
        ):
            sc = load_schema(str(root / src))
            Path(live_ini).write_text(data, encoding="utf-8-sig")
            diff = diff_ini_against_schema(sc, live_ini)
            assert required <= set(diff["missing"]) and diff["unknown"]
            assert not diff["customized"]
            added = append_missing_ini_keys(sc, live_ini)
            assert required <= set(added) and not append_missing_ini_keys(sc, live_ini)
            assert b"; @sr-alias " not in generate_header(sc)[1]

    print("[gen_cfg self-test] PASS")
    return 0


def _strip_inline_comment(val: str) -> str:
    # Strip trailing ; or # comment if preceded by whitespace (keeps file paths / URLs clean)
    m = re.search(r"\s+[;#]", val)
    return val[: m.start()].strip() if m else val.strip()


def parse_live_ini(ini_path: str, raw: bytes | None = None) -> dict[str, tuple[str, str]]:
    """Return {lower_key: (original_key, raw_value)} from existing INI."""
    if raw is None:
        raw = Path(ini_path).read_bytes()
    if raw.startswith(b"\xEF\xBB\xBF"):
        raw = raw[3:]
    text = raw.decode("utf-8", errors="replace")
    parsed: dict[str, tuple[str, str]] = {}
    for line in text.splitlines():
        s = line.strip()
        if not s or s.startswith(";") or s.startswith("#") or (s.startswith("[") and s.endswith("]")):
            continue
        if "=" not in s:
            continue
        k, v = s.split("=", 1)
        k = k.strip()
        if not k:
            continue
        parsed.pop(k.lower(), None)  # Keep last occurrence in file order.
        parsed[k.lower()] = (k, _strip_inline_comment(v))
    return parsed


def _values_match(kind: str, val_type: str, live_val: str, default_val: object) -> bool:
    lv = live_val.strip().lower()
    if kind == "bool":
        if lv in ("1", "true", "on", "yes"):
            return int(default_val) == 1
        if lv in ("0", "false", "off", "no"):
            return int(default_val) == 0
    if val_type == "int":
        try:
            return int(lv, 0) == int(round(float(default_val)))
        except ValueError:
            return False
    try:
        return abs(float(lv) - float(default_val)) <= 1e-4
    except ValueError:
        return False


def diff_ini_against_schema(schema: dict, ini_path: str, raw: bytes | None = None) -> dict:
    meta = validate_schema(schema)
    exists = raw is not None or os.path.isfile(ini_path)
    parsed = parse_live_ini(ini_path, raw) if exists else {}

    expected: list[tuple[str, str, str, object, str]] = []
    for g in schema["groups"]:
        gd = g.get("default", 1)
        expected.append((g["ini"], "bool", "int", gd, str(gd)))
    for f in schema["fields"]:
        expected.append((f["key"], f["kind"], f["type"], f["default"], fmt_ini_val(f)))

    known_lower = {k.lower() for k, *_ in expected}

    missing: list[str] = []
    missing_defaults: dict[str, str] = {}
    customized: list[dict[str, str]] = []

    if exists:
        for key, kind, vtype, dval, disp_def in expected:
            kl = key.lower()
            if kl not in parsed:
                missing.append(key)
                missing_defaults[key] = disp_def
            else:
                raw_v = parsed[kl][1]
                if not _values_match(kind, vtype, raw_v, dval):
                    customized.append({"key": key, "live": raw_v, "default": disp_def})
        unknown = [orig_k for kl, (orig_k, _) in parsed.items() if kl not in known_lower]
    else:
        missing = [k for k, *_ in expected]
        missing_defaults = {k: disp for k, _, _, _, disp in expected}
        unknown = []

    return {
        "ini_path": ini_path,
        "exists": exists,
        "missing": missing,
        "missing_defaults": missing_defaults,
        "unknown": unknown,
        "customized": customized,
    }


def _collect_key_snippets(schema: dict) -> dict[str, list[str]]:
    meta = validate_schema(schema)
    ini_lines = build_ini_lines(schema, meta)
    snippets: dict[str, list[str]] = {}
    pending_comments: list[str] = []
    for line in ini_lines:
        s = line.strip()
        if s.startswith("[") and s.endswith("]"):
            pending_comments = []
        elif s.startswith(";") or s.startswith("#") or not s:
            if s:
                pending_comments.append(line)
            else:
                pending_comments = []
        elif "=" in line:
            k = line.split("=", 1)[0].strip()
            matched = [c for c in pending_comments if k.lower() in c.lower()]
            snippets[k.lower()] = (matched if matched else pending_comments[-2:]) + [line]
            pending_comments = []
    return snippets


def plan_ini_append(schema: dict, ini_path: str, today_str: str | None = None):
    limit = 4 * 1024 * 1024
    try:
        with open(ini_path, "rb") as stream:
            raw = stream.read(limit + 1)
    except FileNotFoundError:
        return None, None, []
    if len(raw) > limit or b"\0" in raw:
        raise ValueError(f"Invalid INI size or NUL byte: {ini_path}")
    raw.decode("utf-8")
    diff = diff_ini_against_schema(schema, ini_path, raw)
    missing = diff["missing"]
    if not missing:
        return raw, raw, []
    snippets = _collect_key_snippets(schema)
    day = today_str or datetime.date.today().isoformat()
    add_lines: list[str] = ["", f"; --- Auto-appended missing keys ({day}) ---"]
    for k in missing:
        snip = snippets.get(k.lower(), [f"{k}={diff['missing_defaults'][k]}"])
        add_lines.extend(snip)
    newline = b"\r\n" if raw and not raw.endswith(b"\n") else b""
    result = raw + newline + ("\r\n".join(add_lines) + "\r\n").encode()
    if len(result) > limit or diff_ini_against_schema(schema, ini_path, result)["missing"]:
        raise ValueError(f"Invalid INI append result: {ini_path}")
    return raw, result, missing


def append_missing_ini_keys(schema: dict, ini_path: str, today_str: str | None = None) -> list[str]:
    raw, result, missing = plan_ini_append(schema, ini_path, today_str)
    if missing:
        if Path(ini_path).read_bytes() != raw:
            raise ValueError(f"INI changed: {ini_path}")
        Path(ini_path).write_bytes(result)
    return missing


def resolve_ini_jobs(repo_root: Path, schema_arg: str | None, target_path: str) -> list[tuple[dict, str]]:
    if schema_arg:
        schema = load_schema(schema_arg)
        p = Path(target_path)
        if p.is_dir():
            ini_name = f"{schema['section']}.ini"
            p = p / ini_name
        return [(schema, str(p))]

    default_map = [
        (repo_root / "schema" / "hz240.cfg.json", "240Hz.ini"),
        (repo_root / "schema" / "tweaks", "SR_Tweaks.ini"),
        (repo_root / "schema" / "coop.cfg.json", "SR_Coop.ini"),
    ]
    out: list[tuple[dict, str]] = []
    tpath = Path(target_path)
    for spath, ini_name in default_map:
        out.append((load_schema(str(spath)), str(tpath / ini_name)))
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description="Generate C config/INI/topology header from schema JSON.")
    ap.add_argument("--schema", help="Path to *.cfg.json schema file or directory")
    ap.add_argument("--pages", help="Optional path to tools/config_ui/catalog/pages.txt for category disable mask")
    ap.add_argument("--out", help="Output C header path")
    ap.add_argument("--ini-out", help="Optional output default INI path")
    ap.add_argument("--ini-en-out", help="Optional output English default INI path")
    ap.add_argument("--diff-ini", help="Audit live INI file or game Bin directory against schemas (read-only)")
    ap.add_argument("--plan-ini", help="Validate all developer INI additions without writing")
    ap.add_argument("--append-missing-ini", help="Safely append missing schema keys at end of live INI(s)")
    ap.add_argument("--json", action="store_true", help="Emit JSON output (for --diff-ini)")
    ap.add_argument("--self-test", action="store_true", help="Run internal schema validation tests")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    repo_root = Path(__file__).resolve().parent.parent

    if args.diff_ini:
        jobs = resolve_ini_jobs(repo_root, args.schema, args.diff_ini)
        reports = [diff_ini_against_schema(sc, ip) for sc, ip in jobs]
        if args.json:
            print(json.dumps(reports, ensure_ascii=False, indent=2))
        else:
            print("=== Live INI Drift Audit ===")
            for rep in reports:
                name = os.path.basename(rep["ini_path"])
                if not rep["exists"]:
                    print(f"  [MISSING FILE] {rep['ini_path']} (plugin will auto-create on launch)")
                    continue
                print(
                    f"  [{name}] missing={len(rep['missing'])} unknown={len(rep['unknown'])} customized={len(rep['customized'])}"
                )
                for mk in rep["missing"]:
                    print(f"    + MISSING   {mk}={rep['missing_defaults'][mk]}")
                for uk in rep["unknown"]:
                    print(f"    ? UNKNOWN   {uk}")
                for cu in rep["customized"]:
                    print(f"    * CUSTOM    {cu['key']}={cu['live']} (schema default={cu['default']})")
        return 0

    if args.plan_ini:
        import base64
        import hashlib
        plans = []
        for sc, ip in resolve_ini_jobs(repo_root, args.schema, args.plan_ini):
            raw, result, _ = plan_ini_append(sc, ip)
            plans.append(dict(name=Path(ip).name,
                              before=hashlib.sha256(raw).hexdigest() if raw is not None else "",
                              after=hashlib.sha256(result).hexdigest() if result is not None else "",
                              suffix=base64.b64encode(result[len(raw):]).decode() if raw != result else ""))
        print(json.dumps(plans))
        return 0

    if args.append_missing_ini:
        jobs = resolve_ini_jobs(repo_root, args.schema, args.append_missing_ini)
        for sc, ip in jobs:
            added = append_missing_ini_keys(sc, ip)
            name = os.path.basename(ip)
            if added:
                print(f"  [INI APPEND] {name}: appended {len(added)} missing key(s): {', '.join(added)}")
            else:
                print(f"  [INI OK]     {name}: no missing keys")
        return 0

    if not args.schema or not args.out:
        ap.error("--schema and --out are required unless --self-test / --diff-ini / --append-missing-ini is used")

    schema = load_schema(args.schema)

    pages_path = Path(args.pages) if args.pages else None
    hdr, ini_bytes = generate_header(schema, pages_path=pages_path)

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "w", encoding="utf-8", newline="\n") as f:
        f.write(hdr)

    if args.ini_out:
        os.makedirs(os.path.dirname(os.path.abspath(args.ini_out)), exist_ok=True)
        with open(args.ini_out, "wb") as f:
            f.write(ini_bytes)

    if args.ini_en_out:
        en_bytes = build_default_ini_bytes(schema, lang="en", repo_root=repo_root)
        os.makedirs(os.path.dirname(os.path.abspath(args.ini_en_out)), exist_ok=True)
        with open(args.ini_en_out, "wb") as f:
            f.write(en_bytes)

    return 0


if __name__ == "__main__":
    sys.exit(main())
