#!/usr/bin/env python3
"""Summarize one local Pocket Hyrule v1 JSONL export offline. Python 3.10+."""

from collections import Counter
import json
from pathlib import Path
import re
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
    active_gaps = boundary_gaps = ongoing_gaps = gpu_samples = gpu_discarded = 0
    play_starts = play_crossings = unknown_starts = 0
    floor_reuse = pot_reuse = 0
    refusals = Counter()
    recovery = Counter()
    pending, peak_pending = None, 0
    gpu_total = gpu_max = 0.0
    timing_seen = False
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
        elif kind == "event" and row.get("name") == "presentation_gap":
            if number(row, "start_ms", integer=True) > stamp or number(row, "duration_ms") < 100:
                raise ValueError
            if row.get("complete") is False:
                ongoing_gaps += 1
            else:
                # Origin and the most recent intervening boundary are independent.
                # Older v1 rows carry only the latter. Do not infer the former.
                if row["phase"] == "play":
                    active_gaps += 1
                else:
                    boundary_gaps += 1
                if row.get("start_phase") == "play":
                    play_starts += 1
                    if row["phase"] != "play":
                        play_crossings += 1
                elif row.get("start_phase") in (None, "unknown"):
                    unknown_starts += 1
        elif kind == "event" and row.get("name") == "gpu_timing":
            timing_seen = True
            count = number(row, "samples", integer=True)
            gpu_discarded += number(row, "discarded", integer=True)
            if "pending" in row:
                pending = number(row, "pending", integer=True)
                if pending > 6:
                    raise ValueError
                peak_pending = max(peak_pending, pending)
            if count:
                gpu_samples += count
                gpu_total += count * number(row, "mean_ms")
                gpu_max = max(gpu_max, number(row, "max_ms"))
        elif kind == "event":
            name = row.get("name")
            if name in ("resume_policy_ok", "resume_policy_failed", "room_patch"):
                recovery[name] += 1
            elif name == "floor_reuse":
                floor_reuse += 1
            elif name == "pot_reuse":
                pot_reuse += 1
            elif isinstance(name, str) and re.fullmatch(r"floor_refused_(01|2[1-9]|3[0-2])", name):
                refusals[name[-2:]] += 1
        elif kind not in ("display", "gpu"):
            raise ValueError
        latest = max(latest, stamp)

    if start is None:
        raise ValueError
    span = "start to end" if end else "start to last record, lower bound"
    print(f"Captured {(latest - start) / 1000:.3f} s ({span}), measured {measured / 1000:.3f} s in {windows} windows")
    print(f"Measured rates  {ratio(1000 * presented, measured)} FPS, {ratio(1000 * steps, measured)} steps/s")
    print(f"Steps {steps}, presented {presented}, skipped {steps - presented}, intervals {intervals}")
    print(f"Over budget (> 1/60 s) {over}, long frames (>= 2/60 s) {long_frames}")
    if active_gaps or boundary_gaps:
        print(f"Completed gaps (>= 100 ms) starting in play {play_starts}, "
              f"including {play_crossings} across boundaries, origin unknown {unknown_starts}")
        print(f"Swap gaps (>= 100 ms) across active play {active_gaps}, across boundaries {boundary_gaps}")
    if ongoing_gaps:
        print(f"Ongoing intervals observed at or above 1 second {ongoing_gaps}")
    if recovery:
        print(f"Resume interval requests  accepted {recovery['resume_policy_ok']}, failed {recovery['resume_policy_failed']}")
        print(f"Partial vertex uploads after full room construction  {recovery['room_patch']}")
    if floor_reuse or pot_reuse or refusals:
        print(f"Room decisions  floor reuse {floor_reuse}, floor refusals {sum(refusals.values())}, "
              f"pot reuse {pot_reuse}")
        if refusals:
            print("Refusal counts  " + ", ".join(f"{k}={n}" for k, n in sorted(refusals.items())))
    if timing_seen:
        maximum_gpu = f"{gpu_max:.3f}" if gpu_samples else "n/a"
        print(f"GPU submissions sampled {gpu_samples}, discarded {gpu_discarded}, "
              f"mean {ratio(gpu_total, gpu_samples)} ms, maximum {maximum_gpu} ms")
        if pending is not None:
            print(f"GPU queries pending at last poll {pending}, observed peak {peak_pending}")
        if not gpu_samples:
            print("No completed GPU samples. GPU time is unknown.")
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
