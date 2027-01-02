#pragma once

#include <stdbool.h>
#include <stdint.h>

// Offset from kKeys_Controls. Only ordinary gameplay controls have input bits.
static inline uint16_t InputControlMask(int offset) {
  static const uint8_t bits[] = { 4, 5, 6, 7, 2, 3, 8, 0, 9, 1, 10, 11 };
  return (unsigned)offset < sizeof(bits) / sizeof(bits[0]) ? (uint16_t)(1u << bits[offset]) : 0;
}

// Keep both sampled axes and the settings menu edge detector with the held buttons.
typedef struct GamepadStick {
  int device;
  int16_t x, y;
  uint8_t buttons, previous;
} GamepadStick;

static inline void GamepadStick_Clear(GamepadStick *stick) {
  const GamepadStick released = {0};
  *stick = released;
}

// The existing atan2 approximation normalized to [0, 4). Axes originate as integers.
static inline float GamepadStick_Angle(float y, float x) {
  const float b = 0.596227f;
  float bxy = b * x * y;
  if (bxy < 0.0f) bxy = -bxy;
  const float numerator = bxy + y * y;
  const float angle = numerator / (x * x + bxy + numerator + 0.000001f);
  const float quadrant = x < 0 ? 2.0f : y < 0 ? 4.0f : 0.0f;
  return quadrant + ((x < 0) != (y < 0) ? -angle : angle);
}

static inline void GamepadStick_Move(GamepadStick *stick, int device, bool horizontal, int16_t value) {
  // Only a decisive movement takes control from a different gamepad.
  if (stick->device != device) {
    if (value > -16000 && value < 16000) return;
    stick->device = device;
    stick->x = stick->y = 0;
  }
  if (horizontal) stick->x = value;
  else stick->y = value;

  // Both axes can reach -32768 together.
  const int64_t x = stick->x, y = stick->y;
  if (x * x + y * y < 10000 * 10000) {
    stick->buttons = 0;
    return;
  }
  // Eight 45-degree segments, clockwise from up.
  enum { up = 1 << 4, down = 1 << 5, left = 1 << 6, right = 1 << 7 };
  static const uint8_t directions[8] = {up, up | right, right, down | right, down, down | left, left, up | left};
  uint8_t angle = (uint8_t)(int)(GamepadStick_Angle(stick->y, stick->x) * 64.0f + 0.5f);
  stick->buttons = directions[(uint8_t)(angle + 16 + 64) >> 5];
}
