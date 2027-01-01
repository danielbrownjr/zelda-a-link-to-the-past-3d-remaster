#include "qualification.h"
#ifdef POCKET_MEASURE
#include "pacing.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
  char vendor[96], renderer[128], version[96];
  int targets, buffers, texture, swap_interval;
  bool floating, indexed, manual_limit;
  const char *audio;
} Device;

typedef struct {
  uint64_t time;
  const char *name;
} Event;

typedef struct {
  Device device;
  uint64_t origin;
  Pacing current, windows[8];
  Event events[64];
  unsigned window_count, event_count, dropped;
} Report;

static Report report;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_bool enabled;
static _Atomic uint64_t session_origin;
static QualPhase phase;
static unsigned generation;

// Only the SDL thread touches the in-flight step. A toggle during a draw invalidates
// its generation. In particular, the worker never waits for GL, swap or the audio lock.
static struct {
  bool active;
  unsigned generation;
  uint64_t begin, simulated, draw, swap, returned;
} step;

static uint64_t Now(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

static uint64_t Millis(uint64_t ns, uint64_t origin) {
  return ns > origin ? (ns - origin) / 1000000 : 0;
}

// Read-only draw-time clock. No report lock, queue drain or window reset.
uint64_t Qual_SessionMillis(void) {
  uint64_t origin = atomic_load(&session_origin);
  return Millis(Now(), origin);
}

void Qual_Start(void) {
  pthread_mutex_lock(&lock);
  atomic_store(&session_origin, Now());
  report = (Report){.device = {.swap_interval = -1, .audio = "unknown"}};
  phase = kQualUnknown;
  generation++;
  step.active = false;
  pthread_mutex_unlock(&lock);
}

bool Qual_Enabled(void) {
  return atomic_load_explicit(&enabled, memory_order_relaxed);
}

void Qual_Enable(bool active) {
  pthread_mutex_lock(&lock);
  if (active != Qual_Enabled()) {
    generation++;
    phase = kQualUnknown;
    report.event_count = report.window_count = report.dropped = 0;
    Pacing_Reset(&report.current, 0);
    atomic_store_explicit(&enabled, active, memory_order_relaxed);
  }
  pthread_mutex_unlock(&lock);
}

static void PushEvent(const char *name) {
  if (report.event_count < sizeof(report.events) / sizeof(Event))
    report.events[report.event_count++] = (Event){Now(), name};
  else
    report.dropped++;
}

void Qual_Event(const char *name) {
  if (!Qual_Enabled()) return;
  pthread_mutex_lock(&lock);
  if (Qual_Enabled()) PushEvent(name);
  pthread_mutex_unlock(&lock);
}

void Qual_Audio(const char *state) {
  pthread_mutex_lock(&lock);
  report.device.audio = state;
  pthread_mutex_unlock(&lock);
}

// Store bounded printable ASCII for JNI and JSON. No driver messages, paths or game data.
static void Label(char *dst, size_t n, const char *src) {
  if (!src) src = "unknown";
  while (--n && *src) {
    unsigned char c = *src++;
    *dst++ = c < 32 || c > 126 || c == '"' || c == '\\' ? '?' : c;
  }
  *dst = 0;
}

void Qual_Graphics(const char *version, const char *vendor, const char *renderer,
                   bool floating, bool indexed, int targets, int buffers, int texture) {
  pthread_mutex_lock(&lock);
  Device *d = &report.device;
  Label(d->version, sizeof(d->version), version);
  Label(d->vendor, sizeof(d->vendor), vendor);
  Label(d->renderer, sizeof(d->renderer), renderer);
  d->floating = floating;
  d->indexed = indexed;
  d->targets = targets;
  d->buffers = buffers;
  d->texture = texture;
  d->swap_interval = -1;
  pthread_mutex_unlock(&lock);
}

void Qual_SwapPolicy(int interval, bool manual_limit) {
  pthread_mutex_lock(&lock);
  report.device.swap_interval = interval;
  report.device.manual_limit = manual_limit;
  if (Qual_Enabled()) PushEvent(interval < 0 ? "swap_policy_unavailable" : "swap_policy");
  pthread_mutex_unlock(&lock);
}

// The normal dungeon and overworld update paths in src/misc.c use submodule zero.
// Treat other submodules conservatively. Delimit both edges of every excluded span.
QualPhase Qual_Classify(int module, int submodule) {
  switch (module) {
  case 7: case 9: case 11: return submodule ? kQualTransition : kQualPlay;
  case 5: case 6: case 8: case 10: case 17: case 23: return kQualLoading;
  case 15: case 16: case 21: return kQualTransition;
  default: return kQualInterface;
  }
}

static void QueueWindow(void) {
  if (report.window_count < sizeof(report.windows) / sizeof(Pacing))
    report.windows[report.window_count++] = report.current;
  else
    report.dropped++;
}

static void Seal(void) {
  if (report.current.steps && !Pacing_Complete(&report.current)) QueueWindow();
  Pacing_Reset(&report.current, 0);
  phase = kQualUnknown;
  generation++;
}

static void ChangePhase(QualPhase next) {
  static const char *const names[] = {
    "unknown", "play", "loading", "transition", "interface", "paused",
    "suspended", "settings", "context_recovery", "session_end"
  };
  if (phase == next) return;
  Seal();
  phase = next;
  PushEvent(names[next]);
}

void Qual_Boundary(QualPhase next) {
  if (!Qual_Enabled()) return;
  pthread_mutex_lock(&lock);
  if (Qual_Enabled()) ChangePhase(next);
  pthread_mutex_unlock(&lock);
}

void Qual_BeginStep(QualPhase next) {
  step.active = false;
  if (!Qual_Enabled()) return;
  pthread_mutex_lock(&lock);
  if (Qual_Enabled()) {
    ChangePhase(next);
    step.active = next == kQualPlay;
    if (step.active) {
      step.generation = generation;
      step.draw = step.swap = step.returned = 0;
      step.begin = Now();
      if (!report.current.steps) Pacing_Reset(&report.current, step.begin);
    }
  }
  pthread_mutex_unlock(&lock);
}

void Qual_EndSimulation(QualPhase next) {
  if (!step.active) return;
  if (next != kQualPlay) {
    step.active = false;
    Qual_Boundary(next);
    return;
  }
  step.simulated = Now();
}

void Qual_BeginRender(void) {
  if (step.active) step.draw = Now();
}

void Qual_BeforeSwap(void) {
  if (step.active && step.draw) step.swap = Now();
}

void Qual_AfterSwap(void) {
  if (step.active && step.swap) step.returned = Now();
}

void Qual_EndStep(void) {
  if (!step.active) return;
  step.active = false;
  const bool swapped = step.returned != 0;
  const uint64_t end = swapped ? step.returned : Now();
  pthread_mutex_lock(&lock);
  if (generation == step.generation && Qual_Enabled()) {
    Pacing_Record(&report.current, end, step.simulated - step.begin,
                  swapped ? step.swap - step.draw : 0, swapped ? end - step.swap : 0, swapped);
    if (Pacing_Complete(&report.current)) QueueWindow();
    if (!swapped && step.draw) PushEvent("draw_without_swap");
  }
  pthread_mutex_unlock(&lock);
}

typedef struct {
  char *next;
  size_t remaining;
} Buffer;

static void Append(Buffer *b, const char *fmt, ...) {
  if (!b->remaining) return;
  va_list args;
  va_start(args, fmt);
  int n = vsnprintf(b->next, b->remaining, fmt, args);
  va_end(args);
  if (n < 0 || (size_t)n >= b->remaining) {
    b->remaining = 0;
    return;
  }
  b->next += n;
  b->remaining -= n;
}

static void Summary(Buffer *b, const Pacing *p, uint64_t origin) {
  PacingStats s;
  Pacing_Snapshot(p, &s);
  Append(b, "{\"t_ms\":%llu,\"duration_ms\":%.3f,\"steps\":%u,\"presented\":%u,"
            "\"skipped\":%u,\"intervals\":%u,\"over_budget\":%u,\"long_frames\":%u,"
            "\"steps_per_sec\":%.3f,\"presented_per_sec\":%.3f,\"mean_ms\":%.3f,"
            "\"p50_ms\":%.3f,\"p95_ms\":%.3f,\"p99_ms\":%.3f,\"max_ms\":%.3f,"
            "\"sim_ms\":%.3f,\"render_ms\":%.3f,\"swap_ms\":%.3f}",
         (unsigned long long)Millis(p->last_ns, origin), s.window_ns / 1e6, s.steps, s.presented,
         s.skipped, s.intervals, s.over_budget, s.long_frames, s.steps_per_sec, s.presented_per_sec,
         s.mean_ms, s.p50_ms, s.p95_ms, s.p99_ms, s.max_ms, s.sim_ms, s.render_ms, s.swap_ms);
}

bool Qual_Poll(char *out, size_t capacity, bool finish) {
  // Copy under the lock. Percentiles, serialization, JNI and storage are all off the game thread.
  Report *r = malloc(sizeof(*r));
  if (!r) return false;
  pthread_mutex_lock(&lock);
  if (finish) Seal();
  uint64_t now = Now();
  r->origin = atomic_load(&session_origin);
  r->device = report.device;
  r->current = report.current;
  r->window_count = report.window_count;
  r->event_count = report.event_count;
  r->dropped = report.dropped;
  memcpy(r->windows, report.windows, r->window_count * sizeof(Pacing));
  memcpy(r->events, report.events, r->event_count * sizeof(Event));
  report.event_count = report.window_count = report.dropped = 0;
  pthread_mutex_unlock(&lock);

  const Device *d = &r->device;
  Buffer b = {out, capacity};
  Append(&b, "{\"t_ms\":%llu,\"dropped\":%u,\"gpu\":{\"vendor\":\"%s\",\"renderer\":\"%s\","
             "\"gles\":\"%s\",\"float\":%s,\"indexed\":%s,\"targets\":%d,\"buffers\":%d,"
             "\"texture\":%d,\"swap_interval\":%d,\"manual_limit\":%s,\"audio\":\"%s\"},\"events\":[",
         (unsigned long long)Millis(now, r->origin), r->dropped, d->vendor, d->renderer, d->version,
         d->floating ? "true" : "false", d->indexed ? "true" : "false",
         d->targets, d->buffers, d->texture, d->swap_interval,
         d->manual_limit ? "true" : "false", d->audio ? d->audio : "unknown");
  for (unsigned i = 0; i < r->event_count; i++)
    Append(&b, "%s{\"t_ms\":%llu,\"name\":\"%s\"}", i ? "," : "",
           (unsigned long long)Millis(r->events[i].time, r->origin), r->events[i].name);
  Append(&b, "],\"windows\":[");
  for (unsigned i = 0; i < r->window_count; i++) {
    if (i) Append(&b, ",");
    Summary(&b, &r->windows[i], r->origin);
  }
  Append(&b, "],\"live\":");
  if (r->current.steps) Summary(&b, &r->current, r->origin);
  else Append(&b, "null");
  // Only the UI consumes this bounded tail. A reset leaves no stale history.
  Append(&b, ",\"history_ms\":[");
  const uint32_t n = r->current.intervals;
  const uint32_t first = n > 32 ? n - 32 : 0;
  for (uint32_t i = first; i < n; ++i)
    Append(&b, "%s%.6f", i == first ? "" : ",", r->current.interval_ns[i] / 1e6);
  Append(&b, "]}");
  free(r);
  return b.remaining != 0;
}
#endif
