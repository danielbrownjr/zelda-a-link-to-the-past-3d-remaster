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
  if (GamepadButtonAvailable(kGamepadBtn_R2) != (map != remapped) ||
      GamepadButtonAvailable(kGamepadBtn_L2) != (map != remapped) ||
      GamepadButtonAvailable(kGamepadBtn_R1) != (map == partial)) return 1;
  if (map == remapped &&
      FindCmdForGamepadButton(kGamepadBtn_L2, (1u << kGamepadBtn_R2) | (1u << kGamepadBtn_L2)) != kKeys_Reset)
    return 1;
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
  if (map != partial) {
    // Save, load and reset may not replace an assigned action. A modifier
    // binding continues to win over a single-button shortcut in the SDL map.
    const int quick[] = {kKeys_Save, kKeys_Load, kKeys_Reset};
    for (int i = 0; i < 3; ++i) {
      if (SetControlButton(12 + i, map[6]) || !SetControlButton(12 + i, kGamepadBtn_R3) ||
          SetControlButton(12 + (i + 1) % 3, kGamepadBtn_R3) ||
          FindCmdForGamepadButton(kGamepadBtn_R3, 1u << kGamepadBtn_R3) != quick[i]) return 1;
      if (map == remapped &&
          FindCmdForGamepadButton(kGamepadBtn_R3, (1u << kGamepadBtn_L3) |
                                  (1u << kGamepadBtn_R3)) != kKeys_Settings) return 1;
      ResetControlButtons();
      if (GetControlButton(6) != map[6] || GetControlButton(12 + i) != -1) return 1;
    }
    puts("PASS quick operation exclusivity, precedence and reset");
  }
#ifdef __ANDROID__
  for (int i = 0; i < kGamepadBtn_Count; ++i) {
    int menu = AndroidMenuCommand(i);
    if (i == kGamepadBtn_A || i == kGamepadBtn_B) {
      if (menu != kKeys_Controls + (i == kGamepadBtn_A ? 6 : 7)) return 1;
    } else if (i == kGamepadBtn_L3) {
      if (menu != kKeys_Settings) return 1;
    } else if (i >= kGamepadBtn_DpadUp && i <= kGamepadBtn_DpadRight) {
      if (menu != kKeys_Controls + i - kGamepadBtn_DpadUp) return 1;
    } else if (menu) return 1;
  }
  puts("PASS native menu D-pad, confirm/back and quick command isolation");
#endif
  printf("PASS %s gamepad map (%d buttons)\n", argv[1], kGamepadBtn_Count);
  return 0;
}
