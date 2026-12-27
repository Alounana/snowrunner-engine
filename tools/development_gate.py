"""Domain-scoped inputs, shared .NET builds, and deployment receipts for repository deploy."""
from __future__ import annotations

import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

TOOLS_DIR = Path(__file__).resolve().parent
ROOT = TOOLS_DIR.parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from gen_manifest import compute_build_id  # noqa: E402
import verify_engine as ve  # noqa: E402

CLI = "build/dev-cli/SRDeploy"
UI = ve.DEV_UI_ARTIFACT
ENGINE = "build/SR_Engine.asi"


def digest(path: Path) -> str:
    return ve.sha256_file(path)


def inputs(target: str = "Both", root: Path = ROOT) -> str:
    """Compute a target-scoped deployment input hash (excludes unrelated docs and tests)."""
    hashes = ve.compute_domain_hashes(root)
    norm = target.capitalize()
    keys = ["deploy_cli_build"]
    if norm in ("Engine", "Both"):
        keys.append("engine_build")
    if norm in ("Frontend", "Both"):
        keys.append("frontend_build")
    h = hashlib.sha256()
    for k in keys:
        h.update(f"{k}:{hashes[k]}\n".encode("ascii"))
    return h.hexdigest()


def artifacts(target: str) -> list[str]:
    norm = target.capitalize()
    files = list(ve.DEPLOY_CLI_ARTIFACTS)
    if norm != "Engine":
        files.append(UI)
    if norm != "Frontend":
        files.append(ENGINE)
    return files


def verify_target(target: str, root: Path = ROOT) -> ve.VerificationStatus:
    return ve.verify_deploy_target(target, root=root)


def resolve_verified_artifacts(target: str, root: Path = ROOT) -> dict[str, dict]:
    """Return the verified artifact map from the matching scoped receipt."""
    st = verify_target(target, root=root)
    if not st.ok:
        raise ValueError(f"[{st.code}] {st.message}")
    rec = ve.load_receipt(st.scope, root=root)
    assert rec is not None
    return rec["artifacts"]


def self_test() -> None:
    """Verify receipt scoping, non-clobbering, and tampering detection in an isolated temp root."""
    with tempfile.TemporaryDirectory(prefix="sr_dev_gate_ut_") as tmp:
        fake = Path(tmp)
        (fake / "build/dev-cli").mkdir(parents=True)
        (fake / "build/dev-ui").mkdir(parents=True)
        for rel in (*ve.DEPLOY_CLI_ARTIFACTS, UI, ENGINE):
            p = fake / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(rel.encode("utf-8"))

        base_hashes = {
            "engine_build": "a" * 64,
            "frontend_build": "b" * 64,
            "deploy_cli_build": "c" * 64,
            "ui_tests_build": "d" * 64,
            "installer_scripts": "e" * 64,
            "verify_tests": "f" * 64,
            "docs": "1" * 64,
            "unknown": "0" * 64,
        }
        from unittest.mock import patch

        with patch.object(ve, "compute_domain_hashes", return_value=base_hashes), \
             patch.object(ve, "compute_build_id", return_value="DEADBEEF"), \
             patch.object(ve, "compute_git_state", return_value=("abc1234", False)):
            # 1. Missing receipt fails with missing_receipt
            st = ve.verify_deploy_target("Both", root=fake)
            assert not st.ok and st.code == "missing_receipt", st

            # 2. Record dev_both receipt -> Both/Engine/Frontend all verify OK
            ve.write_receipt(
                "dev_both",
                status="passed",
                domains=("engine_build", "frontend_build", "deploy_cli_build"),
                artifacts=(*ve.DEPLOY_CLI_ARTIFACTS, UI, ENGINE),
                checks_passed={
                    "gate_complete": True,
                    "cppcheck_ran": True,
                    "format_checked": True,
                    "cave_audit_ran": True,
                    "docs_checked": True,
                    "deploy_cli_built": True,
                    "ui_built": True,
                    "contract_tests": True,
                    "program_tests": True,
                },
                include_build_id=True,
                root=fake,
                domain_hashes=base_hashes,
            )
            for t in ("Both", "Engine", "Frontend"):
                assert ve.verify_deploy_target(t, root=fake).ok, t

            # 3. Recording tier2_core does NOT clobber dev_both!
            ve.write_receipt(
                "tier2_core",
                status="passed",
                domains=("engine_build", "docs"),
                artifacts=(ENGINE,),
                checks_passed={"gate_complete": True},
                include_build_id=True,
                root=fake,
                domain_hashes=base_hashes,
            )
            assert ve.verify_deploy_target("Both", root=fake).ok

            # 4. Changing only docs domain does NOT invalidate dev_both!
            docs_changed = {**base_hashes, "docs": "9" * 64}
            with patch.object(ve, "compute_domain_hashes", return_value=docs_changed):
                assert ve.verify_deploy_target("Both", root=fake).ok

            # 5. Changing frontend_build invalidates Both & Frontend, NOT Engine!
            ui_changed = {**base_hashes, "frontend_build": "8" * 64}
            with patch.object(ve, "compute_domain_hashes", return_value=ui_changed):
                st_both = ve.verify_deploy_target("Both", root=fake)
                assert not st_both.ok and st_both.code == "source_changed"
                assert ve.verify_deploy_target("Engine", root=fake).ok

            # 6. Tampering UI artifact invalidates Both, not Engine
            (fake / UI).write_bytes(b"tampered")
            st_tamper = ve.verify_deploy_target("Both", root=fake)
            assert not st_tamper.ok and st_tamper.code == "artifact_changed"
            assert ve.verify_deploy_target("Engine", root=fake).ok
            (fake / UI).write_bytes(UI.encode("utf-8"))

            # 7. Failed receipt must never pass
            ve.write_receipt(
                "dev_both",
                status="failed",
                domains=("engine_build", "frontend_build", "deploy_cli_build"),
                root=fake,
                domain_hashes=base_hashes,
            )
            st_fail = ve.verify_deploy_target("Both", root=fake)
            assert not st_fail.ok and st_fail.code == "failed_receipt"


def build(
    target: str,
    *,
    contract_checked: bool = False,
    gate_checks: dict[str, bool] | None = None,
) -> None:
    self_test()
    norm = target.capitalize()
    scope = f"dev_{norm.lower()}"
    before_hashes = ve.compute_domain_hashes(ROOT)
    req_domains = ["deploy_cli_build"]
    if norm in ("Engine", "Both"):
        req_domains.append("engine_build")
    if norm in ("Frontend", "Both"):
        req_domains.append("frontend_build")

    # Mark scope failed before mutating outputs so interrupted runs cannot pass.
    ve.write_receipt(
        scope,
        status="failed",
        domains=req_domains,
        build_params={"target": norm},
        include_build_id=(norm in ("Engine", "Both")),
        root=ROOT,
        domain_hashes=before_hashes,
    )

    if not contract_checked:
        rc, out, timeout_rep = ve.run_bounded(
            [sys.executable, "-W", "error", "tools/test_config_contract.py"],
            case_name="dev_gate_contract_py",
            timeout_sec=60,
            cwd=ROOT,
        )
        if out.strip():
            print(out, end="" if out.endswith("\n") else "\n")
        if rc != 0:
            raise RuntimeError(f"test_config_contract.py failed (rc={rc}, timeout={timeout_rep})")

    tests_info = ve.ensure_dotnet_profile("tests-debug", root=ROOT)
    print(f"[DOTNET] tests-debug ({'REUSE' if tests_info['reused'] else 'BUILD'}) -> {tests_info['primary']}")
    tests_dll = tests_info["primary"]

    for test_case, flag_args in (
        ("dev_gate_contract_test", ["dotnet", tests_dll, "--contract-test", ENGINE]),
        ("dev_gate_program_test", ["dotnet", tests_dll, "--program-test"]),
    ):
        rc, out, timeout_rep = ve.run_bounded(flag_args, case_name=test_case, timeout_sec=90, cwd=ROOT)
        if out.strip():
            print(out, end="" if out.endswith("\n") else "\n")
        if rc != 0:
            raise RuntimeError(f"{test_case} failed (rc={rc}, timeout={timeout_rep})")

    cli_info = ve.ensure_dotnet_profile("deploy-release", root=ROOT)
    print(f"[DOTNET] deploy-release ({'REUSE' if cli_info['reused'] else 'BUILD'}) -> {cli_info['primary']}")

    if norm != "Engine":
        ui_info = ve.ensure_dotnet_profile("dev-ui-singlefile", root=ROOT)
        print(f"[DOTNET] dev-ui-singlefile ({'REUSE' if ui_info['reused'] else 'BUILD'}) -> {ui_info['primary']}")

    after_hashes = ve.compute_domain_hashes(ROOT)
    changed = [d for d in req_domains if after_hashes[d] != before_hashes[d]]
    if changed:
        raise RuntimeError(f"Deployment inputs changed during gate: {', '.join(changed)}")

    checks = dict(gate_checks or {})
    checks.update({
        "deploy_cli_built": True,
        "ui_built": norm != "Engine",
        "contract_tests": True,
        "program_tests": True,
    })
    rec = ve.write_receipt(
        scope,
        status="passed",
        domains=req_domains,
        artifacts=artifacts(norm),
        build_params={"target": norm},
        checks_passed=checks,
        include_build_id=(norm in ("Engine", "Both")),
        root=ROOT,
        domain_hashes=after_hashes,
    )
    print(f"[RECEIPT] Recorded {scope} (build={rec['build_id'] or '-'}, dirty={rec['git_dirty']})")


def _main() -> int:
    if len(sys.argv) < 2:
        return 2
    cmd = sys.argv[1]
    if cmd == "--self-test":
        self_test()
        print("PASS: development_gate self-test")
        return 0
    if cmd == "inputs":
        target = sys.argv[2] if len(sys.argv) >= 3 else "Both"
        print(inputs(target))
        return 0
    if cmd == "build":
        target = sys.argv[2]
        rest = sys.argv[3:]
        contract_checked = "--after-pack-self-test" in rest
        gate_checks = {
            "gate_complete": "--gate-complete" in rest,
            "cppcheck_ran": "--cppcheck" in rest,
            "format_checked": "--format" in rest,
            "cave_audit_ran": "--cave" in rest,
            "docs_checked": "--docs" in rest,
        }
        # If invoked directly without gate flags (legacy call), preserve backward default
        if not any(f.startswith("--gate-") or f in ("--cppcheck", "--format", "--cave", "--docs") for f in rest):
            gate_checks = {k: True for k in gate_checks}
        build(target, contract_checked=contract_checked, gate_checks=gate_checks)
        return 0
    if cmd == "verify":
        target = sys.argv[2]
        st = verify_target(target)
        if not st.ok:
            print(f"[GATE] [{st.code}] {st.message}")
            for d in st.details:
                print(f"[GATE]   {d}")
            for r in st.recommended:
                print(f"[GATE]   Run: {r}")
            return 1
        return 0
    if cmd == "artifact-hashes":
        target = sys.argv[2]
        arts = resolve_verified_artifacts(target)
        engine = "-" if target.capitalize() == "Frontend" else arts[ENGINE]["sha256"]
        front = "-" if target.capitalize() == "Engine" else arts[UI]["sha256"]
        print(json.dumps({"engine": engine, "frontend": front}))
        return 0
    return 2


if __name__ == "__main__":
    sys.exit(_main())
