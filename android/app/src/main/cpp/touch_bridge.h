#pragma once

#include <SDL.h>
#include "touch_input.h"

// Only the opt-in host fixture enables synthetic geometry. No preference,
// intent or ordinary build type can turn on an invisible controller.
#ifndef POCKET_TOUCH_TEST_LAYOUT
#define POCKET_TOUCH_TEST_LAYOUT 0
#endif

// The app has a separate build gate. Test layouts can never select it.
#ifndef POCKET_TOUCH_GAMEPLAY
#define POCKET_TOUCH_GAMEPLAY 0
#endif
#ifdef POCKET_TOUCH_CONFIG
#define POCKET_TOUCH_ACTIVE POCKET_TOUCH_GAMEPLAY
#else
#define POCKET_TOUCH_ACTIVE POCKET_TOUCH_TEST_LAYOUT
#endif

// Game thread. Closing admission retires virtual state, never physical state.
void TouchBridge_SetActive(bool active);
// Game thread only. Retire the entire epoch before making the surface pass through.
void TouchBridge_SetEnabled(bool enabled);
const TouchInput *TouchBridge_View(void);
#ifdef POCKET_TOUCH_PRESENTATION
// A newly opened epoch cannot accept a down until its first eligible frame.
void TouchBridge_Presented(void);
#endif
bool TouchBridge_Event(const SDL_Event *event);
uint16_t TouchBridge_Peek(void);
int TouchBridge_Sample(int physical);

// Single producer (Android UI thread). Pass the token back unchanged.
// Invalidations are out of band, even if the SDL or packet queue is full.
uint64_t TouchBridge_Begin(int width, int height, int64_t uptime);
void TouchBridge_Invalidate(uint64_t token);
bool TouchBridge_Post(uint64_t token, int64_t time, const TouchPacket *packet);
