"""Pure metadata tests. No installed files, native builds or package needed."""
from unittest.mock import patch

import export_config_ui as ui


def check_contract():
    with patch.object(ui, "current_binaries", side_effect=AssertionError), \
            patch.object(ui, "identity", side_effect=AssertionError):
        catalog = ui.export()
    files = catalog["Files"]
    baseline = catalog["Contract"]
    assert baseline["Rescue"] == 4 and baseline["Ipc"] == 1 and len(baseline["TrialSchema"]) == 64
    assert not catalog["Current"]["Sha256"] and not catalog["Standalone"]
    schema, field = next((s, f) for s in files.values() for f in s["Fields"].values()
                         if f["Unit"] == "枚举")
    expected = baseline["Files"][schema["Name"]][field["Key"]]
    for key, replacement in (("Unit", "rpm"), ("Kind", "bool"), ("Max", field["Max"] - 1),
                             ("Options", {"another meaning": 1})):
        with patch.dict(field, {key: replacement}):
            assert ui.contract(files)["TrialSchema"] != baseline["TrialSchema"]
            assert ui.contract(files)["Files"][schema["Name"]][field["Key"]] != expected
    with patch.dict(field, Effect="only display text", Page=100):
        assert ui.contract(files) == baseline
    with patch.object(ui, "current_binaries", return_value={"SR_Engine.asi": "invalid"}), \
            patch.object(ui.Path, "read_bytes", return_value=b"unmatched"):
        try:
            ui.export(release=True)
        except ValueError as error:
            assert "binary does not match" in str(error)
        else:
            raise AssertionError("accepted a stale package")


def test_config_contract():
    check_contract()


def test_i18n_and_english_ini_parity():
    import pathlib
    import i18n_config_ui
    from gen_cfg import build_default_ini_bytes, diff_ini_against_schema, resolve_ini_jobs

    assert i18n_config_ui.check_parity() == 0
    root = pathlib.Path(__file__).resolve().parents[1]
    for schema, name in resolve_ini_jobs(root, None, "."):
        en_bytes = build_default_ini_bytes(schema, lang="en", repo_root=root)
        diff = diff_ini_against_schema(schema, name, en_bytes)
        assert not diff["missing"] and not diff["unknown"] and not diff["customized"], f"EN INI drift in {name}: {diff}"


if __name__ == "__main__":
    check_contract()
    test_i18n_and_english_ini_parity()
