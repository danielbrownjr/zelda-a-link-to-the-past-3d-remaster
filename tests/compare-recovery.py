#!/usr/bin/env python3
"""ROM-free Palace mood, collapses with and without a doorway, and pot lifts.

Build tests/perf-render, then run python3 tests/compare-recovery.py tests/perf-render.
For a historical comparison, link this same fixture with the alpha.5.4 sources
and supply --baseline PATH --output NEW_DIRECTORY --runs 3 --timing.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import statistics
import subprocess
import tempfile


BYTES = 320 * 280 * 4
EDITS = 4
SCENES = ("pots", "bridge", "bridge-door")


def require(ok, detail):
    if not ok:
        raise AssertionError(detail)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def run(binary, label, scene, api, kind, out, frames=EDITS):
    key = f"{label}-{scene}-{api}-{kind}"
    env = os.environ.copy()
    for k in tuple(env):
        if k.startswith("BENCH_") or k in {"FULL", "TIME", "HD2D_DEV", "MESA_GL_VERSION_OVERRIDE",
                                          "MESA_GLES_VERSION_OVERRIDE"}:
            del env[k]
    env.update(SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy",
               LIBGL_ALWAYS_SOFTWARE="1", LP_NUM_THREADS="2")
    if api == "gles":
        env["MESA_GLES_VERSION_OVERRIDE"] = "3.0"
    if kind.startswith("cpu"):
        env["BENCH_CAPTURE"] = "1"
    else:
        env["BENCH_DIAGNOSTICS"] = "1"
    if kind == "pixels":
        env["BENCH_PIXELS"] = "1"
    with tempfile.TemporaryDirectory(prefix="scene-") as scratch:
        env["HOME"] = scratch
        p = subprocess.run([binary, api, scene, str(frames)], cwd=scratch, env=env,
                           stdout=subprocess.PIPE, text=True, check=True, timeout=240)
        if out:
            (out / (key + ".jsonl")).write_text(p.stdout)
        rows = [json.loads(line) for line in p.stdout.splitlines()]
        result = {"rows": rows}
        if kind == "pixels":
            data = (Path(scratch) / "frames.rgba").read_bytes()
            require(len(data) == (frames + 6) * BYTES, key + " framebuffer count")
            pixels = [data[i:i + BYTES] for i in range(0, len(data), BYTES)]
            result["hashes"] = [digest(frame) for frame in pixels]
            result["changes"] = [sum(a != b for a, b in zip(memoryview(older).cast("I"),
                                                            memoryview(newer).cast("I")))
                                 for older, newer in zip(pixels, pixels[1:])]
        return result


def collect(binary, label, out, runs, timing):
    result = {}
    for scene in SCENES:
        result[scene] = rec = {}
        rec["cpu"] = [run(binary, label, scene, "gl", f"cpu{i}", out) for i in range(runs)]
        for api in ("gl", "gles"):
            rec[api] = run(binary, label, scene, api, "pixels", out)
            print(label, scene, api, "changed pixels", rec[api]["changes"], flush=True)
    if timing:
        for scene in ("pots", "bridge", "outdoor", "dark"):
            rec = result.setdefault(scene, {})
            for api in ("gl", "gles"):
                rec[api + "-time"] = run(binary, label, scene, api, "time", out,
                                         EDITS if scene in ("pots", "bridge") else 9)
    return result


def phase(record, name):
    return [row for row in record["rows"] if row.get("phase") == name]


def check_scene(rec, scene, old):
    pots = scene == "pots"
    doorway = scene == "bridge-door"
    expected = None
    summary = {}
    for sample in rec["cpu"]:
        rows = [r for r in sample["rows"] if "mesh_digest" in r]
        edits = phase(sample, "activation")
        require(len(edits) == EDITS and len({r["mesh_digest"] for r in rows}) == EDITS + 1,
                scene + " needs a distinct mesh on each edit")
        require(all((r["mesh_ms"] is None) == pots for r in edits),
                scene + " invalid mesh timing")
        require(all(r["rebuild"] == int(not pots) and r["reason"] == (0 if pots else 22)
                    for r in edits), scene + " unexpected CPU decision")
        geometry = phase(sample, "geometry")
        require(all(r["changed_vertices"] for r in geometry if 0 <= r["frame"] < EDITS),
                scene + " must actually change geometry")
        observed = [(r["vertices"], r["mesh_digest"], r["ram_digest"]) for r in rows], geometry
        if expected is not None:
            require(observed == expected, scene + " nondeterministic mesh or RAM")
        expected = observed
    summary["geometry"] = expected
    cpu = [r for sample in rec["cpu"] for r in phase(sample, "activation")]
    for key in ("capture_cpu_ms", "terrain_cpu_ms", "capture_ms", "terrain_ms"):
        values = [r[key] for r in cpu]
        summary[key] = statistics.median(values)
        summary[key + "_min_max"] = min(values), max(values)
        summary[key + "_per_run"] = [statistics.median(r[key] for r in phase(trial, "activation"))
                                     for trial in rec["cpu"]]
    print(scene, "median process CPU (ms) capture", summary["capture_cpu_ms"],
          "terrain", summary["terrain_cpu_ms"])
    require(rec["gl"]["hashes"] == rec["gles"]["hashes"], scene + " GL/GLES pixel mismatch")
    summary["hashes"] = rec["gl"]["hashes"]
    summary["changed_pixels"] = rec["gl"]["changes"]
    require(all(summary["changed_pixels"][:EDITS]), scene + " invisible edits")
    for api in ("gl", "gles"):
        trial = rec[api]
        events = trial["rows"][-1]
        require(events["dropped"] == 0 and trial["rows"][-2]["nonblack"] > 0, scene + " export or render error")
        names = [r["name"] for r in events["events"]]
        require(names.count("pot_reuse" if pots else "floor_refused_22") == EDITS and
                names.count("room_mesh") == (1 if pots else EDITS + 1), scene + " wrong reconstruction count")
        # GLES streams the 256×224 RGBA screen each draw via glTexSubImage2D.
        # Desktop GL uses a different format. Isolate the *additional* map work.
        screen = int(api == "gles")
        screen_bytes = screen * 256 * 224 * 4
        require(len(phase(trial, "steady")) == 5, "missing unchanged frames")
        require(all(r["terrain_bytes"] == 0 and r["texture_calls"] == screen and
                    r["texture_bytes"] == screen_bytes for r in phase(trial, "steady")),
                scene + " redundant steady-state map transfer")
        edits = phase(trial, "activation")
        mirror = phase(trial, "mirror")
        require(len(edits) == EDITS and len(mirror) == EDITS + 6, scene + " incomplete activation capture")
        if doorway:
            # Isolate the doorway gate from the size, length and dirty-span gates.
            size = mirror[0]["bytes"]
            require(0 < size <= 32 * 1024 * 1024 and all(r["bytes"] == size for r in mirror),
                    "doorway fixture exceeded the cap or changed mesh length")
            spans = [r["span_bytes"] for r in geometry if 0 < r["frame"] < EDITS]
            require(len(spans) == EDITS - 1 and all(0 < span <= size // 2 for span in spans),
                    "doorway fixture needs otherwise patchable changes")
            require("room_patch" not in names, "open doorway reported a partial upload")
        for r in mirror:
            index = min(r["frame"] + 3, len(rows) - 1)
            require(r["mesh_digest"] == rows[index]["mesh_digest"], scene + " transferred VBO differs from mesh")
        require([r["ram_digest"] for r in edits] == [r["ram_digest"] for r in phase(sample, "activation")],
                scene + " render changed simulation")
        for i, r in enumerate(edits):
            require(r["texture_calls"] == 1 + screen and r["texture_bytes"] - screen_bytes == (81920 if old else 1024),
                    scene + " texture transfer size")
            if pots:
                require(not r["terrain_uploads"] and r["terrain_bytes"] == 6480 and
                        (r["terrain_patches"] == 9 if old else 0 < r["terrain_patches"] < 9),
                        "pot lift VBO patches")
            elif old or doorway or i == 0:
                require(r["terrain_uploads"] == 1 and not r["terrain_patches"] and
                        r["terrain_bytes"] == mirror[i + 1]["bytes"], scene + " requires full transfer")
            else:
                require(not r["terrain_uploads"] and r["terrain_patches"] == 1 and
                        0 < r["terrain_bytes"] < mirror[i + 1]["bytes"] // 2, "bridge was not patched")
        if not old and scene == "bridge":
            require(names.count("room_patch") == EDITS - 1, "missing bridge patch telemetry")
        counts = [(r["terrain_uploads"], r["terrain_patches"], r["terrain_bytes"], r["texture_bytes"] - screen_bytes)
                  for r in edits]
        require(counts == summary.setdefault("operations", counts), scene + " operation mismatch")
    print("PASS", scene, "CPU mesh and mirrored VBO, GL/GLES RGBA, operations", summary["operations"])
    return summary


def verify(data, old):
    result = {scene: check_scene(data[scene], scene, old) for scene in SCENES}
    for scene, rec in data.items():
        for api in ("gl", "gles"):
            key = api + "-time"
            if key not in rec:
                continue
            trial = rec[key]
            events = trial["rows"][-1]
            require(events["dropped"] == 0 and trial["rows"][-2]["nonblack"] > 0, scene + " timing run")
            # Production queries are aggregate, asynchronous and optional.
            # Keep the timing series free of mirror copies and per-frame readback.
            info = {"gpu_timing": events["gpu_timing"], "framebuffer_digest": trial["rows"][-2]["framebuffer_digest"]}
            for name in ("activation", "steady"):
                times = [r["wall_ms"] for r in phase(trial, name)]
                if times:
                    info[name + "_median_ms"] = statistics.median(times)
            result.setdefault(scene, {})[key] = info
    return result


def compare(base, candidate):
    for scene in SCENES:
        for key in ("geometry", "hashes"):
            require(base[scene][key] == candidate[scene][key], scene + " historical " + key + " mismatch")
    for scene in ("pots", "bridge", "outdoor", "dark"):
        if scene in base:
            for api in ("gl-time", "gles-time"):
                if api in base[scene]:
                    require(base[scene][api]["framebuffer_digest"] == candidate[scene][api]["framebuffer_digest"],
                            scene + " " + api + " timing framebuffer mismatch")
    print("PASS matched alpha.5.4 meshes, spare and painted data, RAM and framebuffer digests")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("binary", type=Path)
    p.add_argument("--baseline", type=Path)
    p.add_argument("--runs", type=int, default=1, help="repeat isolated CPU runs")
    p.add_argument("--output", type=Path)
    p.add_argument("--timing", action="store_true", help="additional runs without pixel traces or VBO mirrors")
    args = p.parse_args()
    if args.runs < 1:
        p.error("positive --runs required")
    if args.output:
        args.output.mkdir()
    summary = {}
    for label, binary in (("baseline", args.baseline), ("candidate", args.binary)):
        if binary:
            data = collect(binary.resolve(strict=True), label, args.output, args.runs, args.timing)
            summary[label] = verify(data, label == "baseline")
            summary[label]["binary_sha256"] = digest(binary.read_bytes())
    if args.baseline:
        compare(summary["baseline"], summary["candidate"])
    if args.output:
        (args.output / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")


if __name__ == "__main__":
    main()
