"""Project-local Zig paths shared with init_zig_env.ps1."""

import json
import os
from pathlib import Path


def zig_environment(*, create: bool) -> dict[str, str]:
    config = Path(__file__).resolve().with_name("zig_dirs.json")
    root = config.parent.parent
    dirs = {key: root / value for key, value in json.loads(config.read_text(encoding="utf-8")).items()}
    if create:
        for path in dirs.values():
            path.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    env["TMPDIR"] = env["TMP"] = env["TEMP"] = str(dirs["temp"])
    env["ZIG_GLOBAL_CACHE_DIR"] = str(dirs["global_cache"])
    env["ZIG_LOCAL_CACHE_DIR"] = str(dirs["local_cache"])
    return env
