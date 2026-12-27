"""Offline differential test of the editor against the generated C parsers."""
import json
import os
import subprocess
import tempfile
from pathlib import Path
from unittest.mock import patch

import export_config_ui as ui
from gen_cfg import generate_header
import verify_engine as ve


def negative_tests():
    for name, a, b in [
        ("rules.txt", "Enabled Core Drive ", "Enabled MissingKey Drive "),
        ("rules.txt", "Enabled Core Drive ", "Enabled Core DriveTorque "),
        ("rules.txt", "Enabled Core @running", "Enabled Drive @running"),
        ("rules.txt", "Enabled Core Drive ", "Enabled Core Core>"),
        ("pages.txt", "Core DriveTorque", "Drive DriveTorque"),
        ("choices.txt", "DriveTorque ", "Enabled "),
        ("choices.txt", "默认=1 ", "默认=1.1 "),
    ]:
        original = ui.read_rows
        def rows(file):
            for row in original(file):
                yield row.replace(a, b) if file == name else row
        with patch.object(ui, "read_rows", rows):
            try:
                ui.export()
            except ValueError:
                continue
            raise AssertionError((a, b))


def probe(schema, temp, out, copies):
    prefix = schema["prefix"]
    header, _ = generate_header(schema)
    (temp / "config.h").write_bytes(header.encode())
    fields = schema["fields"] + schema["groups"]
    keys = [f.get("key", f.get("ini")) for f in fields]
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
int main(void) {
    char key[128], token[128];
    int index;
    while (scanf("%d %127s %127s", &index, key, token) == 3) {
        PREFIX_cfg_reset_defaults();
        PREFIX_parse_ctx ctx = { &g_PREFIX_cfg, 0, 0, 1 };
        PREFIX_apply_key(key, (unsigned)strlen(key), token, (unsigned)strlen(token), &ctx);
        double values[] = {REFS};
        printf("%s %s %d %.9g\n", key, token, ctx.valid, values[index]);
    }
    return 0;
}
'''.replace("PREFIX", prefix).replace("REFS", ", ".join(refs))
    raw = (copies / (schema["section"] + ".ini")).read_bytes()
    checks = [
        'static const unsigned char sample[] = {' + ','.join(map(str, raw)) + '};',
        f'{prefix}_cfg_reset_defaults();',
        f'{prefix}_parse_ini((const char *)sample, sizeof(sample));',
        f'{prefix}_cfg_apply_constraints();',
        'double cold[] = {' + ', '.join(refs) + '};',
        f'int accepted = {prefix}_parse_hot_ini((const char *)sample, sizeof(sample));',
        f'{prefix}_cfg_apply_constraints();',
        'double hot[] = {' + ', '.join(refs) + '};',
        'FILE *result = fopen("file-values.txt", "w");',
        'if (!result) return 3;',
    ]
    for i, key in enumerate(keys):
        checks.append(f'fprintf(result, "{key} %.9g %d %.9g\\n", cold[{i}], accepted, hot[{i}]);')
    checks.append("fclose(result);")
    for f in schema["fields"]:
        if "follow" not in f:
            continue
        target = next(t for t in schema["fields"] if t["field"] == f["follow"]["field"])
        a, b = f["key"] + "=2", target["key"] + "=3"
        for lines, expected in [([a], 2), ([a, b], 3), ([b, a], 3)]:
            literal = json.dumps("\n".join(lines) + "\n")
            checks.append(f'{prefix}_cfg_reset_defaults(); {prefix}_parse_ini({literal}, sizeof({literal}) - 1);')
            checks.append(f'if ({target["macro"]} != {expected}) return 2;')
    for rule in schema.get("constraints", []):
        a, b = [refs[keys.index(rule[k])] for k in ("source", "target")]
        checks.append(f'{a} = .2f; {b} = .1f; {prefix}_cfg_apply_constraints();')
        checks.append(f'if ({b} != .2f + {float(rule["gap"])}f) return 3;')
    source = source.replace("    return 0;", "\n".join(checks) + "\n    return 0;")
    (temp / "probe.c").write_bytes(source.encode())
    zig = ui.ROOT / "build/zig/zig-x86_64-windows-0.14.1/zig.exe"
    subprocess.run([zig, "cc", "-I", ui.ROOT / "src/sr_core", "probe.c", "-o", "probe.exe"],
                   cwd=temp, check=True)
    tests = []
    for i, f in enumerate(fields):
        lo, hi = f.get("min", 0), f.get("max", 1)
        nums = [f["default"], lo, hi, lo - 1, hi + 1, 0, 1, 2, .25, 2.49, 2.5, 10, 19.5, 61, 119.5, 300]
        for n in sorted(set(nums)):
            tests.append(f"{i} {keys[i]} {n:.9f}".rstrip("0").rstrip("."))
    result = subprocess.run([temp / "probe.exe"], cwd=temp, input="\n".join(tests), text=True, check=True,
                            stdout=subprocess.PIPE)
    assert len(result.stdout.splitlines()) == len(tests)
    for line in result.stdout.splitlines():
        out.write(schema["section"] + " " + line + "\n")
    (copies.parent / (schema["section"] + ".values")).write_bytes((temp / "file-values.txt").read_bytes())
    return len(tests)


def check_entry_points(app_dir, temp):
    """App and Tests WPF projects must share the same pages/resources with clean entry isolation."""
    app_proj = app_dir / "SRConfig.csproj"
    tests_proj = app_dir.parent / "Tests" / "SRConfig.Tests.csproj"

    def items(proj):
        data = subprocess.check_output([
            "dotnet", "msbuild", str(proj), "-nologo", "-p:Configuration=Release",
            "-getItem:Compile,Page,EmbeddedResource"])
        return json.loads(data)["Items"]

    release, host = items(app_proj), items(tests_proj)
    for kind in ("Page", "EmbeddedResource"):
        def names(build):
            return sorted((Path(row["FullPath"]).resolve().name, row.get("LogicalName")) for row in build[kind])
        assert names(release) == names(host), kind
    assert {Path(row["FullPath"]).name for row in release["Page"]} == {"EraWindow.xaml"}
    tests = {p.resolve() for p in (app_dir.parent / "Tests").glob("*.cs")}
    product = {Path(row["FullPath"]).resolve() for row in release["Compile"]}
    runner = {Path(row["FullPath"]).resolve() for row in host["Compile"]}
    core = {p.resolve() for p in (app_dir.parent / "Core").rglob("*.cs")}
    pages = {p.resolve() for p in app_dir.rglob("*.cs") if not {"bin", "obj"}.intersection(p.relative_to(app_dir).parts)}
    assert product == core | pages, product ^ (core | pages)
    for build, sources in ((release, product), (host, runner)):
        assert len(build["Compile"]) == len(sources), "duplicate compilation item"
    assert not product.intersection(tests)
    assert product - runner == {(app_dir / "Entry.cs").resolve()} and runner - product == tests
    app_info = ve.ensure_dotnet_profile("app-release", root=ui.ROOT)
    app_dll = Path(app_info["primary"])
    for command in ("--test", "--era-test", "--editor-test", "--open", "--cards", "--unknown"):
        target = temp / (command + ".png")
        result = subprocess.run(["dotnet", app_dll, command, target],
                                capture_output=True, timeout=15)
        assert result.returncode == 2 and result.stderr and not target.exists(), command


def run_config_ui_differential():
    dirs = json.loads((ui.ROOT / "tools/zig_dirs.json").read_text())
    for var, name in (("ZIG_GLOBAL_CACHE_DIR", "global_cache"), ("ZIG_LOCAL_CACHE_DIR", "local_cache")):
        os.environ[var] = str(ui.ROOT / dirs[name])
    negative_tests()
    with tempfile.TemporaryDirectory(dir=ui.ROOT / "build") as folder:
        temp = Path(folder)
        path = temp / "cases.txt"
        copies = temp / "只读 副本"
        defaults = copies / "默认"
        broken = copies / "异常"
        defaults.mkdir(parents=True)
        broken.mkdir()
        for target in [copies, defaults]:
            (target / "SR_Engine.asi").write_bytes((ui.ROOT / "build/SR_Engine.asi").read_bytes())
        for schema, name in ui.resolve_ini_jobs(ui.ROOT, None, "."):
            (defaults / name).write_bytes(generate_header(schema)[1])
        (copies / "240Hz.ini").write_bytes((
            "\ufeff; 中文\r\n[other]\nEnabled=yes\rDrive=on\r\n dRiVeToRqUe \t= 6.2500 ; 档位\n"
            "DriveOverspeed=2abc\nUnknown=中文\nReloadHotkey=0\nHistorySessions=3\nWaterDrag=2").encode())
        (copies / "SR_Tweaks.ini").write_bytes((
            "Enabled=1\nAutoAWD=T\nAutoAwdEngageDelay=2.75 # 等待\nFuel=YesPlease\nFuelMultiplier=NaN").encode())
        (copies / "SR_Coop.ini").write_bytes(b"Enabled=1\r[other]\reNABLED=oops\rCoopSendRateHz=10")
        (broken / "240Hz.ini").write_bytes(b"Enabled=1\r\n\nDrive=\xff")
        (broken / "SR_Coop.ini").write_bytes(b"Enabled=1\nLog=\0")
        (broken / "SR_Engine.asi").write_bytes(b"unknown")
        def snapshot():
            return {p: (p.read_bytes(), p.stat().st_mtime_ns) for p in copies.rglob("*") if p.is_file()}
        before = snapshot()
        with path.open("w", encoding="ascii") as out:
            count = sum(probe(s, temp, out, copies) for s, _ in ui.resolve_ini_jobs(ui.ROOT, None, "."))
        app = ui.ROOT / "tools/config_ui/App"
        check_entry_points(app, temp)
        tests_info = ve.ensure_dotnet_profile("tests-debug", root=ui.ROOT)
        subprocess.run(["dotnet", tests_info["primary"], "--editor-test"],
                       env=dict(os.environ, SR_CONFIG_CASES=str(path), SR_CONFIG_READ=str(copies),
                                SR_CONFIG_SAVE_ENGINE=str(defaults / "SR_Engine.asi")), check=True, timeout=180)
        assert before == snapshot()
        assert int((temp / "cases.txt.checked").read_text()) == count
        print(f"PASS: {count} C/editor comparisons, whole-file reading and shared draft UI tests")


def test_config_ui_differential():
    run_config_ui_differential()


if __name__ == "__main__":
    run_config_ui_differential()
