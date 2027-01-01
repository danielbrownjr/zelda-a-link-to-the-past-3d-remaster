#!/usr/bin/env python3
"""Compare production tile activations with forced reconstruction on Mesa.

Run after make tests/perf-render. To retain the JSONL measurements, pass
--output NEW_DIRECTORY. Optional --baseline uses the same fixture linked with
the pre-change sources. --runs repeats the CPU stage independently of readback.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import statistics
import subprocess
import tempfile


FRAMES = 4
FRAME_BYTES = 320 * 280 * 4


def check(condition, detail):
    if not condition:
        raise AssertionError(detail)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def probe(binary, mode, workload, work, output, name, flags=(), frames=FRAMES):
    env = os.environ.copy()
    for key in ("FULL", "TIME", "HD2D_DEV", "BENCH_ORACLE", "BENCH_PIXELS", "BENCH_DIAGNOSTICS",
                "BENCH_SAME_COLOR", "MESA_GL_VERSION_OVERRIDE", "MESA_GLES_VERSION_OVERRIDE"):
        env.pop(key, None)
    env.update(SDL_VIDEODRIVER="offscreen", LIBGL_ALWAYS_SOFTWARE="1",
               SDL_AUDIODRIVER="dummy", LP_NUM_THREADS="2", HOME=str(work))
    if mode == "gles":
        env["MESA_GLES_VERSION_OVERRIDE"] = "3.0"
    readback = not workload.endswith("-capture") and workload != "floor-recreate"
    if readback:
        env["BENCH_PIXELS"] = "1"
    if not workload.endswith("-capture"):
        env["BENCH_DIAGNOSTICS"] = "1"
    env.update({flag: "1" for flag in flags})
    directory = work / name
    directory.mkdir()
    command = [binary, mode, workload, str(frames)]
    result = subprocess.run(command, cwd=directory, env=env, stdout=subprocess.PIPE,
                            text=True, timeout=180, check=True)
    if output:
        (output / (name + ".jsonl")).write_text(result.stdout)
    rows = [json.loads(line) for line in result.stdout.splitlines()]
    active = [row for row in rows if row.get("phase") == "activation"]
    check(len(active) == frames, name + " activation count")
    if workload.endswith("-capture"):
        return active
    check(rows[-1]["dropped"] == 0 and rows[-2]["nonblack"] > 0, name + " recording or rendering")
    events = [event["name"] for event in rows[-1]["events"]]
    pixels = (directory / "frames.rgba").read_bytes() if readback else b""
    if readback:
        check(len(pixels) == FRAME_BYTES * (frames + 1), name + " incomplete readback")
    return active, events, pixels, rows


def stage_checks(args, work):
    # Same production actor, scene capture and terrain algorithm for each run.
    # The timer ends before digesting the mesh. A skipped rebuild has null mesh_ms.
    cases = [("selective", args.binary, ()), ("full", args.binary, ("FULL",))]
    if args.baseline:
        cases.append(("baseline", args.baseline, ()))
    measured = {case: [] for case, _, _ in cases}
    oracle = None
    for n in range(args.runs):
        for case, binary, flags in cases[::1 if n % 2 == 0 else -1]:
            rows = probe(binary, "gl", "floor-capture", work, args.output,
                         f"{case}-capture-{n}", flags)
            fingerprints = [(r["vertices"], r["mesh_digest"], r["ram_digest"]) for r in rows]
            if oracle is None:
                oracle = fingerprints
            check(fingerprints == oracle, case + " capture mesh or RAM divergence")
            build = case != "selective"
            check(all(r["rebuild"] == build and (r["mesh_ms"] is not None) == build for r in rows),
                  case + " incorrect rebuild or timing")
            measured[case].append([row["terrain_ms"] for row in rows])
    for case, batches in measured.items():
        samples = [ms for batch in batches for ms in batch]
        print(f"PASS {case} terrain stage, {len(samples)} activations, "
              f"median {statistics.median(samples):.4f} ms, range {min(samples):.4f}..{max(samples):.4f} ms")
    # Compare raw geometry and supporting cells on a separate run, keeping
    # the oracle's extra work and heap effects out of the benchmark.
    probe(args.binary, "gl", "floor-capture", work, args.output, "oracle", ("BENCH_ORACLE",))
    print("PASS four retained meshes, spare and painted cells equal to full reconstruction")
    return measured


def graphics_checks(args, work, mode):
    # Hold the actor and edits constant while changing only the replacement's
    # colour. A nonblank frame alone cannot prove a changed map reached GL.
    cases = [("full", args.binary, "floor", ("FULL",)),
             ("selective", args.binary, "floor", ()),
             ("same-colour", args.binary, "floor", ("BENCH_SAME_COLOR",)),
             ("pattern", args.binary, "tile", ())]
    if args.baseline:
        cases.append(("baseline", args.baseline, "floor", ()))
    summary = {}
    for case, binary, workload, flags in cases:
        name = mode + "-" + case
        rows, events, pixels, _ = probe(binary, mode, workload, work, args.output, name, flags)
        ram = [row["ram_digest"] for row in rows]
        if case == "full":
            expected, expected_ram = pixels, ram
            allocation = rows[0]["terrain_bytes"]
            check(allocation > 0, name + " missing full upload control")
        if case != "pattern":
            check(ram == expected_ram, name + " RAM mismatch")
        if case != "same-colour":
            check(pixels == expected, name + " different framebuffer from full reconstruction")
        else:
            delta = []
            for offset in range(0, len(pixels), FRAME_BYTES):
                a = memoryview(pixels)[offset:offset + FRAME_BYTES].cast("I")
                b = memoryview(expected)[offset:offset + FRAME_BYTES].cast("I")
                delta.append(sum(x != y for x, y in zip(a, b)))
            check(delta[0] == 0 and all(y > x for x, y in zip(delta, delta[1:])),
                  name + " activated tiles not visible")
        reuse = case in ("selective", "same-colour")
        check(all(r["terrain_uploads"] == int(not reuse) and not r["terrain_patches"] and
                  r["terrain_bytes"] == (0 if reuse else allocation) for r in rows),
              name + " unexpected dynamic vertex write")
        check(events.count("floor_reuse") == (FRAMES if reuse else 0), name + " reuse events")
        if case == "pattern":
            check(events.count("floor_refused_29") == FRAMES, name + " motif refusal events")
        summary[case] = [digest(pixels[i:i + FRAME_BYTES]) for i in range(0, len(pixels), FRAME_BYTES)]

    # Don't assume that two independently recreated contexts produce stable temporal effects.
    # Require a new upload and a fresh selective edit on the new geometry.
    rows, events, _, all_rows = probe(args.binary, mode, "floor-recreate", work, args.output,
                                      mode + "-restore", frames=2)
    rebuilt = [r for r in all_rows if r.get("phase") == "reconstruct"]
    check(len(rebuilt) == 1 and rebuilt[0]["terrain_uploads"] == 1 and
          rebuilt[0]["terrain_bytes"] == allocation, mode + " context reconstruction")
    check(events.count("floor_reuse") == 2 and all(not r["terrain_bytes"] and
          not r["terrain_uploads"] and not r["terrain_patches"] for r in rows),
          mode + " stale or missing dependency state across context replacement")
    print(f"PASS {mode} floor reuse, forced, motif fallback, context replacement, "
          f"{allocation} -> 0 bytes per activation, changed pixels {delta[1:]}")
    summary["visible_pixels"] = delta
    summary["full_bytes"] = allocation
    return expected, summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--runs", type=int, default=1)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if args.runs <= 0:
        parser.error("supply a positive run count")
    args.binary = args.binary.resolve(strict=True)
    if args.baseline:
        args.baseline = args.baseline.resolve(strict=True)
    if args.output:
        args.output.mkdir()
    summary = {"binary_sha256": digest(args.binary.read_bytes()), "frames": FRAMES}
    if args.baseline:
        summary["baseline_sha256"] = digest(args.baseline.read_bytes())
    with tempfile.TemporaryDirectory(prefix="floor-fixture-") as root:
        work = Path(root)
        summary["terrain_ms"] = stage_checks(args, work)
        gl, summary["gl"] = graphics_checks(args, work, "gl")
        gles, summary["gles"] = graphics_checks(args, work, "gles")
        check(gl == gles, "different floor RGBA frames between GL and GLES")
        print("PASS identical GL and GLES frames before and after all four activations")
    if args.output:
        (args.output / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")


if __name__ == "__main__":
    main()
