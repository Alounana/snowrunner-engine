"""Development-only single-entry trials in a verified Steam installation. Never launch a game."""
import argparse
import ctypes as ct
from contextlib import ExitStack, contextmanager
import hashlib
import json
import msvcrt
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import uuid

from deploy_guard import inspect_layout, plain, unique_fields, has_section
from game_bin import resolve_game_bin, validate_bin
from gen_candidate_exports import CANDIDATE_DLLS, read_export_table, resolve_system_dll
from gen_manifest import compute_build_id

ROOT = Path(__file__).resolve().parents[1]
LEGACY = ROOT / "build/candidate-lab"
LAB = ROOT / "build/candidate-trials"
BIN = None
NAMES = tuple(CANDIDATE_DLLS)
WITHDRAW_ONLY = ("dbghelp",)
GAME = "66d28e2fe125ce0325a5e5d45bfd8dc34af3c7004839ba6d975113e96939e710"
K = ct.WinDLL("kernel32", use_last_error=True)
K.CreateFileW.restype = ct.c_void_p
K.CreateFileW.argtypes = (ct.c_wchar_p, ct.c_uint, ct.c_uint, ct.c_void_p, ct.c_uint, ct.c_uint, ct.c_void_p)
K.SetFileInformationByHandle.argtypes = (ct.c_void_p, ct.c_int, ct.c_void_p, ct.c_uint)
K.CloseHandle.argtypes = (ct.c_void_p,)


def require(ok, reason):
    if not ok:
        raise ValueError(str(reason))


def sha(data):
    return hashlib.sha256(data).hexdigest()


def encoded(obj):
    return json.dumps(obj, sort_keys=True, separators=(",", ":")).encode()


def identity(s):
    require(s.st_ino and not s.st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT, "Invalid ID or link")
    return [s.st_dev, s.st_ino, s.st_birthtime_ns if hasattr(s, "st_birthtime_ns") else s.st_ctime_ns]


@contextmanager
def locked(path, mode):
    # Pin directories against rename. A mutable file is exclusively held through verification and move.
    directory = mode == "dir"
    creating = mode == "new"
    access = {"dir": 0x80, "read": 0x80000000, "new": 0xC0010000, "move": 0x80010000}[mode]
    handle = K.CreateFileW(str(path), access, 3 if directory else (1 if mode == "read" else 0),
                           None, 1 if creating else 3, 0x02200000, None)
    if handle == ct.c_void_p(-1).value:
        raise OSError(f"{path}: {ct.WinError(ct.get_last_error())}")
    try:
        if directory:
            require(plain(path, True), path)
            yield
        else:
            fd = msvcrt.open_osfhandle(handle, os.O_BINARY | (os.O_RDWR if creating else os.O_RDONLY))
            handle = None
            with os.fdopen(fd, "r+b" if creating else "rb") as f:
                info = os.fstat(fd)
                require(stat.S_ISREG(info.st_mode) and info.st_nlink == 1, path)
                identity(info)
                yield f
    finally:
        if handle is not None:
            K.CloseHandle(handle)


def move_new(f, destination):
    # FILE_RENAME_INFO, ReplaceIfExists=FALSE. No second lookup of the source by name.
    raw = str(destination).encode("utf-16-le")

    # Keep an explicit trailing WCHAR even when alignment leaves no spare padding.
    class Rename(ct.Structure):
        _fields_ = [("flags", ct.c_uint), ("root", ct.c_void_p), ("size", ct.c_uint),
                    ("name", ct.c_char * (len(raw) + 2))]

    record = Rename(0, None, len(raw))
    ct.memmove(ct.addressof(record) + Rename.name.offset, raw, len(raw))
    if not K.SetFileInformationByHandle(msvcrt.get_osfhandle(f.fileno()), 3, ct.byref(record), ct.sizeof(record)):
        raise ct.WinError(ct.get_last_error())


def persist(f, data):
    require(f.write(data) == len(data), "Short write")
    f.flush()
    os.fsync(f.fileno())
    f.seek(0)
    require(f.read() == data, "Readback mismatch")


def stopped():
    ps = Path(os.environ["SystemRoot"]) / "System32/WindowsPowerShell/v1.0/powershell.exe"
    subprocess.run([str(ps), "-NoProfile", "-NonInteractive", "-Command",
                    "$ErrorActionPreference='Stop'; if (Get-Process | Where-Object ProcessName -eq SnowRunner) {exit 1}"],
                   check=True)


def stage_path():
    return LAB / "trial.part" if BIN == LEGACY / "Bin" else BIN / ".sr-trial.part"


def destination(candidate):
    return BIN / "SR_Plugin/SR_Engine.asi" if candidate == "engine" else BIN / (candidate + ".dll")


def steam_install(folder):
    folder = validate_bin(folder)
    require(len(folder.parents) >= 4 and folder.parent.name.lower() == "sources" and folder.name.lower() == "bin"
            and folder.parents[2].name.lower() == "common" and folder.parents[3].name.lower() == "steamapps",
            f"Select the installed Steam Sources/Bin: {folder}")
    manifest = folder.parents[3] / "appmanifest_1465360.acf"
    require(plain(manifest), f"Missing Steam installation manifest: {manifest}")
    text = manifest.read_text(encoding="utf-8-sig")
    for field, value in (("appid", "1465360"), ("installdir", folder.parents[1].name)):
        values = re.findall(r'(?im)^\s*"' + field + r'"\s+"([^"]+)"\s*$', text)
        require(len(values) == 1 and values[0].lower() == value.lower(), f"Check {field} in {manifest}")
    return folder


def snapshot(ignore=None):
    rows = {}
    for base, dirs, files in os.walk(BIN, onerror=raise_error):
        for name in sorted(dirs + files):
            p = Path(base) / name
            if ignore and name == ignore.name and p.parent == ignore.parent:
                continue
            s = p.lstat()
            key = p.relative_to(BIN).as_posix()
            require(not s.st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT, p)
            row = [identity(s), s.st_file_attributes, s.st_size, s.st_mtime_ns]
            if not stat.S_ISDIR(s.st_mode):
                require(stat.S_ISREG(s.st_mode), p)
                with locked(p, "read") as f:
                    row.append(hashlib.file_digest(f, "sha256").hexdigest())
            rows[key] = row
    return rows


def raise_error(exc):
    raise exc


def check_layout(rows, fingerprints):
    for key, row in rows.items():
        name = key.lower()
        if "/" not in name:
            require(name not in {n + ".dll" for n in NAMES + WITHDRAW_ONLY} | {"sr_hosted.v2", "powrprof.dll"},
                    f"Occupied or hosted: {key}")
            if name.endswith((".dll", ".asi")):
                require(row[-1] not in fingerprints, f"Existing project proxy: {key}")
                if name in ("winmm.dll", "version.dll", "dinput8.dll"):
                    require("SR_Engine.asi".encode("utf-16-le") not in (BIN / key).read_bytes(),
                            f"Check possible project proxy: {key}")
        require(not name.endswith(".pending"), f"Pending: {key}")
        require(name != "sr_plugin/runtime/sr_switch.v2", f"Interrupted rescue switch: {key}")


def shared_exports(table):
    # Names can change ordinal across Windows versions. Only unnamed slots use the ordinal as identity.
    groups = {}
    for slot in table.slots:
        if slot.alias_group:
            groups.setdefault(slot.alias_group, set()).add(slot.name or slot.ordinal)
    return {frozenset(group) for group in groups.values()}


def check_switch():
    require(not plain(BIN / "SR_Hosted.v2"), "Hosted layout. No independent trial")
    runtime = BIN / "SR_Plugin/Runtime"
    if plain(runtime, True):
        for marker in ("SR_Engine.disabled", "removed.json", "SR_Defaults.v2"):
            require(not plain(runtime / marker), f"Inactive or rescue state: {runtime / marker}")
        require(not any(p.suffix.lower() == ".pending" for p in runtime.iterdir()), f"Pending: {runtime}")
        require(not plain(runtime / "SR_Switch.v2"), f"Interrupted rescue switch: {runtime}")


def plan(candidate, data, staging=False):
    steam_install(BIN)
    require(plain(BIN / "steam_api64.dll") and plain(BIN / "SnowRunner.exe"), "Need Steam installation")
    require(not plain(BIN / "SR_Hosted.v2"), "Hosted layout. No independent trial")
    adding = candidate == "engine"
    home, engine = inspect_layout(BIN, allow_empty_trial=True)
    require(home == BIN / "SR_Plugin" and engine == destination("engine"), f"Check engine location: {engine}")
    if adding:
        if plain(home / "Runtime", True):
            require(not any(plain(home / "Runtime" / n) for n in ("layout.json", "installed.json")),
                    "Existing installation missing its engine. Review recovery before trial")
        require(not plain(engine), f"Engine already present: {engine}")
    else:
        require(plain(engine), "No control engine. Preview -Trial engine -DryRun first")
        require(has_section(engine), f"Check engine declaration: {engine}")
    stamp = json.loads((ROOT / "build/.last_check_pass.json").read_bytes(), object_pairs_hook=unique_fields)
    require(stamp["gate_complete"] is True and stamp["build_id"] == compute_build_id(ROOT), "Run full check.ps1")
    artifacts = stamp["artifacts"]
    hashes = {n: artifacts[f"build/candidates/{n}.dll"]["sha256"].lower() for n in NAMES}
    engine_hash = artifacts["build/SR_Engine.asi"]["sha256"].lower()
    require(sha(data) == (engine_hash if adding else hashes[candidate]), "Trial file differs from gate")
    if not adding:
        source = ROOT / f"build/candidates/{candidate}.dll"
        require(shared_exports(read_export_table(source)) == shared_exports(read_export_table(resolve_system_dll(candidate))),
                "System export aliases changed. Rebuild this candidate and rerun checks")
    check_switch()
    rows = snapshot(stage_path() if staging else None)
    by_path = {BIN / key: row for key, row in rows.items()}
    require(len(by_path) == len(rows), "Ambiguous case-sensitive paths")
    require(by_path[BIN / "SnowRunner.exe"][-1] == GAME, "Unsupported C1 baseline")
    check_layout(rows, set(hashes.values()) | {artifacts["build/winmm.dll"]["sha256"].lower()})
    require(adding or by_path[engine][-1] == engine_hash,
            "Trial requires the gated engine as control")
    return {"bin": str(BIN), "directory": identity(BIN.stat()), "before": rows,
            "entry": destination(candidate).relative_to(BIN).as_posix(), "sha256": sha(data), "engine": str(engine)}


def apply(candidate, expected, data, original):
    require(candidate in (*NAMES, "engine"), "Retired candidate: withdrawal only")
    require(expected == sha(encoded(original)), "Preview changed. Review a fresh plan")
    require(original["entry"] == destination(candidate).relative_to(BIN).as_posix()
            and original["sha256"] == sha(data), "Wrong trial file")
    stopped()
    stage = stage_path()
    receipt = LAB / (uuid.uuid4().hex + ".json")
    print("Evidence:", receipt, "stage:", stage, flush=True)
    with ExitStack() as stack:
        stack.enter_context(locked(BIN / "SnowRunner.exe", "read"))
        if candidate != "engine":
            stack.enter_context(locked(Path(original["engine"]), "read"))
        f = stack.enter_context(locked(stage, "new"))
        persist(f, data)
        record = {"plan": original, "file": identity(os.fstat(f.fileno())), "receipt": receipt.name}
        with locked(receipt, "new") as log:
            persist(log, encoded({"record": record, "checksum": sha(encoded(record))}))
            stopped()
            require(plan(candidate, data, staging=True) == original, "Changed during staging. Keep evidence and withdraw")
            if candidate == "engine" and not any(k.lower() == "sr_plugin" for k in original["before"]):
                (BIN / "SR_Plugin").mkdir()
                stack.enter_context(locked(BIN / "SR_Plugin", "dir"))
            stopped()
            require(not any(plain(destination(n)) for n in NAMES + WITHDRAW_ONLY), "Entry occupied during staging")
            check_switch()
            move_new(f, BIN / original["entry"])
            try:
                check_switch()
                stopped()
            except (OSError, ValueError, subprocess.CalledProcessError):
                # Still exclusively pinned. Put only this file back, without replacing a new stage.
                move_new(f, stage)
                raise
    with locked(BIN / original["entry"], "read") as placed:
        verify(placed, record)
    print("Published", BIN / original["entry"])


def retain_copy(source, archive, record):
    # The checkout and Steam may be on different volumes. Commit the verified
    # bytes before marking the still-exclusive, identity-checked source for deletion.
    if not plain(archive):
        temp = archive.with_name(uuid.uuid4().hex + ".part")
        print("Archiving through:", temp, flush=True)
        source.seek(0)
        with locked(temp, "new") as out:
            persist(out, source.read())
            move_new(out, archive)
    with locked(archive, "read") as saved:
        require(hashlib.file_digest(saved, "sha256").hexdigest() == record["plan"]["sha256"],
                f"Archive mismatch: {archive}")
        source.seek(0)
        verify(source, record)
        stopped()
        delete = ct.c_ubyte(1)
        if not K.SetFileInformationByHandle(msvcrt.get_osfhandle(source.fileno()), 4, ct.byref(delete), 1):
            raise ct.WinError(ct.get_last_error())


def withdraw(candidate, receipt):
    require(receipt.parent == LAB and receipt.suffix == ".json" and uuid.UUID(receipt.stem).hex == receipt.stem,
            f"Select original trial receipt under {LAB}")
    with locked(receipt, "read") as log:
        obj = json.loads(log.read(), object_pairs_hook=unique_fields)
        r = obj["record"]
        p = r["plan"]
        require(obj["checksum"] == sha(encoded(r)) and receipt.name == r["receipt"] and
                Path(p["bin"]) == BIN and p["directory"] == identity(BIN.stat()) and
                p["entry"] == destination(candidate).relative_to(BIN).as_posix(), "Wrong receipt, directory or candidate")
        target = BIN / p["entry"]
        stage = stage_path()
        archive = receipt.with_suffix(".withdrawn")
        paths = [x for x in (target, stage) if plain(x)]
        if not paths and plain(archive):
            with locked(archive, "read") as f:
                require(hashlib.file_digest(f, "sha256").hexdigest() == p["sha256"], "Archive changed")
            print("Already withdrawn:", archive)
        else:
            require(len(paths) == 1, f"Ambiguous or missing: {target}, {stage}")
            if candidate == "engine" and paths[0] == target:
                require(not any(plain(destination(n)) for n in NAMES), "Withdraw trial proxy first")
            stopped()
            with locked(paths[0], "move") as f:
                verify(f, r)
                if BIN == LEGACY / "Bin":
                    stopped()
                    move_new(f, archive)
                else:
                    retain_copy(f, archive, r)
            require(not plain(target) and not plain(stage), "New file after withdrawal. Retain and inspect")
            print("Retained outside Bin:", archive)
        after = snapshot()
        print("Differences from baseline:", sorted(k for k in after.keys() | p["before"].keys()
                                                  if after.get(k) != p["before"].get(k)))


def verify(f, record):
    info = os.fstat(f.fileno())
    require(info.st_nlink == 1 and identity(info) == record["file"] and
            hashlib.file_digest(f, "sha256").hexdigest() == record["plan"]["sha256"],
            "File replaced or changed. Retain for inspection")


def main():
    global BIN, LAB
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("preview", "apply", "withdraw"))
    parser.add_argument("candidate", choices=NAMES + WITHDRAW_ONLY + ("engine",), help="engine, hid or iphlpapi (dbghelp: withdrawal only)")
    parser.add_argument("--bin", type=Path)
    parser.add_argument("--expected")
    parser.add_argument("--receipt", type=Path)
    a = parser.parse_args()
    require(a.action == "withdraw" or a.candidate in (*NAMES, "engine"), "Retired candidate: withdrawal only")
    withdrawing = a.action == "withdraw"
    BIN = Path(os.path.abspath(a.bin)) if withdrawing and a.bin else resolve_game_bin(a.bin)
    LAB = LEGACY if withdrawing and BIN == LEGACY / "Bin" else ROOT / "build/candidate-trials"
    print("Bin:", BIN, "Receipts:", LAB, flush=True)
    with ExitStack() as stack:
        for folder in (*reversed(BIN.parents), BIN, ROOT / "build"):
            stack.enter_context(locked(folder, "dir"))
        have_lab = plain(LAB, True)
        if have_lab:
            stack.enter_context(locked(LAB, "dir"))
        elif withdrawing:
            raise ValueError(f"Missing receipts: {LAB}")
        if (not withdrawing or a.candidate == "engine") and plain(BIN / "SR_Plugin", True):
            stack.enter_context(locked(BIN / "SR_Plugin", "dir"))
        if withdrawing:
            require(a.receipt and not a.expected, f"Need --receipt from {LAB}")
            withdraw(a.candidate, a.receipt.absolute())
            return
        require(not a.receipt and bool(a.expected) == (a.action == "apply"), "Only apply requires --expected")
        steam_install(BIN)
        require(not plain(stage_path()), "Unfinished stage. Inspect receipt before retry")
        if a.candidate == "engine":
            source = ROOT / "build/SR_Engine.asi"
            require(has_section(source), f"Check engine declaration: {source}")
        else:
            source = ROOT / f"build/candidates/{a.candidate}.dll"
            stack.enter_context(locked(source.parent, "dir"))
        data = stack.enter_context(locked(source, "read")).read()
        original = plan(a.candidate, data)
        print("Trial file:", BIN / original["entry"], sha(data), "Engine:", original["engine"])
        if a.candidate == "engine" and not plain(BIN / "SR_Plugin", True):
            print("Will create SR_Plugin. Withdrawal retains the directory and any runtime data.")
        print("Expected:", sha(encoded(original)))
        if a.action == "apply":
            require(a.expected == sha(encoded(original)), "Preview changed. Review a fresh plan")
            stopped()
            if not have_lab:
                LAB.mkdir()
                stack.enter_context(locked(LAB, "dir"))
            apply(a.candidate, a.expected, data, original)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, TypeError, subprocess.CalledProcessError) as exc:
        locations = f" Inspect {BIN} and {LAB} receipts/part." if BIN else ""
        sys.exit(f"STOP: {exc}.{locations} Preserve uncertain files.")
