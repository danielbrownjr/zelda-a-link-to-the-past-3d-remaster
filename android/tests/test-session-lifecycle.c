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
static int width = 480, recoveries, errors, boundaries, activations;
static bool current = true, lost, adopting, fail;

Uint32 SDL_GetWindowFlags(SDL_Window *w) { (void)w; return flags; }
void SDL_GL_GetDrawableSize(SDL_Window *w, int *x, int *y) {
  (void)w;
  *x = width;
  *y = 320;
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
  assert(PocketLifecycle_Frame(s, NULL) == expected);
}

int main(void) {
  PocketLifecycle state = PocketLifecycle_Start(NULL);
  assert(!PocketLifecycle_TakeQuickDrawInterrupt());
  Java_com_danielbrownjr_pockethyrule_EngineActivity_interruptQuickDraw(NULL, NULL);
  assert(PocketLifecycle_TakeQuickDrawInterrupt());
  assert(!PocketLifecycle_TakeQuickDrawInterrupt());
  assert(PocketLifecycle_Frame(&state, NULL) == kPocketFrameReady);
  assert(!PocketLifecycle_TakeSettings());
  dispatch(&state, SDL_WINDOWEVENT, SDL_WINDOWEVENT_FOCUS_LOST, kPocketFrameSuspended);
  for (int i = 0; i < 2; ++i)
    Java_com_danielbrownjr_pockethyrule_EngineActivity_requestGameSettings(NULL, NULL);
  dispatch(&state, SDL_APP_DIDENTERBACKGROUND, 0, kPocketFrameSuspended);
  dispatch(&state, SDL_WINDOWEVENT, SDL_WINDOWEVENT_FOCUS_GAINED, kPocketFrameSuspended);
  width = 0;
  dispatch(&state, SDL_APP_DIDENTERFOREGROUND, 0, kPocketFrameSuspended);
  width = 960;
  dispatch(&state, SDL_WINDOWEVENT, SDL_WINDOWEVENT_SIZE_CHANGED, kPocketFrameReady);
  assert(recoveries == 0 && activations == 2 && boundaries >= 2);
  assert(PocketLifecycle_TakeSettings() && !PocketLifecycle_TakeSettings());

  flags |= SDL_WINDOW_HIDDEN;
  dispatch(&state, SDL_RENDER_DEVICE_RESET, 0, kPocketFrameSuspended);
  assert(state.reset && !recoveries);
  flags &= ~SDL_WINDOW_HIDDEN;
  dispatch(&state, SDL_WINDOWEVENT, SDL_WINDOWEVENT_EXPOSED, kPocketFrameReady);
  assert(recoveries == 1 && adopting && !state.reset);
  current = false;
  assert(PocketLifecycle_Frame(&state, NULL) == kPocketFrameSuspended);
  lost = true;
  assert(PocketLifecycle_Frame(&state, NULL) == kPocketFrameReady);
  assert(recoveries == 2 && !adopting && !errors);
  fail = lost = true;
  assert(PocketLifecycle_Frame(&state, NULL) == kPocketFrameFailed);
  assert(recoveries == 3 && errors == 1);
  puts("PASS session request coalescing, pause, visibility, adoption, replacement and failed recovery");
}
