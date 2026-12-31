#include "lifecycle.h"
#include "src/opengl.h"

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
    state->foreground = false;
    break;
  case SDL_APP_DIDENTERFOREGROUND:
    if (!state->foreground) PocketHyrule_Log("Activity foregrounded");
    state->foreground = true;
    state->redraw = true;
    break;
  case SDL_RENDER_DEVICE_RESET:
    state->reset = state->redraw = true;
    break;
  case SDL_WINDOWEVENT:
    switch (event->window.event) {
    case SDL_WINDOWEVENT_FOCUS_LOST:
      state->focused = false;
      break;
    case SDL_WINDOWEVENT_FOCUS_GAINED:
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

PocketFrameState PocketLifecycle_Frame(PocketLifecycle *state, SDL_Window *window) {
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
    state->redraw = true;
    PocketHyrule_Log("Graphics context rebuilt");
  }
  const bool active = visible && OpenGLRenderer_ContextIsCurrent(window);
  if (active != state->active) {
    PocketHyrule_Log(active ? "Surface active" : "Surface suspended");
    state->redraw = active;
    state->active = active;
  }
  return active ? kPocketFrameReady : kPocketFrameSuspended;
}
