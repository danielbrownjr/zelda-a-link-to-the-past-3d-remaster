// Linux host tests. See android/tests/run-qualification.sh. No Android or GL context is needed.
#define _POSIX_C_SOURCE 200809L
#include "src/qualification.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint64_t now;
static bool synthetic;
int __real_clock_gettime(clockid_t, struct timespec *);
int __wrap_clock_gettime(clockid_t id, struct timespec *ts) {
  if (!synthetic) return __real_clock_gettime(id, ts);
  assert(id == CLOCK_MONOTONIC);
  *ts = (struct timespec){now / 1000000000, now % 1000000000};
  return 0;
}

static char json[kQualJsonSize];

static void Frame(bool draw) {
  if (!Qual_Enabled()) return;
  Qual_BeginStep(Qual_Classify(7, 0));
  now += 2000000;
  Qual_EndSimulation(kQualPlay);
  if (draw) {
    Qual_BeginRender();
    now += 3000000;
    Qual_BeforeSwap();
    now += 4000000;
    Qual_AfterSwap();
  }
  Qual_EndStep();
}

static void Dump(bool close) {
  assert(Qual_Poll(json, sizeof(json), close));
  char prefix[64];
  snprintf(prefix, sizeof(prefix), "{\"t_ms\":%llu,", (unsigned long long)Qual_SessionMillis());
  assert(strncmp(json, prefix, strlen(prefix)) == 0);
  puts(json);
}

static void Fixture(void) {
  synthetic = true;
  now = 1000000000;
  Qual_Start();
  now += 12345999999ULL;
  const uint64_t start = Qual_SessionMillis();
  assert(start == 12345);
  now += 3723004000000ULL;
  for (int i = 0; i < 1000; ++i) assert(Qual_SessionMillis() - start == 3723004);
  assert(Qual_Poll(json, sizeof(json), false));
  assert(strstr(json, "\"t_ms\":3735349,") && !Qual_Enabled());
  now += 1;
  assert(Qual_SessionMillis() == 3735350);
  now = 1000000000;
  Qual_Start();
  assert(!Qual_Enabled());
  assert(Qual_Classify(8, 0) == kQualLoading && Qual_Classify(7, 1) == kQualTransition);
  assert(Qual_Classify(14, 0) == kQualInterface && Qual_Classify(9, 0) == kQualPlay);
  Qual_Graphics("OpenGL ES 3.2", "Vendor", "GPU\"\n", true, true, 4, 2, 4096);
  Qual_SwapPolicy(1, true);
  Qual_Audio("open");
  Frame(true);
  Dump(false);
  Qual_Enable(true);
  Frame(true);
  now += 11000000;
  Frame(false);
  now += 9000000;
  Frame(true);
  Dump(false);
  Qual_Boundary(kQualSuspended);
  const uint64_t before = Qual_SessionMillis();
  now += UINT64_C(300000000000);
  assert(Qual_SessionMillis() == before + 300000);
  Qual_Boundary(kQualSuspended);
  Frame(true);
  Dump(false);
  Qual_BeginStep(kQualPlay);
  Qual_EndSimulation(kQualLoading);
  Qual_EndStep();
  now += 1000000000;
  Qual_BeginStep(kQualLoading);
  Qual_EndSimulation(kQualPlay);
  Qual_EndStep();
  Frame(true);
  Qual_Boundary(kQualSettings);
  Qual_Boundary(kQualPause);
  Dump(true);
  // Disabling or sealing between a draw and swap return must invalidate that step.
  Qual_BeginStep(kQualPlay);
  Qual_EndSimulation(kQualPlay);
  Qual_BeginRender();
  Qual_BeforeSwap();
  Qual_Enable(false);
  Qual_Enable(true);
  Qual_AfterSwap();
  Qual_EndStep();
  Dump(false);
  for (int i = 0; i < 10; ++i) {
    Frame(true);
    Qual_Boundary(kQualTransition);
  }
  for (int i = 0; i < 100; ++i) Qual_Event("input_released");
  Dump(true);
  Dump(false);
  assert(!Qual_Poll(json, 8, false));
  Frame(true);
  Qual_Boundary(kQualEnd);
  Dump(true);
}

static void Gaps(void) {
  synthetic = true;
  now = 1000000000;
  Qual_Start();
  Qual_Enable(true);
  Qual_ResetTimeline();
  const unsigned epoch = Qual_TimerEpoch();
  Qual_GpuCapability(true);
  Frame(true);
  now += 110000000;
  Frame(false);
  Frame(true);
  const uint64_t mesh = Qual_SessionMillis();
  now += 28000000;
  Qual_Work("room_mesh", mesh);
  Qual_Boundary(kQualFocus);
  assert(Qual_Poll(json, sizeof(json), true)); // UI seal before SDL's next swap
  assert(strstr(json, "\"phase\":\"play\"") && strstr(json, "\"duration_ms\":121.000"));
  assert(strstr(json, "\"name\":\"room_mesh\",\"duration_ms\":28"));
  now += 750000000;
  Frame(true);
  const unsigned resumed = Qual_TimerEpoch();
  assert(resumed != epoch);
  Qual_GpuSample(epoch, 0, 1000);
  Qual_GpuSample(resumed, Qual_SessionMillis(), 250000);
  Qual_GpuDiscard(resumed, 2);
  Qual_GpuPending(resumed, 3);
  Qual_GpuPending(epoch, 5); // Previous recording's late update must not leak.
  assert(Qual_Poll(json, sizeof(json), false));
  assert(strstr(json, "\"phase\":\"focus_lost\"") && strstr(json, "\"duration_ms\":787.000"));
  assert(strstr(json, "\"start_phase\":\"play\""));
  assert(strstr(json, "\"supported\":true,\"samples\":1,\"discarded\":2"));
  assert(strstr(json, "\"pending\":3,"));
  assert(strstr(json, "\"mean_ms\":0.250000"));
  assert(Qual_Poll(json, sizeof(json), false));
  assert(strstr(json, "\"pending\":3,") && strstr(json, "\"samples\":0,"));
  Qual_ResetTimeline();
  now += 500000000;
  Frame(true);
  assert(Qual_Poll(json, sizeof(json), false));
  assert(strstr(json, "\"gaps\":[]") && strstr(json, "\"mean_ms\":null") && strstr(json, "\"pending\":0,"));

  // AR-01: the step following a stall enters a transition before it presents.
  const uint64_t start = Qual_SessionMillis();
  now += 300000000;
  Qual_BeginStep(kQualPlay);
  Qual_EndSimulation(kQualTransition);
  Qual_BeginRender();
  Qual_BeforeSwap();
  Qual_AfterSwap();
  Qual_EndStep();
  assert(Qual_Poll(json, sizeof(json), false));
  char expected[256];
  snprintf(expected, sizeof(expected),
           "\"gaps\":[{\"t_ms\":%llu,\"start_ms\":%llu,\"duration_ms\":300.000,"
           "\"phase\":\"transition\",\"start_phase\":\"play\",\"complete\":true",
           (unsigned long long)(start + 300), (unsigned long long)start);
  assert(strstr(json, expected));
  puts("PASS 300 ms play-origin stall crossing a transition, start and end on the session clock");

  // Both reports of an open interval retain its origin through intervening changes.
  now += 1000000000;
  Qual_Boundary(kQualLoading);
  assert(Qual_Poll(json, sizeof(json), false));
  assert(strstr(json, "\"phase\":\"loading\",\"start_phase\":\"transition\",\"complete\":false"));
  assert(Qual_Poll(json, sizeof(json), false) && strstr(json, "\"gaps\":[]"));
  Qual_Boundary(kQualSurface);
  Frame(true);
  assert(Qual_Poll(json, sizeof(json), false));
  assert(strstr(json, "\"phase\":\"surface_unavailable\",\"start_phase\":\"transition\",\"complete\":true"));
  assert(strstr(json, "\"duration_ms\":1009.000"));
  puts("PASS pending gauge survives polls, epoch reset and ongoing gap completion");
  Qual_Enable(false);
  synthetic = false;
}

static void *Poller(void *unused) {
  (void)unused;
  for (int i = 0; i < 1000; ++i) {
    Qual_Enable(i % 7 != 0);
    assert(Qual_Poll(json, sizeof(json), i % 9 == 0));
  }
  return NULL;
}

static uint64_t RealTime(void) {
  struct timespec ts;
  __real_clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

static int Compare(const void *a, const void *b) {
  double av = *(const double *)a, bv = *(const double *)b;
  return (av > bv) - (av < bv);
}

static void Benchmark(void) {
  Qual_Start();
  pthread_t thread;
  assert(pthread_create(&thread, NULL, Poller, NULL) == 0);
  for (int i = 0; i < 50000; ++i) Frame(i % 5 != 0);
  assert(pthread_join(thread, NULL) == 0);
  puts("PASS concurrent enable, boundary, polling and collection");
  enum { rounds = 9, steps = 120000 };
  double cost[3][rounds];
  for (int trial = -1; trial < rounds; ++trial) {
    for (int mode = 0; mode < 3; ++mode) {
      int index = (mode + trial + 3) % 3;
      Qual_Enable(false);
      Qual_Enable(index != 0);
      uint64_t begin = RealTime();
      for (int i = 1; i <= steps; i++) {
        Frame(true);
        if (index == 2 && i % 60 == 0) {
          // Close every 300 steps to model a five-second recording at 60 Hz.
          assert(Qual_Poll(json, sizeof(json), i % 300 == 0));
        }
      }
      double ns = (RealTime() - begin) / (double)steps;
      if (trial >= 0) cost[index][trial] = ns;
    }
  }
  puts("Linux host, synthetic hook loop, 9 rotating rounds x 120000 steps after warmup");
  const char *names[] = {"disabled gate", "enabled hooks", "hooks and native JSON every 60 steps"};
  for (int i = 0; i < 3; i++) {
    qsort(cost[i], rounds, sizeof(double), Compare);
    printf("%s ns/step min %.2f median %.2f\n", names[i], cost[i][0], cost[i][rounds / 2]);
  }
}

int main(int argc, char **argv) {
  if (argc == 2 && !strcmp(argv[1], "--benchmark")) Benchmark();
  else if (argc == 2 && !strcmp(argv[1], "--gaps")) Gaps();
  else Fixture();
  return 0;
}
