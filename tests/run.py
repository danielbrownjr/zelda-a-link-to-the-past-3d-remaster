#!/usr/bin/env python3
"""Run desktop regressions with temporary, ROM-free inputs."""
import argparse
import os
from pathlib import Path
import runpy
import stat
import struct
import subprocess
import tempfile
from unittest.mock import patch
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
    return result.stdout


def test_launcher(game, work, env):
    asset = work / "zelda3_assets.dat"
    ready = (work / "synthetic-good-assets.dat").read_bytes()
    damaged = asset.read_bytes()
    wrong_rom = work / "Synthetic Müller.sfc"
    wrong_rom.write_bytes(bytes(1048576))
    command = [game, "--config", "/dev/null", "--prepare"]
    run([game, "--config", "/dev/null"], work, env, 1, "Move it to a backup name")
    for previous in (damaged, b"?" + ready[1:]):
        asset.write_bytes(previous)
        output = run(command + [f"--game={wrong_rom}"], work, env, 1)
        if not output.startswith("wrong-input game This is not the USA version"):
            raise RuntimeError("launcher did not reject the synthetic ROM through its stdout protocol")
        run(command, work, env, 1, "is needed to set up the game")
        run(command + ["--unknown"], work, env, 2, "Unknown: --unknown")
        if asset.read_bytes() != previous:
            raise RuntimeError("failed launcher preparation changed the previous asset file")
    asset.write_bytes(ready)
    run(command, work, env, 0, "progress 1 Already built")
    if asset.read_bytes() != ready:
        raise RuntimeError("launcher changed its already valid asset file")
    print("PASS launcher recovery protocol and previous asset preservation", flush=True)


def test_python_permissions(work):
    sources = Path(__file__).resolve().parents[1]
    write_file = runpy.run_path(str(sources / "assets" / "util.py"))["write_file_atomically"]
    target = work / "python-atomic"
    previous_mask = os.umask(0o027)
    try:
        write_file(target, b"first")
        if stat.S_IMODE(target.stat().st_mode) != 0o640:
            raise RuntimeError("new Python asset file did not honor umask")
        target.chmod(0o664)
        write_file(target, b"second")
        if stat.S_IMODE(target.stat().st_mode) != 0o664:
            raise RuntimeError("asset replacement did not preserve permissions")
    finally:
        os.umask(previous_mask)
    with patch.object(os, "replace", side_effect=PermissionError("synthetic publication failure")):
        try:
            write_file(target, b"failed")
        except PermissionError:
            pass
        else:
            raise RuntimeError("Python publication unexpectedly succeeded")
    if stat.S_IMODE(target.stat().st_mode) != 0o664:
        raise RuntimeError("failed Python publication changed the previous mode")
    symlink = work / "python-link"
    symlink.symlink_to(target.name)
    try:
        write_file(symlink, b"failed")
    except OSError:
        pass
    else:
        raise RuntimeError("Python publication replaced a destination symlink")
    if not symlink.is_symlink() or target.read_bytes() != b"second" or list(work.glob(".asset-stage-*")):
        raise RuntimeError("Python replacement failed to preserve existing paths or clean staging")
    print("PASS Python atomic replacement permissions, symlink policy and failed publication", flush=True)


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
            bps = b"BPS1\x83\x83\x80\x88" + struct.pack("<II", zlib.crc32(payload), zlib.crc32(payload))
            (work / "copy.bps").write_bytes(bps + struct.pack("<I", zlib.crc32(bps)))
            run([harness, "native"], work, env)
            run([harness, "persistence"], work, env)
            run([harness, "sram"], work, env, diagnostic="PASS SRAM compatibility")
            run([harness, "atomic-permissions"], work, env)
            test_launcher(game, work, env)
            test_python_permissions(work)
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
            run([harness, "lower-version"], work, gl | {"MESA_GL_VERSION_OVERRIDE": "3.1"},
                diagnostic="This renderer requires OpenGL 3.3")


if __name__ == "__main__":
    main()
