"""File primitive checks only. No game, deployment or executable fixture."""
import contextlib
import io
import json
import os
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import candidate_trial as trial
import tool_temp


class Trial(unittest.TestCase):
    def setUp(self):
        folder = tool_temp.scratch(prefix="trial_ut_")
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.a = self.root / "a.txt"
        self.b = self.root / "b.txt"
        with trial.locked(self.a, "new") as f:
            trial.persist(f, b"test")
            self.record = {"file": trial.identity(os.fstat(f.fileno())), "plan": {"sha256": trial.sha(b"test")}}

    def test_retired_candidate(self):
        self.assertEqual(set(trial.NAMES), {"hid", "iphlpapi"})
        for action in ("preview", "apply"):
            with patch.object(sys, "argv", ["trial", action, "dbghelp", "--bin", str(trial.BIN)]):
                with self.assertRaisesRegex(ValueError, "withdrawal only"):
                    trial.main()
        with self.assertRaisesRegex(ValueError, "withdrawal only"):
            trial.apply("dbghelp", "", b"", {})

    def test_no_replace(self):
        self.b.write_bytes(b"other")
        with trial.locked(self.a, "move") as f:
            with self.assertRaises(OSError):
                trial.move_new(f, self.b)
            with self.assertRaises(OSError):
                self.a.read_bytes()
        self.assertEqual(self.b.read_bytes(), b"other")
        self.assertEqual(self.a.read_bytes(), b"test")

    def test_identity_survives_move(self):
        with trial.locked(self.root, "dir"), trial.locked(self.a, "move") as f:
            trial.verify(f, self.record)
            trial.move_new(f, self.b)
        with trial.locked(self.b, "read") as f:
            trial.verify(f, self.record)
        self.a.write_bytes(b"test")
        with trial.locked(self.a, "move") as f, self.assertRaises(ValueError):
            trial.verify(f, self.record)
        self.b.write_bytes(b"edit")
        with trial.locked(self.b, "move") as f, self.assertRaises(ValueError):
            trial.verify(f, self.record)

    def test_exact_destination(self):
        for width in range(1, 10):
            dest = self.root / ("测" * width + ".txt")
            with trial.locked(self.a, "move") as f:
                trial.move_new(f, dest)
            self.assertEqual(dest.read_bytes(), b"test")
            self.a = dest

    def test_receipt_recovery(self):
        for fault in ("normal", "interrupted", "corrupt", "replaced", "locked", "archived"):
            lab = self.root / fault
            folder = lab / "Bin"
            folder.mkdir(parents=True)
            engine = folder / "control.txt"
            engine.write_bytes(b"control")
            (folder / "SnowRunner.exe").write_bytes(b"text")
            with (self.subTest(fault=fault), patch.object(trial, "LAB", lab), patch.object(trial, "BIN", folder),
                  patch.object(trial, "stopped"), contextlib.redirect_stdout(io.StringIO())):
                plan = dict(bin=str(folder), directory=trial.identity(folder.stat()), before=trial.snapshot(),
                            entry="hid.dll", sha256=trial.sha(b"text"), engine=str(engine))
                with (patch.object(trial, "plan", return_value={} if fault == "interrupted" else plan),
                      self.assertRaises(ValueError) if fault == "interrupted" else contextlib.nullcontext()):
                    trial.apply("hid", trial.sha(trial.encoded(plan)), b"text", plan)
                receipt, = lab.glob("*.json")
                target = folder / "hid.dll"
                raw = receipt.read_bytes()
                if fault == "archived":
                    receipt.with_suffix(".withdrawn").write_bytes(b"text")
                if fault == "corrupt":
                    receipt.write_bytes(raw[:11])
                if fault == "replaced":
                    target.rename(lab / "keep")
                    target.write_bytes(b"text")
                if fault in ("replaced", "corrupt", "locked"):
                    with (trial.locked(target, "read") if fault == "locked" else contextlib.nullcontext(),
                          self.assertRaises((OSError, ValueError))):
                        trial.withdraw("hid", receipt)
                    self.assertEqual(target.read_bytes(), b"text")
                    if fault == "replaced":
                        continue
                    if fault == "corrupt":
                        receipt.write_bytes(raw)
                trial.withdraw("hid", receipt)
                trial.withdraw("hid", receipt)
                self.assertEqual(trial.snapshot(), plan["before"])

    def test_switch_during_publication(self):
        folder = self.root / "Bin"
        runtime = folder / "SR_Plugin/Runtime"
        runtime.mkdir(parents=True)
        marker = runtime / "SR_Switch.v2"
        engine = folder / "control.txt"
        engine.write_bytes(b"control")
        (folder / "SnowRunner.exe").write_bytes(b"text")
        target = folder / "hid.dll"
        move = trial.move_new

        def racing_move(f, dest):
            if dest == target:
                marker.write_bytes(b"preserve")
            move(f, dest)

        with (patch.object(trial, "LAB", self.root), patch.object(trial, "BIN", folder),
              patch.object(trial, "stopped"), contextlib.redirect_stdout(io.StringIO())):
            plan = dict(bin=str(folder), directory=trial.identity(folder.stat()), before=trial.snapshot(),
                        entry=target.name, sha256=trial.sha(b"text"), engine=str(engine))
            with (patch.object(trial, "plan", return_value=plan), patch.object(trial, "move_new", racing_move),
                  self.assertRaisesRegex(ValueError, "Interrupted rescue")):
                trial.apply("hid", trial.sha(trial.encoded(plan)), b"text", plan)
            self.assertFalse(target.exists())
            self.assertEqual(trial.stage_path().read_bytes(), b"text")
            receipt, = self.root.glob("*.json")
            trial.withdraw("hid", receipt)
            trial.withdraw("hid", receipt)
            self.assertEqual(marker.read_bytes(), b"preserve")
            with self.assertRaises(ValueError):
                trial.check_switch()

    def test_install_binding(self):
        apps = self.root / "steamapps"
        folder = apps / "common/SnowRunner/Sources/Bin"
        folder.mkdir(parents=True)
        (folder / "SnowRunner.exe").write_bytes(b"text")
        manifest = apps / "appmanifest_1465360.acf"
        for value in ("Other", "SnowRunner"):
            manifest.write_text(f'"appid" "1465360"\n"installdir" "{value}"')
            if value == "Other":
                with self.assertRaises(ValueError):
                    trial.steam_install(folder)
            else:
                self.assertEqual(trial.steam_install(folder), folder)
        self.assertEqual(trial.inspect_layout(folder, allow_empty_trial=True)[1], folder / "SR_Plugin/SR_Engine.asi")
        with self.assertRaises(ValueError):
            trial.inspect_layout(folder)

    def test_temporary_engine(self):
        apps = self.root / "steamapps"
        folder = apps / "common/SnowRunner/Sources/Bin"
        folder.mkdir(parents=True)
        (apps / "appmanifest_1465360.acf").write_text('"appid" "1465360"\n"installdir" "SnowRunner"')
        (folder / "SnowRunner.exe").write_bytes(b"text")
        (folder / "steam_api64.dll").write_bytes(b"steam")
        build = self.root / "build"
        build.mkdir()
        files = ("SR_Engine.asi", "winmm.dll", "candidates/hid.dll", "candidates/iphlpapi.dll")
        stamp = dict(gate_complete=True, build_id="test",
                     artifacts={"build/" + name: {"sha256": trial.sha(name.encode())} for name in files})
        (build / ".last_check_pass.json").write_text(json.dumps(stamp))
        with (patch.object(trial, "LAB", self.root), patch.object(trial, "BIN", folder),
              patch.object(trial, "ROOT", self.root), patch.object(trial, "GAME", trial.sha(b"text")),
              patch.object(trial, "compute_build_id", return_value="test"),
              patch.object(trial, "stopped"), contextlib.redirect_stdout(io.StringIO())):
            target = trial.destination("engine")
            data = files[0].encode()
            plan = trial.plan("engine", data)
            self.assertFalse(target.parent.exists())
            trial.apply("engine", trial.sha(trial.encoded(plan)), data, plan)
            receipt, = self.root.glob("*.json")
            other = target.parent / "personal.ini"
            other.write_bytes(b"keep")
            proxy = trial.destination("hid")
            proxy.write_bytes(b"occupied")
            with self.assertRaisesRegex(ValueError, "proxy first"):
                trial.withdraw("engine", receipt)
            proxy.unlink()
            trial.withdraw("engine", receipt)
            trial.withdraw("engine", receipt)
            self.assertFalse(target.exists())
            self.assertEqual(other.read_bytes(), b"keep")

    def test_fail_closed(self):
        with self.assertRaises(OSError), trial.locked(self.a, "new"):
            self.fail()
        with self.assertRaises(OSError), trial.locked(self.b, "read"):
            self.fail()
        for name in ("HID.dll", "DBGHELP.DLL", "iphlpapi.dll", "SR_Hosted.v2", "Runtime/install.pending",
                     "SR_Plugin/Runtime/SR_Switch.v2", "sr_plugin/RUNTIME/sr_switch.V2"):
            with self.assertRaises(ValueError):
                trial.check_layout({name: []}, set())
        with self.assertRaises(ValueError):
            trial.check_layout({"other.dll": ["known"]}, {"known"})


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
