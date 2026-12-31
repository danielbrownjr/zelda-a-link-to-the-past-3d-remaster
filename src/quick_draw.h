#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// All input, game and presentation calls are on the SDL game thread.
enum { kQuickHoldMs = 250, kQuickPageSize = 8 };
typedef struct {
  uint8_t items[24];
  int count, page, hot;  // clockwise from north, -1 for neutral
} QuickWheel;

int QuickDraw_Binding(void);
bool QuickDraw_Button(int device, int button, bool pressed, uint32_t ticks, bool allow);
void QuickDraw_Axis(int device, bool horizontal, int value);
void QuickDraw_Tick(uint32_t ticks);
void QuickDraw_Cancel(void);
void QuickDraw_Disconnect(int device);
void QuickDraw_Reset(void);
void QuickDraw_Step(int inputs, void (*record)(uint8_t *, int));
const QuickWheel *QuickDraw_View(void);
const char *QuickDraw_Name(int slot);
#ifdef __cplusplus
}
#endif
