#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Native Android and the Linux qualification harness share these observation points.
#if defined(__ANDROID__) || defined(__linux__)
#define POCKET_MEASURE 1

typedef enum {
  kQualUnknown, kQualPlay, kQualLoading, kQualTransition, kQualInterface,
  kQualPause, kQualSuspended, kQualSettings, kQualRecovery, kQualEnd, kQualFocus, kQualSurface
} QualPhase;

void Qual_Start(void);
uint64_t Qual_SessionMillis(void);  // same t_ms as a poll, without draining it
void Qual_Enable(bool active);
void Qual_ResetTimeline(void);  // Start a new recording after draining the overlay.
bool Qual_Enabled(void);
void Qual_Event(const char *name);  // Fixed, static event codes only. Never pass driver logs.
void Qual_Work(const char *name, uint64_t begin_ms);
unsigned Qual_TimerEpoch(void);
void Qual_GpuCapability(bool available);
void Qual_GpuSample(unsigned epoch, uint64_t time_ms, uint64_t ns);
void Qual_GpuDiscard(unsigned epoch, unsigned count);
void Qual_GpuPending(unsigned epoch, unsigned count);  // Submitted queries awaiting collection.
void Qual_Audio(const char *state);
void Qual_Graphics(const char *version, const char *vendor, const char *renderer,
                   bool floating, bool indexed, int targets, int buffers, int texture);
void Qual_SwapPolicy(int interval, bool manual_limit);

// Single SDL game thread. Neither the simulation nor the renderer reads diagnostic results.
QualPhase Qual_Classify(int module, int submodule);
void Qual_Boundary(QualPhase phase);
void Qual_BeginStep(QualPhase phase);
void Qual_EndSimulation(QualPhase phase);
void Qual_BeginRender(void);
void Qual_BeforeSwap(void);
void Qual_AfterSwap(void);
void Qual_EndStep(void);

// Only the diagnostics worker takes snapshots. Finish seals the current partial window.
enum { kQualJsonSize = 24576 };
bool Qual_Poll(char *out, size_t capacity, bool finish);
#endif
