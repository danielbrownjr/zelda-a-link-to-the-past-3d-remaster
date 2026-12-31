#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { kPacingMaxIntervals = 1024 };

typedef struct PacingStats {
  uint64_t window_ns;
  uint32_t steps, presented, skipped, intervals, over_budget, long_frames;
  double steps_per_sec, presented_per_sec;
  double mean_ms, p50_ms, p95_ms, p99_ms, max_ms;
  double sim_ms, render_ms, swap_ms;
  bool complete;
} PacingStats;

// One caller-owned accumulator per measured stream. No clocks, locks or game state.
typedef struct Pacing {
  uint64_t start_ns, last_ns, last_swap_ns;
  uint64_t sim_ns, render_ns, swap_ns;
  uint32_t steps, presented, intervals;
  bool have_swap;
  uint64_t interval_ns[kPacingMaxIntervals];
} Pacing;

// Start a continuous segment at the beginning of its first measured step.
// Reset after each interruption (pause, load, surface loss or diagnostics off).
void Pacing_Reset(Pacing *p, uint64_t start_ns);

// Record one simulation step at swap completion or skip, in monotonic nanoseconds.
// sim_ns is CPU-side elapsed time for the step. Only completed presentations
// contribute render_ns (excluding swap) and swap_ns, also CPU-side elapsed times.
// A clock rewind discards the step and starts a fresh segment.
//
// True requests a snapshot at most once per step, when crossing a one-second
// boundary or completing the window (five seconds or 1024 intervals). Read a
// completed snapshot before the next record, which begins the next window.
bool Pacing_Record(Pacing *p, uint64_t now_ns, uint64_t sim_ns, uint64_t render_ns,
                   uint64_t swap_ns, bool presented);

// A completed accumulator can be copied by value for an off-thread snapshot.
bool Pacing_Complete(const Pacing *p);

// Non-consuming. An interval belongs to the window in which the second swap
// completed. Missing rates, durations and percentiles are zero. Check counts
// and window_ns to distinguish missing observations from measured zeroes.
void Pacing_Snapshot(const Pacing *p, PacingStats *out);

#ifdef __cplusplus
}
#endif
