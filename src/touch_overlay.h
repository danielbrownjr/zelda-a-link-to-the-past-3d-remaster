#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "android/app/src/main/cpp/touch_input.h"

enum { kTouchDisabled, kTouchVisible, kTouchInvisible };
enum { kTouchRoyal, kTouchWoodland, kTouchMoonlit, kTouchClear, kTouchThemeCount };

// Game thread only. No preferences, Java intents or external atlas paths.
// Configure between frames. Mode changes retire the previous pointer epoch.
bool TouchOverlay_Configure(int mode, int theme, bool analog, float opacity);
void TouchOverlay_Suspend(void);
void TouchOverlay_Release(bool current);
// Returns GL_NO_ERROR or the graphics error consumed during the overlay pass.
unsigned TouchOverlay_Present(bool es, int width, int height, bool diagnostic);
unsigned TouchOverlay_Submissions(void);
#ifdef POCKET_TOUCH_CONFIG
void TouchOverlay_Protect(int w, int h, int source_w, int source_h, bool hd,
                          bool stretch, int notice, bool fps);
#endif

#if defined(POCKET_TOUCH_PRESENTATION) && !defined(__ANDROID__)
// Host fixture uses the production layout, router and draw code.
TouchInput *TouchOverlay_TestInput(void);
void TouchOverlay_TestDiagnostic(bool active);
void TouchOverlay_TestWheel(int sector);  // -1 off, 0..7 presentation only
#endif

#ifdef __cplusplus
}
#endif
