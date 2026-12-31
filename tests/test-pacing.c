// From the repository root with a C17 compiler and a POSIX monotonic clock:
// out=$(mktemp -d)
// cc -std=c17 -O2 -Wall -Wextra -Werror -I. src/pacing.c tests/test-pacing.c -o "$out/test-pacing"
// "$out/test-pacing"                # deterministic synthetic timings
// "$out/test-pacing" --benchmark    # additionally measure host overhead
#define _POSIX_C_SOURCE 200809L
#include "src/pacing.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHECK(ok) do { if (!(ok)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #ok); exit(1); } } while (0)

static const uint64_t kSecond = UINT64_C(1000000000);
static const uint64_t kMs = UINT64_C(1000000);

static void TestStepsAndSkips(void) {
  Pacing p;
  PacingStats s;
  Pacing_Reset(&p, 0);
  Pacing_Snapshot(&p, &s);
  CHECK(!s.complete && !s.window_ns && !s.steps && !s.intervals);
  CHECK(!s.steps_per_sec && !s.presented_per_sec && !s.mean_ms && !s.p99_ms);
  CHECK(!s.sim_ms && !s.render_ms && !s.swap_ms);
  CHECK(!Pacing_Record(&p, 10 * kMs, 2 * kMs, kMs, kMs, false));
  Pacing_Snapshot(&p, &s);
  CHECK(s.steps == 1 && s.skipped == 1 && !s.presented && !s.intervals);
  CHECK(s.sim_ms == 2 && !s.render_ms && !s.swap_ms);
  CHECK(!Pacing_Record(&p, 20 * kMs, 4 * kMs, 2 * kMs, kMs, true));
  Pacing_Snapshot(&p, &s);
  CHECK(s.presented == 1 && !s.intervals && !s.over_budget);
  CHECK(!Pacing_Record(&p, 30 * kMs, 6 * kMs, 0, 0, false));
  CHECK(!Pacing_Record(&p, 50 * kMs, 8 * kMs, 4 * kMs, 3 * kMs, true));
  Pacing_Snapshot(&p, &s);
  CHECK(s.window_ns == 50 * kMs && s.steps == 4 && s.presented == 2 && s.skipped == 2);
  CHECK(s.steps_per_sec == 80 && s.presented_per_sec == 40);
  CHECK(s.intervals == 1 && s.over_budget == 1 && s.long_frames == 0);
  CHECK(s.mean_ms == 30 && s.p50_ms == 30 && s.p95_ms == 30 && s.p99_ms == 30 && s.max_ms == 30);
  CHECK(s.sim_ms == 5 && s.render_ms == 3 && s.swap_ms == 2);
}

static void TestBudgetEdges(void) {
  Pacing p;
  PacingStats s;
  uint64_t now = 0;
  Pacing_Reset(&p, now);
  Pacing_Record(&p, now, 0, 0, 0, true);
  const uint64_t intervals[] = {33333334, 16666666, 16666667, 33333333, 0};
  for (int i = 0; i < 5; i++) {
    now += intervals[i];
    Pacing_Record(&p, now, 0, 0, 0, true);
  }
  Pacing_Snapshot(&p, &s);
  CHECK(s.intervals == 5 && s.over_budget == 3 && s.long_frames == 1);
  CHECK(s.mean_ms == 20 && s.p50_ms == 16.666667 && s.p95_ms == 33.333334);
  CHECK(s.p99_ms == 33.333334 && s.max_ms == 33.333334);
}

static void TestBoundaries(void) {
  Pacing p;
  PacingStats s;
  const uint64_t start = UINT64_MAX - 10 * kSecond;
  Pacing_Reset(&p, start);
  for (int i = 1; i <= 600; i++) {
    const bool due = Pacing_Record(&p, start + i * kSecond / 60, 0, 0, 0, true);
    CHECK(due == (i % 60 == 0));
    CHECK(Pacing_Complete(&p) == (i % 300 == 0));
    if (due) {
      Pacing_Snapshot(&p, &s);
      CHECK(s.complete == Pacing_Complete(&p));
      CHECK(s.steps_per_sec == 60 && s.presented_per_sec == 60);
      CHECK(s.intervals == s.steps - (i <= 300 ? 1u : 0u));
      if (s.complete) CHECK(s.window_ns == 5 * kSecond && s.steps == 300);
    }
  }
  // A rewind never becomes an enormous unsigned duration.
  CHECK(!Pacing_Record(&p, 0, 0, 0, 0, true));
  CHECK(!p.steps && !Pacing_Complete(&p));
  CHECK(Pacing_Record(&p, 3 * kSecond, 0, 0, 0, true));
  CHECK(!Pacing_Record(&p, 3 * kSecond + kMs, 0, 0, 0, true));
  Pacing_Snapshot(&p, &s);
  CHECK(s.steps == 2 && s.intervals == 1 && s.max_ms == 1);
  // Explicit reset after loading, backgrounding or disabled collection.
  Pacing_Reset(&p, 600 * kSecond);
  CHECK(!Pacing_Record(&p, 600 * kSecond + kMs, 0, 0, 0, true));
  Pacing_Snapshot(&p, &s);
  CHECK(s.steps == 1 && !s.intervals && !s.over_budget && !s.max_ms);
  CHECK(Pacing_Record(&p, 605 * kSecond, 0, 0, 0, false));
  CHECK(!Pacing_Record(&p, 605 * kSecond + kMs, 0, 0, 0, true));
  Pacing_Snapshot(&p, &s);
  CHECK(s.steps == 1 && s.intervals == 1 && s.max_ms == 5000 && s.long_frames == 1);
}

static int CompareNs(const void *a, const void *b) {
  const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
  return (x > y) - (x < y);
}

static void TestCapacityAndRanks(void) {
  Pacing p;
  PacingStats s;
  uint64_t reference[kPacingMaxIntervals];
  uint64_t now = 0;
  Pacing_Reset(&p, now);
  Pacing_Record(&p, now, 0, 0, 0, true);
  for (int i = 0; i < kPacingMaxIntervals; i++) {
    // Mixed order and duplicates, with a known 100-entry first prefix.
    reference[i] = (i < 100 ? 100 - i : (i * 197) % 601) * UINT64_C(1000);
    now += reference[i];
    CHECK(Pacing_Record(&p, now, 0, 0, 0, true) == (i + 1 == kPacingMaxIntervals));
    if (i == 99) {
      Pacing_Snapshot(&p, &s);
      CHECK(s.p50_ms == 0.05 && s.p95_ms == 0.095 && s.p99_ms == 0.099 && s.max_ms == 0.1);
    }
  }
  const Pacing completed = p;
  CHECK(!Pacing_Record(&p, now + kMs, 0, 0, 0, true));
  Pacing_Snapshot(&p, &s);
  CHECK(!s.complete && s.steps == 1 && s.intervals == 1 && s.mean_ms == 1);
  qsort(reference, kPacingMaxIntervals, sizeof(reference[0]), CompareNs);
  Pacing_Snapshot(&completed, &s);
  CHECK(s.complete && s.intervals == 1024 && s.steps == 1025);
  CHECK(s.p50_ms == reference[511] / 1e6 && s.p95_ms == reference[972] / 1e6);
  CHECK(s.p99_ms == reference[1013] / 1e6 && s.max_ms == reference[1023] / 1e6);
  CHECK(completed.interval_ns[0] == 100000 && completed.interval_ns[1] == 99000);
}

static uint64_t Now(void) {
  struct timespec t;
  CHECK(clock_gettime(CLOCK_MONOTONIC, &t) == 0);
  return (uint64_t)t.tv_sec * kSecond + (uint64_t)t.tv_nsec;
}

static uint32_t RunLoop(bool enabled, int steps, double *cost) {
  Pacing p;
  Pacing_Reset(&p, 0);
  uint32_t state = 1;
  int samples = 0;
  const uint64_t begin = Now();
  for (int i = 1; i <= steps; ++i) {
    const uint64_t sim_start = enabled ? Now() : 0;
    state = state * 1664525u + 1013904223u;
    const uint64_t sim_end = enabled ? Now() : 0;
    const uint64_t render_start = enabled ? Now() : 0;
    state ^= state << 13;
    const uint64_t swap_start = enabled ? Now() : 0;
    state ^= state >> 17;
    if (enabled) {
      const uint64_t swap_end = Now();
      // Real host clock reads for phase timings, synthetic 60 Hz swap timestamps
      // to include the usual snapshot cadence without sleeping during measurement.
      if (Pacing_Record(&p, i * kSecond / 60, sim_end - sim_start, swap_start - render_start,
                        swap_end - swap_start, true)) {
        PacingStats s;
        Pacing_Snapshot(&p, &s);
        CHECK(s.presented_per_sec == 60 && s.p99_ms == 16.666667);
        ++samples;
      }
    }
  }
  *cost = (double)(Now() - begin) / steps;
  CHECK(samples == (enabled ? steps / 60 : 0));
  return state;
}

static int CompareCost(const void *a, const void *b) {
  const double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}

static void Benchmark(void) {
  enum { rounds = 9, steps = 300000 };
  double costs[3][rounds];
  for (int i = -1; i < rounds; ++i) {
    const int n = i < 0 ? 3000 : steps;
    double cost[2];
    int first = i % 2 == 0 ? 0 : 1;
    uint32_t a = RunLoop(first, n, &cost[first]);
    uint32_t b = RunLoop(!first, n, &cost[!first]);
    CHECK(a == b);
    if (i < 0) continue;
    costs[0][i] = cost[0];
    costs[1][i] = cost[1];
    costs[2][i] = cost[1] - cost[0];
  }
  printf("Host microbenchmark, %d alternating pairs x %d steps after warmup\n", rounds, steps);
  puts("On includes five CLOCK_MONOTONIC reads/step and synchronous snapshots every 60 steps.");
  const char *labels[] = {"off", "on", "paired overhead"};
  for (int i = 0; i < 3; i++) {
    qsort(costs[i], rounds, sizeof(double), CompareCost);
    printf("%s ns/step min %.2f median %.2f\n", labels[i], costs[i][0], costs[i][rounds / 2]);
  }
  printf("Accumulator %zu bytes, snapshot %zu bytes\n", sizeof(Pacing), sizeof(PacingStats));
}

int main(int argc, char **argv) {
  if (argc > 2 || (argc == 2 && strcmp(argv[1], "--benchmark"))) {
    fprintf(stderr, "Usage: %s [--benchmark]\n", argv[0]);
    return 2;
  }
  TestStepsAndSkips();
  TestBudgetEdges();
  TestBoundaries();
  TestCapacityAndRanks();
  puts("PASS pacing rates, skips, CPU means, budgets, percentiles, cadence, resets and capacity");
  if (argc == 2) Benchmark();
  return 0;
}
