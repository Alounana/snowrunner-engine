"""Build the offline editor's embedded schema. Never inspect the game directory."""
import argparse
import hashlib
import json
import os
from gen_cfg import build_default_ini_bytes, generate_header
from pathlib import Path

from config_ui_builds import ALTERNATIVES, STANDALONE, conflict_binaries, current_binaries, identity
from config_ui_rules import canonical, compile_rules
from gen_cfg import resolve_ini_jobs, validate_schema

ROOT = Path(__file__).resolve().parents[1]
CAT = ROOT / "tools/config_ui/catalog"


def read_rows(name):
    for line in (CAT / name).read_text(encoding="utf-8-sig").splitlines():
        if line and not line.startswith("#"):
            yield line


def fingerprint(value):
    data = json.dumps(value, sort_keys=True, separators=(",", ":")).encode()
    return hashlib.sha256(data).hexdigest().upper()


def contract(files):
    result = {}
    for schema in files.values():
        # Presentation text, page order and build ID are not parser semantics.
        context = {k: schema[k] for k in ("Section", "Inline", "Constraints", "RuntimeConstraints")}
        fields = {}
        for key, f in schema["Fields"].items():
            rules = {k: f[k] for k in ("Kind", "Min", "Max", "Allowed", "RateFloor", "Follow",
                     "Floor", "Unit", "Reload", "Restart", "When", "Default") if k in f}
            if f["Unit"] == "枚举" or f["Allowed"]:
                rules["Options"] = f["Options"]
            fields[key] = fingerprint([context, key, rules])
        result[schema["Name"]] = fields
    digest = hashlib.sha256(json.dumps(result, sort_keys=True, separators=(",", ":")).encode()).hexdigest().upper()
    return dict(Format=1, Interface=1, Files=result, Rescue=4, Ipc=1, TrialSchema=digest)


def _write_if_changed(path: Path, data: bytes):
    if path.is_file():
        try:
            if path.read_bytes() == data:
                return
        except OSError:
            pass
    tmp = path.with_name(f".{path.name}.{os.getpid()}.{hashlib.sha256(data).hexdigest()[:8]}.tmp")
    tmp.write_bytes(data)
    os.replace(tmp, path)


def configuration(defaults=None):
    files = {}
    for schema, path in resolve_ini_jobs(ROOT, None, "."):
        meta = validate_schema(schema)
        if defaults is not None:
            _write_if_changed(defaults / Path(path).with_suffix(".default.ini"), generate_header(schema)[1])
            _write_if_changed(defaults / Path(path).with_suffix(".en.default.ini"),
                              build_default_ini_bytes(schema, lang="en", repo_root=ROOT))
        fields = {}
        for f in schema["fields"] + schema["groups"]:
            key = f.get("key", f.get("ini"))
            if key.lower() in {k.lower() for k in fields}:
                raise ValueError(f"duplicate {path}/{key}")
            fields[key] = dict(Key=key, Default=f["default"], Kind=f.get("kind", "bool"),
                               Min=f.get("min", 0), Max=f.get("max", 1),
                               Restart=f.get("restart_only", False), Options={},
                               Allowed=schema["frequencies"] if f.get("kind") == "hz" else [],
                               RateFloor=schema["rate_floor"] if f.get("kind") == "coop_hz" else 0)
            if not canonical(fields[key], f["default"]):
                raise ValueError(f"bad default {path}/{key}")
        for f in schema["fields"]:
            if follow := f.get("follow"):
                target = fields[meta["field_by_name"][follow["field"]]["key"]]
                if "Follow" in target:
                    raise ValueError(f"duplicate follow {path}")
                target.update(Follow=f["key"], Floor=follow["floor"])
        files[schema["section"]] = dict(Name=path, Inline=schema["ini_strip_inline_comment"],
            Constraints=schema.get("constraints", []), RuntimeConstraints=schema.get("runtime_constraints", []),
            Module=schema["module"], Section=schema["section"], Fields=fields)


    cards = []
    for row in read_rows("pages.txt"):
        if row.startswith("["):
            section = row[1:-1]
            fields = files[section]["Fields"]
            continue
        page, key, title, parent, *children = row.split()
        if fields[key]["Kind"] != "bool" or not 0 <= int(page) < 9:
            raise ValueError(row)
        if parent == "-":
            parent = "" if key == "Enabled" else "Enabled"
        for k in [key, *children]:
            if "Owner" in fields[k]:
                raise ValueError(f"duplicate mapping {section}/{k}")
            fields[k].update(Owner=key, Page=int(page), Parent=parent if k == key else key)
        cards.append(dict(Section=section, Key=key, Title=title, Children=children))
    for file in files.values():
        fields = file["Fields"]
        for key in fields:
            seen = set()
            k = key
            while k:
                if k in seen or k not in fields or "Parent" not in fields[k]:
                    raise ValueError(f"{file['Name']}/{key}: invalid dependency or unclassified {k}")
                seen.add(k)
                k = fields[k]["Parent"]
    compile_rules(files, read_rows("rules.txt"))
    for row in read_rows("choices.txt"):
        spec, search, hint = row.split(" | ")
        key, *values = spec.split()
        matches = [f["Fields"][key] for f in files.values() if key in f["Fields"]]
        if len(matches) != 1 or matches[0]["Options"]:
            raise ValueError(key)
        f = matches[0]
        for pair in values:
            label, v = pair.split("=")
            if not canonical(f, float(v)) or label in f["Options"]:
                raise ValueError(pair)
            f["Options"][label] = float(v)
        nums = list(f["Options"].values())
        if len(set(nums)) != len(nums) or f["Default"] not in nums or (
                "默认" in f["Options"] and f["Options"]["默认"] != f["Default"]):
            raise ValueError(f"bad default or duplicate {key}")
        f.update(Search=search, Hint=hint)
    for file in files.values():
        for f in file["Fields"].values():
            if f["Allowed"] or f["Unit"] == "枚举":
                domain = f["Allowed"] or range(int(f["Min"]), int(f["Max"]) + 1)
                if set(f["Options"].values()) != {n for n in domain if canonical(f, n)}:
                    raise ValueError(f"incomplete enumeration {file['Name']}/{f['Key']}")
    return files, cards


def _norm_num_key(v: float) -> str:
    if float(v).is_integer():
        return str(int(round(v)))
    return f"{float(v):g}"


def export_en(files, cards):
    card_keys = {(c["Section"], c["Key"]) for c in cards}
    en_cards = {}
    sec = None
    for row in read_rows("en/pages.txt"):
        if row.startswith("["):
            sec = row[1:-1]
            continue
        k, title = (p.strip() for p in row.split(" | ", 1))
        if (sec, k) not in card_keys or f"{sec}/{k}" in en_cards or not title:
            raise ValueError(f"invalid or duplicate en/pages.txt entry: {sec}/{k}")
        en_cards[f"{sec}/{k}"] = title
    missing_cards = {f"{s}/{k}" for s, k in card_keys} - set(en_cards)
    if missing_cards:
        raise ValueError(f"missing en/pages.txt entries: {sorted(missing_cards)[:5]}")

    en_fields = {}
    sec = None
    for row in read_rows("en/rules.txt"):
        if row.startswith("["):
            sec = row[1:-1]
            continue
        k, effect = (p.strip() for p in row.split(" | ", 1))
        if sec not in files or k not in files[sec]["Fields"] or f"{sec}/{k}" in en_fields or not effect:
            raise ValueError(f"invalid or duplicate en/rules.txt entry: {sec}/{k}")
        en_fields[f"{sec}/{k}"] = dict(Effect=effect, Options={})
    all_fields = {f"{s}/{k}" for s, f in files.items() for k in f["Fields"]}
    missing_fields = all_fields - set(en_fields)
    if missing_fields:
        raise ValueError(f"missing en/rules.txt entries: {sorted(missing_fields)[:5]}")

    expected_choice_keys = {k for f in files.values() for k, fld in f["Fields"].items() if fld["Options"]}
    seen_choice_keys = set()
    for row in read_rows("en/choices.txt"):
        key, spec, search, hint = (p.strip() for p in row.split(" | "))
        matches = [(s, f["Fields"][key]) for s, f in files.items() if key in f["Fields"]]
        if len(matches) != 1 or key in seen_choice_keys:
            raise ValueError(f"invalid or duplicate en/choices.txt entry: {key}")
        sec, fld = matches[0]
        seen_choice_keys.add(key)
        opts = {}
        for part in spec.split(";"):
            part = part.strip()
            if not part:
                continue
            v_str, label = (p.strip() for p in part.split("=", 1))
            nk = _norm_num_key(float(v_str))
            if nk in opts or not label:
                raise ValueError(f"invalid en/choices.txt option for {key}: {part}")
            opts[nk] = label
        zh_nums = {_norm_num_key(v) for v in fld["Options"].values()}
        if set(opts) != zh_nums:
            raise ValueError(f"en/choices.txt values mismatch for {key}: expected {sorted(zh_nums)}, got {sorted(opts)}")
        en_fields[f"{sec}/{key}"].update(Options=opts, Search=search, Hint=hint)
    missing_choices = expected_choice_keys - seen_choice_keys
    if missing_choices:
        raise ValueError(f"missing en/choices.txt entries: {sorted(missing_choices)[:5]}")

    return dict(Cards=en_cards, Fields=en_fields)


def export(release=False, defaults=None):
    files, cards = configuration(defaults)
    export_en(files, cards)  # validate parity on every export
    result = dict(Version=4, Files=files, Cards=cards, Contract=contract(files),
                  Current=dict(Build="", Sha256=""), Blocked=conflict_binaries(ROOT),
                  Standalone={}, ProxyHash="", Alternatives={},
                  CollectorHash=hashlib.sha256((ROOT / "收集日志_CollectLogs.bat").read_bytes()).hexdigest().upper())
    if release:
        current = current_binaries(ROOT)
        for name, digest in current.items():
            if hashlib.sha256((ROOT / "build" / name).read_bytes()).hexdigest().upper() != digest:
                raise ValueError(f"binary does not match current manifest: {name}")
        result.update(Current=identity(ROOT), Standalone={current[name]: name for name in STANDALONE},
                      ProxyHash=current["winmm.dll"], Alternatives={name: current[name] for name in ALTERNATIVES})
    return result


def engine_source(declaration, build):
    payload = json.dumps(dict(declaration, Build=build), separators=(",", ":"))
    literals = "\n".join(json.dumps(payload[i:i+100]) for i in range(0, len(payload), 100))
    return (f'const char sr_trial_schema[] = "{declaration["TrialSchema"]}";\n'
            '__declspec(dllexport) __attribute__((section(".srcfg"))) '
            'const char sr_config_contract[] =\n' + literals + ';\n')


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--release", action="store_true")
    group.add_argument("--engine", metavar="BUILD")
    args = parser.parse_args()
    dest = args.output
    dest.parent.mkdir(parents=True, exist_ok=True)
    if args.engine:
        data = engine_source(contract(configuration()[0]), args.engine)
    else:
        payload = export(args.release, dest.parent)
        data = json.dumps(payload, ensure_ascii=False)
        en_payload = export_en(payload["Files"], payload["Cards"])
        _write_if_changed(dest.parent / "catalog.en.json",
                          json.dumps(en_payload, ensure_ascii=False).encode("utf-8"))
    _write_if_changed(dest, data.encode("utf-8"))
