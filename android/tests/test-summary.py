"""Run with python3 android/tests/test-summary.py. Uses only temporary synthetic exports."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

TOOL = Path(__file__).resolve().parents[1] / "qualification/summarize.py"


def row(kind, stamp, **fields):
    return json.dumps(dict(v=1, kind=kind, t_ms=stamp, **fields)) + "\n"


START = row("recording_start", 2500, model="private-model", build="private-build")
WINDOW = dict(steps=300, presented=300, skipped=0, intervals=300, over_budget=200,
              long_frames=0, duration_ms=5000, steps_per_sec=60, presented_per_sec=60,
              mean_ms=16.667, p50_ms=16.667, p95_ms=16.667, p99_ms=16.667,
              max_ms=16.667, sim_ms=2, render_ms=4, swap_ms=6)


class SummaryTest(unittest.TestCase):
    def run_tool(self, data, code=0):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "private-source.jsonl"
            path.write_text(data, encoding="utf-8")
            result = subprocess.run([sys.executable, str(TOOL), str(path)],
                                    text=True, capture_output=True, check=False)
            self.assertEqual(path.read_text(encoding="utf-8"), data)
        self.assertEqual(result.returncode, code)
        self.assertNotIn("private-", result.stdout + result.stderr)
        self.assertNotIn(directory, result.stdout + result.stderr)
        return result.stdout

    def test_thirty_minutes_including_pause(self):
        data = START + row("event", 0, name="session_start") + row("gpu", 2501, gpu={"vendor": "private-gpu"})
        data += row("window", 7500, **dict(WINDOW, intervals=299, over_budget=199))
        data += "".join(row("window", 2500 + i * 5000, **WINDOW) for i in range(2, 360))
        data += row("event", 1797500, name="paused") + row("recording_end", 1802500, reason="stopped")
        output = self.run_tool(data)
        self.assertIn("1800.000 s (start to end), measured 1795.000 s in 359 windows", output)
        self.assertIn("60.000 FPS, 60.000 steps/s", output)
        self.assertIn("intervals 107699", output)
        self.assertIn("(> 1/60 s) 71799, long frames (>= 2/60 s) 0", output)
        self.assertNotIn("WARNING", output)

    def test_partial_windows_have_different_weights_and_tails(self):
        data = START + row("window", 2580, steps=3, presented=2, skipped=1, intervals=1,
                           over_budget=1, long_frames=1, duration_ms=80, steps_per_sec=37.5,
                           presented_per_sec=25, mean_ms=50, p50_ms=50, p95_ms=50,
                           p99_ms=50, max_ms=50, sim_ms=1, render_ms=3, swap_ms=2)
        data += row("window", 3640, steps=102, presented=100, skipped=2, intervals=100,
                    over_budget=2, long_frames=2, duration_ms=1060, steps_per_sec=96.226,
                    presented_per_sec=94.340, mean_ms=10.6, p50_ms=10, p95_ms=10,
                    p99_ms=60, max_ms=80, sim_ms=3, render_ms=1, swap_ms=4)
        output = self.run_tool(data + row("recording_end", 3640, reason="stopped"))
        self.assertIn("89.474 FPS, 92.105 steps/s", output)
        self.assertIn("Steps 105, presented 102, skipped 3, intervals 101", output)
        self.assertIn("frame 10.990, sim 2.943, submit 1.039, swap 3.961", output)
        self.assertIn("Maximum interval 80.000 ms", output)
        self.assertIn("Worst per-window percentiles only (ms)  P95 50.000, P99 60.000", output)

    def test_additive_long_gaps_and_unavailable_gpu(self):
        data = START + row("event", 3100, name="presentation_gap", phase="play", start_ms=2700, duration_ms=400)
        data += row("event", 3700, name="presentation_gap", phase="focus_lost", start_ms=3100, duration_ms=600)
        data += row("event", 3701, name="gpu_timing", samples=0, discarded=3, mean_ms=None, max_ms=None)
        output = self.run_tool(data + row("recording_end", 3702, reason="stopped"))
        self.assertIn("across active play 1, across boundaries 1", output)
        self.assertIn("origin unknown 2", output)
        self.assertIn("sampled 0, discarded 3, mean n/a ms, maximum n/a ms", output)

    def test_stall_origin_survives_transition_and_ongoing_observations(self):
        data = START + row("event", 2900, name="presentation_gap", start_phase="play",
                           phase="transition", start_ms=2600, duration_ms=300, complete=True)
        data += row("event", 3900, name="presentation_gap", start_phase="play",
                    phase="focus_lost", start_ms=2900, duration_ms=1000, complete=False)
        data += row("event", 4100, name="presentation_gap", start_phase="play",
                    phase="suspended", start_ms=2900, duration_ms=1200, complete=True)
        data += row("event", 4200, name="presentation_gap", start_phase="loading",
                    phase="loading", start_ms=4100, duration_ms=100, complete=True)
        output = self.run_tool(data + row("recording_end", 4200, reason="stopped"))
        self.assertIn("starting in play 2, including 2 across boundaries, origin unknown 0", output)
        self.assertIn("across active play 0, across boundaries 3", output)
        self.assertIn("Ongoing intervals observed at or above 1 second 1", output)

    def test_duration_free_decisions_and_pending_are_not_rebuild_or_gpu_times(self):
        data = START + row("event", 2501, name="floor_reuse")
        data += row("event", 2502, name="pot_reuse")
        for code in ("01", "28", "28", "32", "private-code"):
            data += row("event", 2503, name="floor_refused_" + code)
        for pending in (1, 6, 2):
            data += row("event", 2504, name="gpu_timing", samples=0, pending=pending,
                        discarded=0, mean_ms=None, max_ms=None)
        output = self.run_tool(data + row("recording_end", 2600, reason="stopped"))
        self.assertIn("floor reuse 1, floor refusals 4, pot reuse 1", output)
        self.assertIn("01=1, 28=2, 32=1", output)
        self.assertIn("pending at last poll 2, observed peak 6", output)
        self.assertIn("mean n/a ms, maximum n/a ms", output)
        self.assertIn("GPU time is unknown", output)

    def test_recovery_separates_patch_from_refusal_and_policy_from_presentation(self):
        data = START
        for name in ("resume_policy_ok", "resume_policy_failed", "resume_policy_ok", "floor_refused_22",
                     "room_mesh", "room_patch", "resume_policy_other"):
            data += row("event", 2501, name=name)
        output = self.run_tool(data + row("recording_end", 2600, reason="stopped"))
        self.assertIn("accepted 2, failed 1", output)
        self.assertIn("Partial vertex uploads after full room construction  1", output)
        self.assertIn("floor reuse 0, floor refusals 1, pot reuse 0", output)
        self.assertIn("n/a FPS", output)

    def test_coverage_warnings(self):
        data = START + row("dropped", 3000, count=2) + row("dropped", 4000, count=3)
        output = self.run_tool(data + '{"kind":"recording_end"')
        self.assertIn("lower bound", output)
        self.assertIn("missing end marker", output)
        self.assertIn("Dropped events and windows combined 5", output)
        self.assertIn("n/a FPS", output)
        self.assertNotIn("P95", output)
        for reason, message in (("limit", "capacity limit"), ("interrupted", "interrupted")):
            self.assertIn(message, self.run_tool(data + row("recording_end", 4000, reason=reason)))

    def test_reject_bad_input_without_echoing(self):
        for data in ("", "private-invalid\n", START.replace('"v": 1', '"v": 2'),
                     START + row("window", 7500, **dict(WINDOW, skipped=7)),
                     START + row("window", 7500, **dict(WINDOW, mean_ms=float("inf"))),
                     " " * (4 * 1024 * 1024 + 1)):
            self.assertEqual(self.run_tool(data, code=1), "")


if __name__ == "__main__":
    unittest.main()
