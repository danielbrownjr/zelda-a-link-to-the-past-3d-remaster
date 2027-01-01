// Drive the Android frame gate with synthetic SDL window and renderer state.
#include <assert.h>
#include <jni.h>
#include <stdio.h>
#include <string.h>
#include "lifecycle.h"
#include "src/opengl.h"
#include "src/qualification.h"

JNIEXPORT void JNICALL
Java_com_danielbrownjr_pockethyrule_EngineActivity_requestGameSettings(JNIEnv *, jclass);

JNIEXPORT void JNICALL
Java_com_danielbrownjr_pockethyrule_EngineActivity_interruptQuickDraw(JNIEnv *, jclass);

static Uint32 flags = SDL_WINDOW_INPUT_FOCUS;
static Uint32 now = 500, deadline = 200;
static int skipped = 2, rebinds;
static int width = 480, recoveries, errors, boundaries, activations;
static bool current = true, lost, adopting, fail;

Uint32 SDL_GetWindowFlags(SDL_Window *w) { (void)w; return flags; }
void SDL_GL_GetDrawableSize(SDL_Window *w, int *x, int *y) {
  (void)w;
  *x = width;
  *y = 320;
}
Uint32 SDL_GetTicks(void) { return now; }
void OpenGLRenderer_ResumePresentation(void) {
  assert(current && !lost && width && !(flags & SDL_WINDOW_HIDDEN));
  ++rebinds;
}
bool OpenGLRenderer_ContextLost(void) { return lost; }
bool OpenGLRenderer_ContextIsCurrent(SDL_Window *w) { (void)w; return current; }
bool OpenGLRenderer_RecoverLostContext(SDL_Window *w, bool replaced) {
  (void)w;
  ++recoveries;
  adopting = replaced;
  lost = fail;
  return current = !fail;
}
void Qual_Event(const char *name) {
  if (!strcmp(name, "surface_active")) ++activations;
}
void Qual_Boundary(QualPhase phase) {
  assert(phase == kQualSuspended || phase == kQualFocus || phase == kQualSurface);
  ++boundaries;
}
void PocketHyrule_Log(const char *msg) { assert(*msg); }
void PocketHyrule_LogSdlError(const char *msg) { assert(*msg); ++errors; }

static void dispatch(PocketLifecycle *s, Uint32 type, Uint8 detail, PocketFrameState expected) {
  SDL_Event event = { .window = { .type = type, .event = detail } };
  PocketLifecycle_Event(s, &event);
  assert(PocketLifecycle_Frame(s, NULL, &deadline, &skipped) == expected);
}

int main(void) {
  PocketLifecycle state = PocketLifecycle_Start(NULL);
  assert(!PocketLifecycle_TakeQuickDrawInterrupt());
  Java_com_danielbrownjr_pockethyrule_EngineActivity_interruptQuickDraw(NULL, NULL);
  assert(PocketLifecycle_TakeQuickDrawInterrupt());
  assert(!PocketLifecycle_TakeQuickDrawInterrupt());
  assert(PocketLifecycle_Frame(&state, NULL, &deadline, &skipped) == kPocketFrameReady);
  assert(!rebinds && deadline == 200 && skipped == 2);
  assert(!PocketLifecycle_TakeSettings());
  dispatch(&state, SDL_WINDOWEVENT, SDL_WINDOWEVENT_FOCUS_LOST, kPocketFrameSuspended);
  for (int i = 0; i < 2; ++i)
    Java_com_danielbrownjr_pockethyrule_EngineActivity_requestGameSettings(NULL, NULL);
  dispatch(&state, SDL_APP_DIDENTERBACKGROUND, 0, kPocketFrameSuspended);
  dispatch(&state, SDL_WINDOWEVENT, SDL_WINDOWEVENT_FOCUS_GAINED, kPocketFrameSuspended);
  width = 0;
  dispatch(&state, SDL_APP_DIDENTERFOREGROUND, 0, kPocketFrameSuspended);
  // Model SDL_SemWait in the Android event pump after the last paused tick.
  now += 4500;
  assert(!rebinds && deadline == 200 && skipped == 2);
  width = 960;
  dispatch(&state, SDL_WINDOWEVENT, SDL_WINDOWEVENT_SIZE_CHANGED, kPocketFrameReady);
  assert(recoveries == 0 && activations == 2 && boundaries >= 2);
  assert(rebinds == 1 && deadline == now && skipped == 0);
  now += 20;
  dispatch(&state, SDL_WINDOWEVENT, SDL_WINDOWEVENT_FOCUS_GAINED, kPocketFrameReady);
  dispatch(&state, SDL_WINDOWEVENT, SDL_WINDOWEVENT_EXPOSED, kPocketFrameReady);
  assert(rebinds == 1 && deadline == now - 20);
  assert(PocketLifecycle_TakeSettings() && !PocketLifecycle_TakeSettings());

  flags |= SDL_WINDOW_HIDDEN;
  dispatch(&state, SDL_RENDER_DEVICE_RESET, 0, kPocketFrameSuspended);
  assert(state.reset && !recoveries);
  flags &= ~SDL_WINDOW_HIDDEN;
  dispatch(&state, SDL_WINDOWEVENT, SDL_WINDOWEVENT_EXPOSED, kPocketFrameReady);
  assert(recoveries == 1 && adopting && !state.reset);
  assert(rebinds == 2 && deadline == now);
  now += 1200;
  skipped = 3;
  current = false;
  assert(PocketLifecycle_Frame(&state, NULL, &deadline, &skipped) == kPocketFrameSuspended);
  lost = true;
  assert(PocketLifecycle_Frame(&state, NULL, &deadline, &skipped) == kPocketFrameReady);
  assert(recoveries == 2 && !adopting && !errors);
  assert(rebinds == 3 && deadline == now && !skipped);
  now += 1000;
  fail = lost = true;
  assert(PocketLifecycle_Frame(&state, NULL, &deadline, &skipped) == kPocketFrameFailed);
  assert(recoveries == 3 && errors == 1);
  assert(rebinds == 3 && deadline == now - 1000);
  puts("PASS one deadline rebase per successful reactivation, none on duplicate focus or recovery failure");
  puts("PASS session request coalescing, pause, visibility, adoption, replacement and failed recovery");
}
