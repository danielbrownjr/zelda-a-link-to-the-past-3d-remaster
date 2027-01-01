#pragma once

#include <SDL.h>
#include <stdbool.h>

typedef struct PocketLifecycle {
  bool foreground;
  bool focused;
  bool active;
  bool reset;
  bool redraw;
  bool resume_pending;
} PocketLifecycle;

typedef enum PocketFrameState {
  kPocketFrameSuspended,
  kPocketFrameReady,
  kPocketFrameFailed,
} PocketFrameState;

bool PocketLifecycle_TakeSettings(void);
bool PocketLifecycle_TakeQuickDrawInterrupt(void);
PocketLifecycle PocketLifecycle_Start(SDL_Window *window);
void PocketLifecycle_Event(PocketLifecycle *state, const SDL_Event *event);
PocketFrameState PocketLifecycle_Frame(PocketLifecycle *state, SDL_Window *window, Uint32 *deadline, int *skipped);

void PocketHyrule_Log(const char *message);
void PocketHyrule_LogSdlError(const char *message);
