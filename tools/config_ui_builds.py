"""Validate current engine identity against the source and build manifest."""
import json
import re
from pathlib import Path

from gen_manifest import compute_build_id

ROOT = Path(__file__).resolve().parents[1]


STANDALONE = ("240Hz.asi", "SR_Tweaks.asi", "SR_Coop.asi")
BINARIES = ("SR_Engine.asi", "winmm.dll", *STANDALONE)


ALTERNATIVES = ("candidates/hid.dll", "candidates/iphlpapi.dll")


def current_binaries(root, artifacts=None):
    """Current files only, from the gate stamp or the matching build manifest."""
    if artifacts is None:
        manifest = (root / "BUILD_MANIFEST.md").read_text(encoding="utf-8")
        artifacts = {path: {"sha256": sha} for path, sha in re.findall(
            r"^\| `(build/[^`]+)` \| [^|]+ \| `([A-F0-9]{64})` \|", manifest, re.M)}
    current = {name: artifacts["build/" + name]["sha256"].upper() for name in (*BINARIES, *ALTERNATIVES)}
    if len(set(current.values())) != len(current) or any(
            not re.fullmatch("[0-9A-F]{64}", h) for h in current.values()):
        raise ValueError("invalid or ambiguous current binary identity")
    return current


def conflict_binaries(root):
    """Deny only. Never use these fingerprints for ownership or configuration."""
    rows = json.loads((root / "tools/config_ui/catalog/install_binaries.json").read_text(encoding="utf-8"))
    blocked = {}
    if not rows:
        raise ValueError("missing conflict evidence")
    for row in rows:
        if set(row["files"]) != set(BINARIES) or not re.fullmatch("[0-9a-f]{40}", row["commit"]):
            raise ValueError("incomplete conflict evidence")
        for name, digest in row["files"].items():
            if not re.fullmatch("[0-9A-F]{64}", digest) or blocked.setdefault(digest, name) != name:
                raise ValueError("invalid or ambiguous conflict evidence")
    return blocked


def identity(root):
    manifest = (root / "BUILD_MANIFEST.md").read_text(encoding="utf-8")
    builds = re.findall(r"`SR_BUILD_ID = ([A-F0-9]{8})`", manifest)
    hashes = re.findall(r"^\| `build/SR_Engine\.asi` \| [^|]+ \| `([A-F0-9]{64})`", manifest, re.M)
    if builds != [compute_build_id(root)] or len(hashes) != 1:
        raise ValueError("engine manifest out of sync with source/schema")
    return dict(Build=builds[0], Sha256=hashes[0])
