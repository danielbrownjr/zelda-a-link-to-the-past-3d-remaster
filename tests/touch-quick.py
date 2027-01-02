"""Compare real recorder files in isolated, synthetic profiles."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

env = dict(os.environ, SDL_VIDEODRIVER="offscreen", LIBGL_ALWAYS_SOFTWARE="1",
           LP_NUM_THREADS="1", MESA_GLES_VERSION_OVERRIDE="3.0",
           POCKET_TOUCH_ASSETS=str(Path("android/app/src/main/assets/touch").resolve()))
baseline = None
for mode in ("quick-draw", "quick-draw-gl", "gles-quick-draw-gl"):
    for number, name in enumerate(("physical", "gesture", "tap", "invisible-gesture", "invisible-tap")):
        with tempfile.TemporaryDirectory() as profile:
            (Path(profile) / "saves").mkdir()
            run_env = dict(env, TOUCH_STYLE=str(number), HOME=profile)
            # Vary glibc allocation fill between headless runs. The entire
            # serialized container, including legacy padding, must match.
            if mode == "quick-draw":
                run_env["MALLOC_PERTURB_"] = str(41 + number)
            if mode.startswith("gles"):
                run_env["TOUCH_ES"] = "1"
            proc = subprocess.run([sys.argv[1], mode], cwd=profile, env=run_env,
                                  text=True, stdout=subprocess.PIPE)
            trace = [line for line in proc.stdout.splitlines() if line.startswith("TRACE ")]
            if proc.returncode or len(trace) != 24 or "PASS actual recorder" not in proc.stdout:
                raise RuntimeError(f"{name} {mode} failed ({proc.returncode})\n{proc.stdout}")
            data = (Path(profile) / "saves/save28.sav").read_bytes()
            if baseline is None:
                baseline = trace, data
            if trace != baseline[0] or not data or data != baseline[1]:
                raise RuntimeError(f"{name} {mode} divergence, trace equal={trace == baseline[0]}")
            print("PASS", mode, name, "24 steps + replay", len(data), hashlib.sha256(data).hexdigest())
