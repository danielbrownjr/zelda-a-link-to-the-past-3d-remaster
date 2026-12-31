#include "pacing.h"
#include <string.h>

static const uint64_t kSecondNs = UINT64_C(1000000000);

bool Pacing_Complete(const Pacing *p) {
  return p->last_ns - p->start_ns >= 5 * kSecondNs || p->intervals == kPacingMaxIntervals;
}

void Pacing_Reset(Pacing *p, uint64_t start_ns) {
  *p = (Pacing){.start_ns = start_ns, .last_ns = start_ns};
}

bool Pacing_Record(Pacing *p, uint64_t now_ns, uint64_t sim_ns, uint64_t render_ns,
                   uint64_t swap_ns, bool presented) {
  if (now_ns < p->last_ns) {
    Pacing_Reset(p, now_ns);
    return false;
  }
  // A normal window boundary retains the last swap in this continuous segment.
  if (Pacing_Complete(p)) {
    p->start_ns = p->last_ns;
    p->steps = p->presented = p->intervals = 0;
    p->sim_ns = p->render_ns = p->swap_ns = 0;
  }
  const uint64_t previous_second = (p->last_ns - p->start_ns) / kSecondNs;
  p->last_ns = now_ns;
  p->steps++;
  p->sim_ns += sim_ns;
  if (presented) {
    if (p->have_swap)
      p->interval_ns[p->intervals++] = now_ns - p->last_swap_ns;
    p->last_swap_ns = now_ns;
    p->have_swap = true;
    p->presented++;
    p->render_ns += render_ns;
    p->swap_ns += swap_ns;
  }
  return Pacing_Complete(p) || (now_ns - p->start_ns) / kSecondNs != previous_second;
}

// Heap-sort a bounded snapshot copy. Recording stays constant-time, and sorting
// uses neither recursion nor a library sort which may allocate temporary storage.
static void SiftDown(uint64_t *v, uint32_t root, uint32_t n) {
  const uint64_t value = v[root];
  while (root * 2 + 1 < n) {
    uint32_t child = root * 2 + 1;
    if (child + 1 < n && v[child + 1] > v[child]) child++;
    if (v[child] <= value) break;
    v[root] = v[child];
    root = child;
  }
  v[root] = value;
}

static void Sort(uint64_t *v, uint32_t n) {
  for (uint32_t i = n / 2; i > 0; i--) SiftDown(v, i - 1, n);
  while (n > 1) {
    const uint64_t largest = v[0];
    v[0] = v[--n];
    v[n] = largest;
    SiftDown(v, 0, n);
  }
}

static double NearestRankMs(const uint64_t *sorted, uint32_t n, uint32_t percentile) {
  const uint32_t rank = (n * percentile + 99) / 100;
  return sorted[rank - 1] / 1e6;
}

void Pacing_Snapshot(const Pacing *p, PacingStats *out) {
  *out = (PacingStats){
    .window_ns = p->last_ns - p->start_ns,
    .steps = p->steps,
    .presented = p->presented,
    .skipped = p->steps - p->presented,
    .intervals = p->intervals,
    .complete = Pacing_Complete(p),
  };
  if (out->window_ns) {
    out->steps_per_sec = p->steps * 1e9 / out->window_ns;
    out->presented_per_sec = p->presented * 1e9 / out->window_ns;
  }
  if (p->steps) out->sim_ms = p->sim_ns / (p->steps * 1e6);
  if (p->presented) {
    out->render_ms = p->render_ns / (p->presented * 1e6);
    out->swap_ms = p->swap_ns / (p->presented * 1e6);
  }

  const uint32_t n = p->intervals;
  if (!n) return;
  uint64_t sorted[kPacingMaxIntervals];
  memcpy(sorted, p->interval_ns, n * sizeof(*sorted));
  Sort(sorted, n);
  uint64_t sum = 0;
  for (uint32_t i = 0; i < n; i++) {
    sum += sorted[i];
    // Exact comparisons with 1/60 s and 2/60 s for integer nanoseconds.
    if (sorted[i] > kSecondNs / 60) out->over_budget++;
    if (sorted[i] >= (2 * kSecondNs + 59) / 60) out->long_frames++;
  }
  out->mean_ms = sum / (n * 1e6);
  out->p50_ms = NearestRankMs(sorted, n, 50);
  out->p95_ms = NearestRankMs(sorted, n, 95);
  out->p99_ms = NearestRankMs(sorted, n, 99);
  out->max_ms = sorted[n - 1] / 1e6;
}
