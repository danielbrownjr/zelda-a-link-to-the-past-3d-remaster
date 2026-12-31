#!/usr/bin/env python3
"""Summarize one local Pocket Hyrule v1 JSONL export offline. Python 3.10+."""

import json
from pathlib import Path
import sys

MAX_BYTES = 4 * 1024 * 1024  # DiagnosticStore.MAX_BYTES
MAX_LINE = 16 * 1024
HELP = """Usage: python3 summarize.py FILE.jsonl
Read one local v1 diagnostics export (up to 4 MiB). Print aggregate timing
and coverage warnings only. Percentiles describe individual windows."""


def number(row, key, *, integer=False):
    value = row[key]
    if type(value) not in (int, float) or not 0 <= value < 2**63:
        raise ValueError
    if integer and type(value) is not int:
        raise ValueError
    return value


def records(source):
    size = 0
    while line := source.readline(MAX_LINE + 1):
        size += len(line)
        if size > MAX_BYTES or len(line) > MAX_LINE:
            raise ValueError
        try:
            row = json.loads(line.decode("utf-8"))
        except ValueError:
            if not line.endswith(b"\n"):
                return  # Interrupted final write. The missing end will be flagged.
            raise
        if not isinstance(row, dict) or number(row, "v", integer=True) != 1:
            raise ValueError
        yield row


def ratio(total, count):
    return f"{total / count:.3f}" if count else "n/a"


def summarize(source):
    start = end = None
    latest = windows = dropped = steps = presented = intervals = over = long_frames = 0
    measured = frame = sim = submit = swap = worst95 = worst99 = maximum = 0.0
    for row in records(source):
        kind = row["kind"]
        stamp = number(row, "t_ms", integer=True)
        if start is None:
            if kind != "recording_start":
                raise ValueError
            start = latest = stamp
            continue
        if end is not None:
            raise ValueError
        # Events can arrive out of order. session_start always has t_ms = 0.
        if kind == "recording_end":
            end = row["reason"]
            if stamp < latest or end not in ("stopped", "limit", "interrupted"):
                raise ValueError
        elif kind == "dropped":
            dropped += number(row, "count", integer=True)
        elif kind == "window":
            n, shown, skipped, gaps, late, slow = (
                number(row, key, integer=True) for key in
                ("steps", "presented", "skipped", "intervals", "over_budget", "long_frames")
            )
            if n != shown + skipped or not slow <= late <= gaps <= shown or gaps > 1024:
                raise ValueError
            windows += 1
            measured += number(row, "duration_ms")
            steps += n
            presented += shown
            intervals += gaps
            over += late
            long_frames += slow
            sim += n * number(row, "sim_ms")
            submit += shown * number(row, "render_ms")
            swap += shown * number(row, "swap_ms")
            if gaps:
                frame += gaps * number(row, "mean_ms")
                worst95 = max(worst95, number(row, "p95_ms"))
                worst99 = max(worst99, number(row, "p99_ms"))
                maximum = max(maximum, number(row, "max_ms"))
        elif kind not in ("display", "gpu", "event"):
            raise ValueError
        latest = max(latest, stamp)

    if start is None:
        raise ValueError
    span = "start to end" if end else "start to last record, lower bound"
    print(f"Captured {(latest - start) / 1000:.3f} s ({span}), measured {measured / 1000:.3f} s in {windows} windows")
    print(f"Measured rates  {ratio(1000 * presented, measured)} FPS, {ratio(1000 * steps, measured)} steps/s")
    print(f"Steps {steps}, presented {presented}, skipped {steps - presented}, intervals {intervals}")
    print(f"Over budget (> 1/60 s) {over}, long frames (>= 2/60 s) {long_frames}")
    print(f"Weighted means (ms)  frame {ratio(frame, intervals)}, sim {ratio(sim, steps)}, "
          f"submit {ratio(submit, presented)}, swap {ratio(swap, presented)}")
    if intervals:
        print(f"Maximum interval {maximum:.3f} ms")
        print(f"Worst per-window percentiles only (ms)  P95 {worst95:.3f}, P99 {worst99:.3f}")
    else:
        print("WARNING No measured presentation intervals.")
    if not end:
        print("WARNING Incomplete recording, missing end marker.")
    elif end == "interrupted":
        print("WARNING Recording interrupted.")
    elif end == "limit":
        print("WARNING Recording stopped at the 4 MiB capacity limit.")
    if dropped:
        print(f"WARNING Dropped events and windows combined {dropped}.")


def main(args):
    if args in (["-h"], ["--help"]):
        print(HELP)
        return 0
    if len(args) != 1:
        print(HELP, file=sys.stderr)
        return 2
    try:
        path = Path(args[0])
        if not path.is_file() or path.stat().st_size > MAX_BYTES:
            raise ValueError
        with path.open("rb") as source:
            summarize(source)
    except (OSError, ValueError, KeyError, RecursionError):
        print("Cannot read a valid, bounded v1 diagnostics export.", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
