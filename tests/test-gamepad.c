// Each scenario runs in a separate process, as the configuration is process-wide.
#include "src/config.h"
#include <stdio.h>
#include <string.h>

void Die(const char *error) {
  fprintf(stderr, "%s\n", error);
  exit(1);
}

int main(int argc, char **argv) {
  if (argc != 3) {
    fprintf(stderr, "Usage: %s desktop|android|explicit|partial path.ini\n", argv[0]);
    return 2;
  }
  // Engine control order in [GamepadMap] is Up, Down, Left, Right, Select,
  // Start, A, B, X, Y, L, R. Unlisted buttons must remain unbound.
  const int desktop[] = {
    kGamepadBtn_DpadUp, kGamepadBtn_DpadDown, kGamepadBtn_DpadLeft, kGamepadBtn_DpadRight,
    kGamepadBtn_Back, kGamepadBtn_Start, kGamepadBtn_B, kGamepadBtn_A,
    kGamepadBtn_Y, kGamepadBtn_X, kGamepadBtn_L1, kGamepadBtn_R1,
  };
  const int android[] = {
    kGamepadBtn_DpadUp, kGamepadBtn_DpadDown, kGamepadBtn_DpadLeft, kGamepadBtn_DpadRight,
    kGamepadBtn_Back, kGamepadBtn_Start, kGamepadBtn_A, kGamepadBtn_B,
    kGamepadBtn_X, kGamepadBtn_Y, kGamepadBtn_L1, kGamepadBtn_R1,
  };
  const int remapped[] = {
    kGamepadBtn_DpadRight, kGamepadBtn_DpadLeft, kGamepadBtn_DpadDown, kGamepadBtn_DpadUp,
    kGamepadBtn_Start, kGamepadBtn_Back, kGamepadBtn_X, kGamepadBtn_Y,
    kGamepadBtn_A, kGamepadBtn_B, kGamepadBtn_R1, kGamepadBtn_L1,
  };
  const int partial[] = { kGamepadBtn_X };
  const int *map;
  _Static_assert(countof(desktop) == kKeys_Controls_Last - kKeys_Controls + 1, "Update the control order");
  _Static_assert(countof(android) == countof(desktop) && countof(remapped) == countof(desktop), "Incomplete map");
  int count = countof(desktop);
  if (!strcmp(argv[1], "desktop")) {
    map = desktop;
  } else if (!strcmp(argv[1], "android")) {
    map = android;
  } else if (!strcmp(argv[1], "explicit")) {
    map = remapped;
  } else if (!strcmp(argv[1], "partial")) {
    map = partial;
    count = countof(partial);
  } else {
    return 2;
  }

  ParseConfigFile(argv[2]);
  int expected[kGamepadBtn_Count] = {0};
  for (int i = 0; i < count; i++)
    expected[map[i]] = kKeys_Controls + i;
  for (int button = 0; button < kGamepadBtn_Count; button++) {
    int cmd = FindCmdForGamepadButton(button, 1u << button);
    if (cmd != expected[button]) {
      fprintf(stderr, "%s: button %d returned %d, expected %d\n", argv[1], button, cmd, expected[button]);
      return 1;
    }
  }
  if (map == remapped &&
      FindCmdForGamepadButton(kGamepadBtn_R3, (1u << kGamepadBtn_L3) | (1u << kGamepadBtn_R3)) != kKeys_Settings) {
    fprintf(stderr, "Explicit settings chord unavailable\n");
    return 1;
  }
  printf("PASS %s gamepad map (%d buttons)\n", argv[1], kGamepadBtn_Count);
  return 0;
}
