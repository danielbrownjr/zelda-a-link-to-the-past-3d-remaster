#!/usr/bin/env python3
"""Run desktop regressions with temporary, ROM-free inputs."""
import argparse
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib


def run(args, work, env, expected=0, diagnostic=None):
    print("$", " ".join(str(arg) for arg in args), flush=True)
    result = subprocess.run(args, cwd=work, env=env, capture_output=True, text=True, timeout=180)
    output = result.stdout + result.stderr
    print(output, end="", flush=True)
    if result.returncode != expected or (diagnostic and diagnostic not in output):
        raise RuntimeError(f"expected status {expected} and {diagnostic!r}, got {result.returncode}")
    if "runtime error:" in output or "ERROR: AddressSanitizer" in output:
        raise RuntimeError("sanitizer reported a failure")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("harness", type=Path)
    parser.add_argument("game", type=Path)
    parser.add_argument("--suite", choices=("all", "native", "terrain"), default="all")
    args = parser.parse_args()
    harness, game = args.harness.resolve(), args.game.resolve()
    env = os.environ | {"SDL_AUDIODRIVER": "dummy", "LIBGL_ALWAYS_SOFTWARE": "1"}
    shader = Path(__file__).resolve().parent / "passthrough.glsl"
    with tempfile.TemporaryDirectory(prefix="hyrule-regression-") as directory:
        work = Path(directory)
        (work / "saves").mkdir()
        if args.suite != "terrain":
            payload = b"abc"
            # BPS1, size 3 to size 3, no metadata, one ordinary SourceRead command.
            patch = b"BPS1\x83\x83\x80\x88" + struct.pack("<II", zlib.crc32(payload), zlib.crc32(payload))
            (work / "copy.bps").write_bytes(patch + struct.pack("<I", zlib.crc32(patch)))
            run([harness, "native"], work, env)
            run([harness, "persistence"], work, env)
            file_path = work / "zelda3_assets.dat"
            before = file_path.read_bytes()
            run([game, "--config", "/dev/null", "--prepare"], work, env, 1, "Move it to a backup name")
            run([game, "--config", "/dev/null"], work, env, 1, "Move it to a backup name")
            if file_path.read_bytes() != before:
                raise RuntimeError("invalid asset file was changed")
            file_path.unlink()
            wrong_rom = work / "Synthetic Müller.sfc"
            wrong_rom.write_bytes(bytes(1048576))
            run([game, "--config", "/dev/null", "--prepare", f"--game={wrong_rom}"], work,
                env, 1, "wrong-input game This is not the USA version")
        if args.suite != "native":
            run([harness, "terrain"], work, env)
            run([harness, "terrain-edge"], work, env)
        if args.suite == "all":
            run([harness, "room"], work, env)
            gl = env | {"SDL_VIDEODRIVER": "offscreen"}
            for case in ("viewport", "shader", "effect"):
                run([harness, case, shader], work, gl)
            run([harness, "shader-init"], work, gl, diagnostic="HD-2D")
            run([harness, "unsupported"], work, gl | {"MESA_GL_VERSION_OVERRIDE": "3.1"},
                diagnostic="Could not create the OpenGL 3.3 context")


if __name__ == "__main__":
    main()
