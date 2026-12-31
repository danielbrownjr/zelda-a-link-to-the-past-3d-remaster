"""Compare synthetic desktop frames against the empty-range-free reference."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile

SCENES = ("grove-north", "grove-south", "terrain", "room")
# Fixed limits for paired captures on one driver. Allow small rounding
# differences without accepting missing geometry or a mostly black frame.
MAX_MEAN_ERROR = 1.0
MAX_FRACTION_OVER_12 = 0.01


def pixels(path):
    with path.open("rb") as frame:
        header = tuple(frame.readline().strip() for _ in range(3))
        data = frame.read()
    if header != (b"P6", b"384 336", b"255") or len(data) != 384 * 336 * 3:
        raise ValueError(f"invalid fixture frame: {path.name}")
    return data


def compare(before, after):
    if len(before) != len(after):
        raise ValueError("frame lengths differ")
    differences = [abs(a - b) for a, b in zip(before, after)]
    return (sum(differences) / len(differences), max(differences),
            sum(d > 12 for d in differences) / len(differences))


def render(executable, output, env, scene, policy):
    path = output / f"{scene}-{policy}.ppm"
    result = subprocess.run([executable, scene, policy, path], env=env,
                            check=True, capture_output=True, text=True)
    if result.stderr:
        print(result.stderr, end="", flush=True)
    print(result.stdout, end="", flush=True)
    return path


def run(executable, output, env, baseline):
    policy, reference = ("raw", "reference") if baseline else ("verify", "serial")
    for scene in SCENES:
        actual = pixels(render(executable, output, env, scene, policy))
        expected = pixels(render(executable, output, env, scene, reference))
        if max(expected) < 40 or len(set(expected)) < 6:
            raise ValueError(f"{scene}: reference has no useful visible geometry")
        mean, peak, fraction = compare(actual, expected)
        print(f"{scene}: mean={mean:.6f} max={peak} channels_over_12={fraction:.6%}", flush=True)
        if not baseline and (mean > MAX_MEAN_ERROR or fraction > MAX_FRACTION_OVER_12):
            raise ValueError(f"{scene}: frame exceeds reference tolerance")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=lambda text: Path(text).resolve())
    parser.add_argument("--output", type=Path, help="keep the synthetic PPM captures in this directory")
    parser.add_argument("--baseline", action="store_true", help="measure raw versus filtered submissions on an unpatched build")
    args = parser.parse_args()
    env = os.environ.copy()
    env.setdefault("SDL_VIDEODRIVER", "offscreen")
    env.update(SEASON="0", TIME="12")
    if args.output is not None:
        args.output.mkdir(parents=True, exist_ok=True)
        run(args.executable, args.output, env, args.baseline)
    else:
        with tempfile.TemporaryDirectory(prefix="draw-ranges-") as output:
            run(args.executable, Path(output), env, args.baseline)


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        raise SystemExit((error.stdout or "") + (error.stderr or "") or str(error))
