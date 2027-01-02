// Host menu fixture. The menu and slot request queue are real. No game files are read or written.
#include "settings_navigation.h"
#include "hd2d/settings.h"
#include "hd2d/states.h"
#include "hd2d/texts.h"
#include "src/config.h"
#include "src/zelda_rtl.h"
#include "snes/ppu.h"
#include <stdlib.h>

enum { Up, Down, Left, Right, Confirm = 6, Back = 7, Waiting = 32, Overwrite = 64 };

bool __wrap_Hd2dStates_Time(int slot, char *to, int size) {
  snprintf(to, size, "01.01. 12:30");
  return slot == 0;
}

static void Capture(const char *name) {
  const char *dir = getenv("TOUCH_NAV_CAPTURES");
  if (!dir) return;
  unsigned pixels[256 * 224] = {0};
  Hd2dSettings_Draw(pixels, 256, 224, 16);
  char path[1024];
  assert((size_t)snprintf(path, sizeof(path), "%s/%s.argb", dir, name) < sizeof(path));
  FILE *out = fopen(path, "wb");
  assert(out && fwrite(pixels, sizeof(pixels), 1, out) == 1 && !fclose(out));
}

static void Frame(void) {
  SettingsNavigation_Frame(true, Hd2dSettings_Key);
}

static void Click(int action) {
  uint64_t token = SettingsNavigation_State();
  assert(SettingsNavigation_Post(token, action));
  assert(!SettingsNavigation_Post(token, action)); // no repeat
  Frame();
  assert(!SettingsNavigation_Post(token, action)); // obsolete page
}

int main(void) {
  ZeldaInitialize();
  ParseConfigFile("/dev/null");
  g_hd2d_prefs.menu_language = kMenu_En;
  g_zenv.ppu->forcedBlank = false;
  g_zenv.ppu->brightness = 15;
  bool save;
  int slot;
  Frame();
  assert(!SettingsNavigation_State() && !SettingsNavigation_Post(0, Confirm));
  Hd2dSettings_Ask();
  Frame();
  assert(!SettingsNavigation_State() && Hd2dSettings_Open());
  Frame();
  Capture("settings");
  uint64_t token = SettingsNavigation_State();
  for (int i = -1; i <= kKeys_Reset; ++i)
    if (i < 0 || (i > Right && i != Confirm && i != Back))
      assert(!SettingsNavigation_Post(token, i));
  assert(SettingsNavigation_Post(token, Confirm));
  Hd2dSettings_Key(0, kKeys_Controls + Down);
  Frame();  // the physical action invalidated the pending click
  Click(Up);
  Click(Confirm);
  Click(Confirm);
  assert(SettingsNavigation_State() & Overwrite);
  Capture("overwrite");
  token = SettingsNavigation_State();
  assert(SettingsNavigation_Post(token, Confirm));
  SettingsNavigation_Interrupt();
  assert(!SettingsNavigation_Post(token, Confirm));
  Frame();
  assert(!(SettingsNavigation_State() & Overwrite) && !Hd2dStates_Take(&save, &slot));
  Click(Confirm);
  SettingsNavigation_Frame(false, Hd2dSettings_Key);
  assert(!SettingsNavigation_State());
  Frame();
  assert(!(SettingsNavigation_State() & Overwrite) && !Hd2dStates_Take(&save, &slot));
  Click(Right);
  Click(Left);
  Click(Confirm);
  assert(!Hd2dStates_Take(&save, &slot));
  Click(Confirm);
  assert(!SettingsNavigation_State() && Hd2dStates_Take(&save, &slot) && save && slot == 0);
  assert(!Hd2dStates_Take(&save, &slot));

  Hd2dSettings_Ask();
  assert(Hd2dSettings_Open());
  Frame();
  for (int i = 0; i < 8; ++i) Click(Down);
  Click(Confirm); // Controls
  int key = GetControlKey(0), button = GetControlButton(0);
  for (int pad = 0; pad < 2; ++pad) {
    if (pad) Click(Down);
    Click(Confirm);
    Click(Confirm);
    token = SettingsNavigation_State();
    assert((token & Waiting) && Hd2dSettings_WantsButton() == pad);
    Capture(pad ? "controller" : "keyboard");
    assert(!SettingsNavigation_Post(token, Up) && !SettingsNavigation_Post(token, Confirm));
    Click(Back);
    assert(!(SettingsNavigation_State() & Waiting));
    assert(GetControlKey(0) == key && GetControlButton(0) == button);
    Click(Back);
  }
  Click(Back);
  Click(Back);
  assert(!Hd2dSettings_Busy() && !SettingsNavigation_State());
  puts("PASS menu focus, physical priority, stale clicks, interrupted confirmation, binding cancel");
}
