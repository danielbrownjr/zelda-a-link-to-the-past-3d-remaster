#pragma once

#include "touch_bridge.h"

// Surface-local pixel centers and extents. No Java objects or borrowed pointers.
typedef struct {
  TouchLayout layout;
  int mode, theme;
  float opacity, groups[4], density;
  bool analog, auto_hide, haptics, reduced;
  bool tap_select;
  float wheel[4];  // center x/y, square pitch, rail sign
} TouchSnapshot;

// UI producer. An update fences the previous epoch immediately.
void TouchSession_Publish(const TouchSnapshot *next);

// SDL thread only. Consume a complete snapshot before polling any new owners.
void TouchSession_Frame(bool ready);
void TouchSession_Controller(const SDL_Event *event);
void TouchSession_ResetPads(void);
const TouchSnapshot *TouchSession_Current(void);
void TouchSession_Acquired(void);
bool TouchSession_Hidden(const TouchStream *stream, Uint32 now);

void TouchBridge_Fence(void);
bool TouchBridge_TakeTick(void);
bool TouchBridge_CurrentEpoch(void);
void TouchBridge_QuickTick(bool accepted);
