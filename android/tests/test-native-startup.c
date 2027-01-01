// Linux host probe. The production Android entry point selects the directory,
// then these callbacks stop before any real game initialization or GL work.
#include <SDL.h>
#include <assert.h>
#include <string.h>
#include <unistd.h>
#include "src/assets.h"
#include "android/app/src/main/cpp/graphics_report.h"
#include "src/zelda_rtl.h"

static const char *scenario;
static char *files;
static int game_calls, diagnostic_calls;

const char *SDL_AndroidGetInternalStoragePath(void) {
  return files;
}

bool Seamless_IsPreview(void) {
  return false;
}

static void CheckDirectory(const char *relative) {
  char *cwd = getcwd(NULL, 0);
  assert(cwd && strncmp(cwd, files, strlen(files)) == 0);
  assert(strcmp(cwd + strlen(files), relative) == 0);
  free(cwd);
}

int PocketHyrule_CheckGraphics(void) {
  ++diagnostic_calls;
  CheckDirectory("/engine");
  PocketGraphics_Result("CHECKING", "Test start");
  PocketGraphics_Identify("GLES fixture", "Vendor", "Renderer");
  PocketGraphics_Limits(true, false, 4, 2, 2048);
  PocketGraphics_Result("FAIL", "Indexed buffers unavailable");
  return 0;
}

int PocketHyrule_RunGame(int argc, char **argv) {
  ++game_calls;
  CheckDirectory("/adventures/vanilla");
  assert(argc == 2 && strcmp(argv[1], "--mute") == 0);
  const bool invalid = strcmp(scenario, "truncated") == 0 || strcmp(scenario, "wrong-format") == 0;
  const AssetStatus expected = strcmp(scenario, "ready") == 0 ? kAssetsReady :
                               invalid ? kAssetsInvalid : kAssetsMissing;
  assert(ZeldaReadAssets(false) == expected && !g_asset_ptrs[0]);
  assert(ZeldaReadAssets(true) == expected);
  if (expected != kAssetsReady) {
    assert(!g_asset_ptrs[0]);
    return 1;
  }
  assert(g_asset_ptrs[0] && g_asset_sizes[0] == 1);

  // Exercise the real save reader, backup and atomic writer in the selected cwd.
  static uint8 sram[8192];
  g_zenv.sram = sram;
  ZeldaReadSram();
  for (size_t i = 0; i < sizeof(sram); i++) assert(sram[i] == 0x2a);
  memset(sram, 0x3b, sizeof(sram));
  ZeldaWriteSram();
  return 0;
}

int main(int argc, char **argv) {
  assert(argc >= 2);
  scenario = argv[1];
  files = realpath("files", NULL);
  assert(files);
  if (strcmp(scenario, "reject") == 0) {
    assert(argc > 2);
    assert(SDL_main(argc - 1, argv + 1) != 0);
    assert(!game_calls && !diagnostic_calls);
    free(files);
    return 0;
  }
  assert(argc == 2);
  const bool check = strcmp(scenario, "diagnostic") == 0;
  char *args[] = {"probe", check ? "--graphics-check" : "--mute", NULL};
  const int result = SDL_main(2, args);
  assert(diagnostic_calls == check);
  assert(game_calls == (!check && strcmp(scenario, "no-profile") != 0));
  assert(result == (check || strcmp(scenario, "ready") == 0 ? 0 : 1));
  free(files);
  return 0;
}
