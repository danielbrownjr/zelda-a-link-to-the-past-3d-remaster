#include "lifecycle.h"
#include <jni.h>
#include "src/opengl.h"
#include "src/qualification.h"

// UI requests do not call game code or touch its context. Consume once,
// after SDL regains focus and its current surface.
static SDL_atomic_t settings_requested;
static SDL_atomic_t interrupt_quick_draw;

JNIEXPORT void JNICALL
Java_com_danielbrownjr_pockethyrule_EngineActivity_interruptQuickDraw(JNIEnv *env, jclass type) {
  (void)env;
  (void)type;
  SDL_AtomicSet(&interrupt_quick_draw, 1);
}

bool PocketLifecycle_TakeQuickDrawInterrupt(void) {
  return SDL_AtomicGet(&interrupt_quick_draw) && SDL_AtomicSet(&interrupt_quick_draw, 0);
}

JNIEXPORT void JNICALL
Java_com_danielbrownjr_pockethyrule_EngineActivity_requestGameSettings(JNIEnv *env, jclass type) {
  (void)env;
  (void)type;
  SDL_AtomicSet(&settings_requested, 1);
}

bool PocketLifecycle_TakeSettings(void) {
  return SDL_AtomicGet(&settings_requested) && SDL_AtomicSet(&settings_requested, 0);
}


PocketLifecycle PocketLifecycle_Start(SDL_Window *window) {
  return (PocketLifecycle){
    .foreground = true,
    .focused = (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0,
    .redraw = true,
  };
}

void PocketLifecycle_Event(PocketLifecycle *state, const SDL_Event *event) {
  switch (event->type) {
  case SDL_APP_WILLENTERBACKGROUND:
  case SDL_APP_DIDENTERBACKGROUND:
    if (state->foreground) PocketHyrule_Log("Activity backgrounded");
    Qual_Boundary(kQualSuspended);
    // SDL can deliver both sides of an interruption in one event drain.
    if (state->active) state->resume_pending = true;
    state->foreground = false;
    break;
  case SDL_APP_DIDENTERFOREGROUND:
    if (!state->foreground) PocketHyrule_Log("Activity foregrounded");
    state->foreground = true;
    state->redraw = true;
    break;
  case SDL_RENDER_DEVICE_RESET:
    Qual_Event("render_device_reset");
    state->reset = state->redraw = true;
    break;
  case SDL_WINDOWEVENT:
    switch (event->window.event) {
    case SDL_WINDOWEVENT_FOCUS_LOST:
      Qual_Boundary(kQualFocus);
      if (state->active) state->resume_pending = true;
      state->focused = false;
      break;
    case SDL_WINDOWEVENT_FOCUS_GAINED:
      Qual_Event("focus_gained");
      state->focused = state->redraw = true;
      break;
    case SDL_WINDOWEVENT_EXPOSED:
    case SDL_WINDOWEVENT_RESTORED:
    case SDL_WINDOWEVENT_SIZE_CHANGED:
      state->redraw = true;
      break;
    }
    break;
  }
}

PocketFrameState PocketLifecycle_Frame(PocketLifecycle *state, SDL_Window *window, Uint32 *deadline, int *skipped) {
  int width = 0, height = 0;
  SDL_GL_GetDrawableSize(window, &width, &height);
  const Uint32 flags = SDL_GetWindowFlags(window);
  const bool visible = state->foreground && state->focused && width > 0 && height > 0 &&
    !(flags & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED));

  if (visible && (state->reset || OpenGLRenderer_ContextLost())) {
    const bool replaced_by_sdl = state->reset;
    state->reset = false;
    if (!OpenGLRenderer_RecoverLostContext(window, replaced_by_sdl)) {
      PocketHyrule_LogSdlError("Graphics recovery failed. Reopen the session to try again.");
      return kPocketFrameFailed;
    }
    state->redraw = state->resume_pending = true;
    PocketHyrule_Log("Graphics context rebuilt");
  }
  const bool active = visible && OpenGLRenderer_ContextIsCurrent(window);
  if (active != state->active) {
    Qual_Event(active ? "surface_active" : "surface_suspended");
    PocketHyrule_Log(active ? "Surface active" : "Surface suspended");
    if (!active) state->resume_pending = true;
    state->redraw = active;
    state->active = active;
  }
  if (active && state->resume_pending) {
    // The Android event pump may have blocked long after the last paused
    // iteration. Time spent suspended is not missed gameplay work.
    if (deadline) *deadline = SDL_GetTicks();
    if (skipped) *skipped = 0;
    OpenGLRenderer_ResumePresentation();
    state->resume_pending = false;
  }
  if (!active)
    Qual_Boundary(!state->foreground ? kQualSuspended : !state->focused ? kQualFocus : kQualSurface);
  return active ? kPocketFrameReady : kPocketFrameSuspended;
}
