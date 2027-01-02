#!/usr/bin/env python3
"""Run desktop regressions with temporary, ROM-free inputs."""
import argparse
import ast
import os
import re
from pathlib import Path
import runpy
import stat
import struct
import sys
import subprocess
import tempfile
from unittest.mock import patch
import zlib


def run(args, work, env, expected=0, diagnostic=None):
    print("$", " ".join(str(arg) for arg in args), flush=True)
    result = subprocess.run(args, cwd=work, env=env, capture_output=True, text=True, timeout=180)
    output = result.stdout + result.stderr
    print("".join(line for line in output.splitlines(keepends=True) if not line.startswith(("TRACE ", "STATE "))), end="", flush=True)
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


def test_transitions(harness, work, env):
    for transition in ("entry", "death", "quit"):
        run([harness, "background-transition", transition], work, env)
        run([harness, "background-transition", transition, "stock"], work, env)
    handoffs = ("exit", "mirror", "whirlpool", "mosaic", "legacy-mosaic", "pit", "map", "weathervane")
    for transition in handoffs:
        run([harness, "background-handoff", transition], work, env)


def test_quick_draw(harness, work, env, graphics):
    baseline = None
    for mode in (("quick-draw", "quick-draw-gl", "gles-quick-draw-gl") if graphics else ("quick-draw",)):
        profile = work / mode
        (profile / "saves").mkdir(parents=True)
        output = run([harness, mode], profile, env | {"MESA_GLES_VERSION_OVERRIDE": "3.0"},
                     diagnostic="PASS Quick Draw")
        trace = [line for line in output.splitlines() if line.startswith("TRACE ")]
        if len(trace) != 8 or (baseline is not None and trace != baseline):
            raise RuntimeError(f"incomplete or divergent Quick Draw trace for {mode}")
        baseline = trace
    if graphics:
        print("PASS Quick Draw trace matches without draws and with classic and HD frames on GL and GLES")


def test_view_policy(harness, work, env, graphics):
    baseline = None
    for mode in (("view-policy", "view-policy-skip") if graphics else ("view-policy",)):
        profile = work / mode
        (profile / "saves").mkdir(parents=True)
        output = run([harness, mode], profile, env, diagnostic="PASS view policy")
        trace = [line for line in output.splitlines() if line.startswith("TRACE ")]
        # Three seasons, two seamless choices, each with dispatch plus 3 or 33 fade steps.
        if len(trace) != 3 * 2 * (4 + 34):
            raise RuntimeError(f"incomplete view policy trace for {mode}")
        if baseline is not None and trace != baseline:
            raise RuntimeError("instrumented sparse draws changed the live seasonal trace")
        baseline = trace
    if graphics:
        print("PASS 228 seasonal steps match with no draws and instrumented sparse draws", flush=True)


def test_simulation(harness, work, env, graphics):
    run([harness, "boundaries"], work, env)
    for route in ("large", "horizontal", "vertical", "stock") + (("switch", "fallback") if graphics else ()):
        run([harness, "tilemap", route], work, env)
    test_transitions(harness, work, env)
    for initial in ("off", "on"):
        run([harness, "replay-preference", initial], work, env)
    for outcome in ("eviction", "defeat"):
        run([harness, "follower-menus", outcome], work, env)
    for policy in ("off", "on"):
        control = None
        modes = ("none", "snapshot", "replay")
        if graphics:
            modes += ("flat", "narrow", "wide", "skip")
        for condition in modes:
            output = run([harness, "simulation", condition, policy], work, env)
            trace = [line for line in output.splitlines() if line.startswith("TRACE ")]
            if len(trace) != 72:
                raise RuntimeError(f"simulation trace has {len(trace)} steps for {condition}/{policy}")
            if control is None:
                control = trace
            elif trace != control:
                index = next(i for i, (left, right) in enumerate(zip(control, trace)) if left != right)
                raise RuntimeError(f"{condition}/{policy} differs at logical step {index}")
        if sys.platform.startswith("linux"):
            measured = ("snapshot", "skip") if graphics else ("snapshot",)
            for condition in measured:
                output = run([harness, "simulation", condition, policy], work,
                             env | {"HYRULE_TEST_MEASURE": "1"}, diagnostic="PASS measured simulation trace")
                if [line for line in output.splitlines() if line.startswith("TRACE ")] != control:
                    raise RuntimeError(f"instrumentation changed {condition}/{policy} trace")
            print(f"PASS measurement off/on, seamless {policy}, {', '.join(measured)}", flush=True)
        print(f"PASS matching 72-step traces with seamless {policy} ({', '.join(modes)})", flush=True)


def test_reference_snapshots(harness, work, env):
    references = Path(__file__).resolve().parents[1] / "saves" / "ref"
    (work / "saves" / "ref").symlink_to(references, target_is_directory=True)
    output = run([harness, "references"], work, env)
    if output.count("*** Loaded slot") != 13 or output.count("*** Replaying slot") != 13:
        raise RuntimeError("historical reference snapshot load or replay setup failed")
    print("PASS 13 historical reference snapshots, load and replay setup", flush=True)


def test_packaging_import():
    source = Path(__file__).resolve().parents[1] / "hd2d" / "prepare.py"
    declarations = [name.name for node in ast.parse(source.read_bytes()).body
                    if isinstance(node, ast.Import) for name in node.names]
    if "ctypes.wintypes" not in declarations:
        raise RuntimeError("the frozen preparation entry point omits ctypes.wintypes")
    print("PASS explicit frozen Windows ctypes.wintypes import", flush=True)

def test_word_definitions():
    source = Path(__file__).resolve().parents[1] / "src" / "variables.h"
    # Recognize raw pointer casts (including indexed fields) and raw WORD macros.
    raw_word = re.compile(
        r"(?:\(\s*u?int(?:16|32|64)\s*\*\s*\)\s*\(*|\b(?:D?WORD)\s*\(\s*)"
        r"g_ram\s*[+\[]\s*(0[xX][0-9a-fA-F]+|[0-9]+)"
    )
    for number, line in enumerate(source.read_text().splitlines(), 1):
        if line.lstrip().startswith("#define") and any(
            int(offset, 0) % 2 for offset in raw_word.findall(line)
        ):
            raise RuntimeError(f"{source.name}:{number}: raw word at odd RAM offset")
    print("PASS no raw odd-offset RAM word definitions", flush=True)


def test_frame_parity(harness, work, gl):
    run([harness, "parity", work / "gl"], work, gl)
    run([harness, "gles-parity", work / "gles"], work, gl | {"MESA_GLES_VERSION_OVERRIDE": "3.0"})
    header = b"P6\n200 200\n255\n"
    for name in ("flat", "terrain", "grove", "stage"):
        frames = [(work / f"{profile}-{name}.ppm").read_bytes() for profile in ("gl", "gles")]
        if any(not frame.startswith(header) or len(frame) != len(header) + 200 * 200 * 3 for frame in frames):
            raise RuntimeError(f"invalid {name} fixture output")
        desktop, es = (frame[len(header):] for frame in frames)
        if name != "flat" and any(len(set(frame)) < 5 for frame in (desktop, es)):
            raise RuntimeError(f"{name} fixture lacks visible detail")
        deltas = [abs(a - b) for a, b in zip(desktop, es)]
        mean = sum(deltas) / len(deltas)
        fraction = sum(delta > 12 for delta in deltas) / len(deltas)
        print(f"{name} GL/GLES frame difference: mean {mean:.3f}, channels above 12: {fraction:.3%}", flush=True)
        # Flat presentation is byte exact. Lit and specialized scenes allow small backend rounding differences.
        if (name == "flat" and mean != 0) or (name != "flat" and (mean > 3 or fraction > 0.02)):
            raise RuntimeError(f"{name} frame exceeds the comparison tolerance")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("harness", type=Path)
    parser.add_argument("game", type=Path)
    parser.add_argument("--suite", choices=("all", "native", "terrain", "transitions"), default="all")
    args = parser.parse_args()
    harness, game = args.harness.resolve(), args.game.resolve()
    env = os.environ | {"SDL_AUDIODRIVER": "dummy", "LIBGL_ALWAYS_SOFTWARE": "1"}
    shader = Path(__file__).resolve().parent / "passthrough.glsl"
    with tempfile.TemporaryDirectory(prefix="hyrule-regression-") as directory:
        work = Path(directory)
        (work / "saves").mkdir()
        if args.suite == "transitions":
            test_transitions(harness, work, env)
            return
        if args.suite != "terrain":
            payload = b"abc"
            # BPS1, size 3 to size 3, no metadata, one ordinary SourceRead command.
            bps = b"BPS1\x83\x83\x80\x88" + struct.pack("<II", zlib.crc32(payload), zlib.crc32(payload))
            (work / "copy.bps").write_bytes(bps + struct.pack("<I", zlib.crc32(bps)))
            run([harness, "native"], work, env)
            test_word_definitions()
            run([harness, "packed-words"], work, env)
            run([harness, "persistence"], work, env)
            for feature in ("states", "forest", "season-replay", "preferences", "quick-refinement"):
                profile = work / feature
                (profile / "saves").mkdir(parents=True)
                run([harness, feature], profile, env)
            run([harness, "sram"], work, env, diagnostic="PASS SRAM compatibility")
            run([harness, "atomic-permissions"], work, env)
            test_launcher(game, work, env)
            test_python_permissions(work)
            test_packaging_import()
            test_reference_snapshots(harness, work, env)
            run([harness, "capture-state"], work, env)
            simulation_env = env | {"SDL_VIDEODRIVER": "offscreen"}
            test_quick_draw(harness, work, simulation_env, args.suite == "all")
            test_view_policy(harness, work, simulation_env, args.suite == "all")
            test_simulation(harness, work, simulation_env, args.suite == "all")
        if args.suite != "native":
            run([harness, "terrain"], work, env)
            run([harness, "terrain-edge"], work, env)
        if args.suite == "all":
            run([harness, "room"], work, env)
            gl = env | {"SDL_VIDEODRIVER": "offscreen"}
            for case in ("viewport", "shader", "effect"):
                run([harness, case, shader], work, gl)
            run([harness, "shader-init"], work, gl, diagnostic="HD-2D")
            run([harness, "error-attribution"], work, gl, diagnostic="OpenGL frame draw failed")
            run([harness, "recreate"], work, gl, diagnostic="PASS software GL recreate")
            for case in ("staging-failure", "texture-failure", "fbo-failure", "buffer-failure", "link-failure"):
                run([harness, case], work, gl, diagnostic=f"PASS software GL {case}")
            es = gl | {"MESA_GLES_VERSION_OVERRIDE": "3.0"}
            run([harness, "gles-error-attribution"], work, es, diagnostic="OpenGL frame draw failed")
            run([harness, "gles-recreate"], work, es, diagnostic="PASS software GLES recreate")
            run([harness, "gles-recover-lost-context"], work, es,
                diagnostic="PASS software GLES recover-lost-context")
            run([harness, "gles-shader", shader], work, es, diagnostic="PASS software GLES shader")
            run([harness, "gles-post-effects"], work, es, diagnostic="PASS software GLES post-effects")
            run([harness, "knight"], work, gl, diagnostic="PASS software GL knight")
            run([harness, "gles-knight"], work, es, diagnostic="PASS software GLES knight")
            run([harness, "v15-graphics"], work, gl, diagnostic="PASS software GL v15-graphics")
            run([harness, "gles-v15-graphics"], work, es, diagnostic="PASS software GLES v15-graphics")
            test_frame_parity(harness, work, gl)
            run([harness, "unsupported"], work, gl | {"MESA_GL_VERSION_OVERRIDE": "3.1"},
                diagnostic="Could not create the OpenGL 3.3 context")
            run([harness, "lower-version"], work, gl | {"MESA_GL_VERSION_OVERRIDE": "3.1"},
                diagnostic="This renderer requires OpenGL 3.3")


if __name__ == "__main__":
    main()
