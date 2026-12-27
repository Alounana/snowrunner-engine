"""Current configuration save, parser and restore regression. Only writes disposable copies."""
import csv
import itertools
import json
import math
import os
import re
import subprocess
import tempfile
from collections import Counter
from decimal import Decimal
from pathlib import Path

import gen_cfg
from config_ui_builds import ROOT, identity
import verify_engine as ve


def compile_probe(root, generator, schema, work):
    work.mkdir()
    (work / "config.h").write_bytes(generator(schema)[0].encode())
    keys = [f["key"] for f in schema["fields"]] + [g["ini"] for g in schema["groups"]]
    refs = [f["macro"] for f in schema["fields"]] + [f'g_on[{g["enum"]}]' for g in schema["groups"]]
    source = r'''
#include <windows.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "sr_common.h"
#include "sr_ini.h"
#include "config.h"
static char buf[4194304];
static DWORD load(const char *name) {
    FILE *f = fopen(name, "rb");
    if (!f) exit(1);
    DWORD n = (DWORD)fread(buf, 1, sizeof buf, f);
    if (ferror(f) || !feof(f)) exit(2);
    fclose(f);
    return n;
}
static void dump(void) {
    double values[] = {REFS};
    for (size_t i=0; i<sizeof values/sizeof *values; ++i) printf("%.9g ", values[i]);
    puts("");
}
int main(void) {
    DWORD n = load("NAME");
    PREFIX_cfg_reset_defaults();
    PREFIX_parse_ini(buf, n);
    PREFIX_cfg_apply_constraints();
    dump();
    n = load("NAME.saved");
    if (!PREFIX_parse_hot_ini(buf, n)) return 3;
    dump();
    PREFIX_cfg_apply_constraints();
    dump();
    PREFIX_cfg_reset_defaults();
    PREFIX_parse_ini(buf, n);
    dump();
    PREFIX_cfg_apply_constraints();
    dump();
    return 0;
}
'''.replace("PREFIX", schema["prefix"]).replace("NAME", schema["section"] + ".ini").replace("REFS", ", ".join(refs))
    (work / "probe.c").write_bytes(source.encode())
    zig = ROOT / "build/zig/zig-x86_64-windows-0.14.1/zig.exe"
    subprocess.run([zig, "cc", "-I", root / "src/sr_core", "probe.c", "-o", "probe.exe"], cwd=work, check=True)
    restart = {f["key"] for f in schema["fields"] if f.get("restart_only")}
    return work / "probe.exe", keys, restart


def verify(folder, name, before, rows, probe):
    path = folder / name
    assert path.read_bytes() == before, (folder, name, "restore")
    saved = path.with_suffix(".ini.saved").read_bytes()
    # Locate tokens independently. Mask only explicitly edited values, never comments or old-only keys.
    seen = set()
    pattern = rb"(?m)^([ \t]*([A-Za-z0-9_]+)[ \t]*=[ \t]*)([^ \t\r\n;#]+)"

    def replace(m):
        key = m[2].decode()
        if key not in rows or rows[key][0] != "edit":
            return m[0]
        assert key not in seen
        seen.add(key)
        return m[1] + token(rows[key][1])

    def token(value):
        return format(Decimal(value).normalize(), "f").encode()

    expected = re.sub(pattern, replace, before)
    assert seen == {k for k, row in rows.items() if row[0] == "edit"}
    extra = {k.encode() + b"=" + token(v) for k, (action, v, *_) in rows.items() if action == "append"}
    assert saved.startswith(expected), (folder, name, "unexpected byte change")
    suffix = saved[len(expected):]
    nl = re.search(rb"\r\n|\n|\r", before)[0]
    assert sorted(suffix.splitlines(keepends=True)) == sorted(line + nl for line in extra), (folder, name, extra)

    exe, keys, restart = probe
    lines = subprocess.check_output([exe], cwd=folder, text=True).splitlines()
    initial, hot, hot_final, cold, cold_final = [
        dict(zip(keys, map(float, line.split()), strict=True)) for line in lines]
    for key in keys:
        def check(actual, wanted, phase):
            assert math.isclose(actual, float(wanted), rel_tol=2e-6), (folder.name, name, key, phase, actual, wanted)
        if key not in rows:
            check(cold[key], initial[key], "legacy")
            check(hot[key], initial[key], "legacy hot")
            continue
        action, value, startup, reload = rows[key]
        check(cold[key], value, "startup")
        check(hot[key], initial[key] if key in restart else value, "reload")
        if startup:
            check(cold_final[key], startup, "startup constraints")
            check(hot_final[key], reload, "reload constraints")
    assert all(k in keys or row[0] == "locked" for k, row in rows.items())


def run(temp):
    if not __debug__:
        raise RuntimeError("run without -O")
    dirs = json.loads((ROOT / "tools/zig_dirs.json").read_text())
    for var, name in (("ZIG_GLOBAL_CACHE_DIR", "global_cache"), ("ZIG_LOCAL_CACHE_DIR", "local_cache")):
        os.environ[var] = str(ROOT / dirs[name])
    jobs = gen_cfg.resolve_ini_jobs(ROOT, None, ".")
    current = {n: gen_cfg.generate_header(s)[1] for s, n in jobs}
    engine = (ROOT / "build/SR_Engine.asi").read_bytes()
    matrix = temp / "中文 配置副本"
    matrix.mkdir()
    cases = {}
    for bits in itertools.product("01", repeat=len(current)):
        folder = matrix / "".join(bits)
        folder.mkdir()
        (folder / "SR_Engine.asi").write_bytes(engine)
        files = cases[folder] = {}
        for name, bit in zip(current, bits):
            raw = current[name]
            if bit == "0":
                raw, count = re.subn(rb"(?m)^Enabled=.*\n", b"", raw)
                assert count == 1, name
            files[name] = raw + b"\r\n; keep\nUnknownFutureKey=19\r\n"
            (folder / name).write_bytes(files[name])
    rt_info = ve.ensure_dotnet_profile("roundtrip-singlefile", root=ROOT)
    # Only the framework-dependent single-file executable is copied into an isolated CJK path.
    isolated = temp / "单文件 试用"
    isolated.mkdir()
    exe = isolated / "SRConfig.RoundTrip.exe"
    exe.write_bytes(Path(rt_info["primary"]).read_bytes())
    env = dict(os.environ, DOTNET_BUNDLE_EXTRACT_BASE_DIR=str(temp / "解包"),
               PATH=str(Path(os.environ["SystemRoot"]) / "System32"))
    subprocess.run([exe, "--roundtrip", matrix], cwd=isolated, env=env, check=True, timeout=180)
    probes = {n: compile_probe(ROOT, gen_cfg.generate_header, s, temp / n) for s, n in jobs}
    counts = Counter()
    for folder, files in cases.items():
        assert (folder / "SR_Engine.asi").read_bytes() == engine
        data = {n: {} for n in files}
        with (folder / "values.tsv").open(encoding="utf-8") as stream:
            for name, key, *row in csv.reader(stream, delimiter="\t"):
                assert key not in data[name]
                data[name][key] = row
                counts[row[0]] += 1
        for name, raw in files.items():
            assert set(data[name]) == set(probes[name][1])
            assert (folder / "copy/SR_Plugin/Config" / name).read_bytes() == raw
            verify(folder, name, raw, data[name], probes[name])
    assert counts["append"] == len(current) * len(cases) // 2
    print("Current", identity(ROOT)["Build"], dict(counts))
    print(f"PASS: {len(cases)} combinations, shared draft, save, reopen, C startup/reload, byte restore")


def test_config_roundtrip():
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
        run(Path(directory))


if __name__ == "__main__":
    test_config_roundtrip()
