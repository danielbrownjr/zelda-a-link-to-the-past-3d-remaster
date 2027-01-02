#pragma once

#include "android/app/src/main/cpp/touch_input.h"

#ifdef __cplusplus
extern "C" {
#endif

// Read-only projection of the shared Quick Draw wheel. Slots run clockwise
// from north. The center cancels, the inside rail has Prev, Swap and Next.
enum { kWheelCancel = 8, kWheelPrev, kWheelSwap, kWheelNext };
typedef struct {
  int count, page, hot, pressed;
  bool swap, latched;
  char labels[8][16];
} TouchQuickView;

const TouchQuickView *TouchQuick_View(void);
bool TouchQuick_Available(void);
bool TouchQuick_Held(void);
bool TouchQuick_Modal(void);
void TouchQuick_Retire(void);
void TouchQuick_Event(const TouchInput *input, const TouchPacket *packet);
#ifdef __cplusplus
}
#endif
