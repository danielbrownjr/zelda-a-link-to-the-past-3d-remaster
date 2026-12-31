// Standalone host check. From the repository root, compile with
// out=$(mktemp -d)
// cc -std=c17 -I. -fsanitize=undefined -fno-sanitize-recover=all tests/test-stick.c -o "$out/test-stick"
// Run "$out/test-stick". The test requires no SDL, files or game data.
#include "src/input_state.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
  GamepadStick stick = {0};
  const int16_t axes[][2] = {
    {0, INT16_MIN}, {INT16_MAX, INT16_MIN}, {INT16_MAX, 0}, {INT16_MAX, INT16_MAX},
    {0, INT16_MAX}, {INT16_MIN, INT16_MAX}, {INT16_MIN, 0}, {INT16_MIN, INT16_MIN}
  };
  const uint8_t expected[] = {0x10, 0x90, 0x80, 0xa0, 0x20, 0x60, 0x40, 0x50};
  for (int i = 0; i < 8; ++i) {
    GamepadStick_Move(&stick, 3, true, axes[i][0]);
    GamepadStick_Move(&stick, 3, false, axes[i][1]);
    assert(stick.buttons == expected[i]);
  }

  stick.previous = stick.buttons;
  GamepadStick_Clear(&stick);
  assert(!stick.buttons && !stick.previous && !stick.x && !stick.y);
  GamepadStick_Move(&stick, 3, false, INT16_MAX);
  assert(stick.buttons == 0x20);
  GamepadStick_Move(&stick, 4, true, 15999);
  assert(stick.device == 3 && stick.buttons == 0x20);
  GamepadStick_Move(&stick, 4, true, 16000);
  assert(stick.device == 4 && stick.buttons == 0x80);
  GamepadStick_Move(&stick, 4, true, 10000);
  assert(stick.buttons == 0x80);
  GamepadStick_Move(&stick, 4, true, 9999);
  assert(stick.buttons == 0);
  puts("PASS stick directions, full negative travel, reset, controller handoff and dead zone");
}
