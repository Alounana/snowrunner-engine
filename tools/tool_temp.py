"""Small tool fixtures use build/tmp. Large data stays beside its archive."""
import json
import os
from pathlib import Path
import tempfile


def project_temp() -> Path:
    config = Path(__file__).resolve().with_name("zig_dirs.json")
    path = config.parent.parent / json.loads(config.read_text(encoding="utf-8"))["temp"]
    path.mkdir(parents=True, exist_ok=True)
    return path


def scratch(*, prefix="sr_"):
    try:
        return tempfile.TemporaryDirectory(dir=project_temp(), prefix=prefix)
    except PermissionError:
        # A read-only checkout can still run diagnostics using the user's temp.
        return tempfile.TemporaryDirectory(prefix=prefix)


def child_env(directory=None, *, base=None):
    env = (os.environ if base is None else base).copy()
    path = project_temp() if directory is None else Path(directory).resolve()
    env["TMPDIR"] = env["TMP"] = env["TEMP"] = str(path)
    return env
