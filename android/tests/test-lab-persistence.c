// Linked to the production Android bootstrap and asset path on Linux. Each
// invocation is one engine process with a private, temporary test data root.
#ifdef NDEBUG
#error This test needs assertions.
#endif
#include <SDL.h>
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "src/assets.h"
#include "src/config.h"
#include "src/messaging.h"
#include "src/opengl.h"
#include "src/select_file.h"
#include "src/util.h"
#include "src/variables.h"
#include "src/zelda_rtl.h"
#include "hd2d/figures.h"
#include "src/load_gfx.h"
#include "snes/ppu.h"
#include "hd2d/settings.h"
#include "hd2d/states.h"
#include "third_party/gl_core/gl_core_3_1.h"

int SDL_main(int argc, char **argv);
static int tag, calls, frame_input;
static bool writing, looks, missing;

const char *SDL_AndroidGetInternalStoragePath(void) { return LAB_ROOT; }
int PocketHyrule_CheckGraphics(void) { abort(); }

// The recorder runs normally. Capture the dispatched input in place of
// advancing a map, which would require actual game data.
static void Step(uint16 input, int run_what) { frame_input = input; }

static void CheckOwner(void) {
  static const char *const profiles[] = {
    LAB_ROOT "/adventures/vanilla", LAB_ROOT "/adventures/qa-field", LAB_ROOT "/adventures/qa-routes"
  };
  char *want = realpath(profiles[tag], NULL), *cwd = realpath(".", NULL);
  assert(want && cwd && !strcmp(cwd, want));
  free(cwd);
  free(want);
}

static void CapturePreview(void) {
  struct RendererFuncs draw;
  OpenGLRenderer_Create(&draw, false);
  SDL_Window *window = SDL_CreateWindow("QA", 0, 0, 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
  assert(window && draw.Initialize(window));
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glClearColor(tag == 1, tag == 2, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  Hd2dStates_Frame(64, 0, 0, 64, 64, 0, 0, 1, 1);
  assert(glGetError() == GL_NO_ERROR);
  draw.Destroy();
  SDL_DestroyWindow(window);
}

static void CheckFigures(void) {
  assert(!g_hd2d_prefs.figure && !g_hd2d_prefs.figure_of[0] && !g_hd2d_prefs.figure_of[1]);
  assert(LinkFigures_Count() == (missing ? 1 : 2));
  main_module_index = 9;
  srm_var1 = 2;
  assert(LinkFigures_Chosen() == &g_hd2d_prefs.figure_of[0]);
  if (!missing) {
    assert(!strcmp(LinkFigures_Name(1), "Finch"));
    *LinkFigures_Chosen() = LinkFigures_Id(1);
    LinkFigures_Frame();
    assert(kLinkGraphics[0] == 0x3c);
    srm_var1 = 4;
    assert(!*LinkFigures_Chosen());
    LinkFigures_Frame();
    assert(kLinkGraphics[0] == 1);
    return;
  }
  *LinkFigures_Chosen() = 12345;
  // A snapshot can outlive its sprite. Test a settled palette and two
  // cases where replacing the current colours would break an effect.
  uint16 *aux = aux_palette_buffer + 0xf1, *main = main_palette_buffer + 0xf1;
  uint16 *screen = g_zenv.ppu->cgram + 0xf1;
  link_armor = 2;
  link_item_gloves = 2;
  for (int bunny = 0; bunny <= 1; ++bunny) {
    link_is_bunny_mirror = bunny;
    for (int i = 0; i < 15; ++i) aux[i] = main[i] = screen[i] = 500 + i;
    LinkFigures_Again();
    for (int i = 0; i < 15; ++i) {
      uint16 want = !bunny && i == 12 ? kGlovesColor[1] : kPalette_ArmorAndGloves[(bunny ? 45 : 30) + i];
      assert(aux[i] == want && main[i] == want && screen[i] == want);
    }
  }
  for (int i = 0; i < 15; ++i) aux[i] = main[i] = screen[i] = kPalette_ArmorAndGloves[60 + i];
  LinkFigures_Again();
  assert(!memcmp(screen, kPalette_ArmorAndGloves + 60, 30));
  aux[0] = 700;
  main[0] = 701;
  screen[0] = 702;
  LinkFigures_Again();
  assert(aux[0] == 700 && main[0] == 701 && screen[0] == 702);
  assert(*LinkFigures_Chosen() == 12345 && !LinkFigures_Find(*LinkFigures_Chosen()));
}

int PocketHyrule_RunGame(int argc, char **argv) {
  assert(++calls == 1);
  CheckOwner();
  assert(argc == (tag == 1 ? 2 : 1));
  if (tag == 1) assert(!strcmp(argv[1], "--mute"));
  assert(SDL_Init(SDL_INIT_VIDEO) == 0);
  ParseConfigFile(NULL);
  assert(g_config.msuvolume == 10 + tag);
  Hd2dSettings_Load();
  assert(g_hd2d_prefs.volume == (writing || tag == 0 ? 20 : 30) + tag);
  assert(ZeldaReadAssets(true) == kAssetsReady);
  if (looks) {
    for (int i = 0; i < 75; ++i) kPalette_ArmorAndGloves[i] = 100 + i;
    LinkFigures_Load();
  }
  ZeldaInitialize();
  if (looks) {
    CheckFigures();
    SDL_Quit();
    return 0;
  }
  ZeldaSetupEmuCallbacks(NULL, Step, NULL);
  ZeldaReadSram();
  assert(srm_var1 == 2 && Intro_CheckCksum(g_zenv.sram));
  // Attempt a conflicting launch between reading and writing. Even a
  // rejected request must not have changed the process working directory.
  char *conflict[] = {argv[0], tag == 1 ? "--qa-routes" : "--qa-field", NULL};
  assert(SDL_main(2, conflict) != 0 && calls == 1);
  CheckOwner();
  // First file, the same slot number for all profiles.
  CopySaveToWRAM();
  if (tag == 0) {
    assert(!writing && link_rupees_actual == 111);
    SDL_Quit();
    return 0;
  }
  const int balance = 100 + tag;
  if (writing) {
    link_rupees_actual = link_rupees_goal = balance;
    SaveGameFile();
    g_hd2d_prefs.volume = 30 + tag;
    Hd2dSettings_Save();
    PatchCommand('k');  // Begin a replay with this exact SRAM in its base.
    assert(!ZeldaRunFrame(tag) && frame_input == tag);
    assert(SaveLoadSlot(kSaveLoad_Save, 0));
    CapturePreview();
  }
  assert(link_rupees_actual == balance);
  uint8 committed[8192];
  memcpy(committed, g_zenv.sram, sizeof(committed));
  ZeldaReset(true);
  assert(!link_rupees_actual && !memcmp(committed, g_zenv.sram, sizeof(committed)));
  assert(SaveLoadSlot(kSaveLoad_Load, 0));
  assert(link_rupees_actual == balance && !memcmp(committed, g_zenv.sram, sizeof(committed)));
  unsigned pixel;
  assert(Hd2dStates_Place(0, &pixel, 1, 0, 0, 1, 1, 0));
  assert(pixel == (tag == 1 ? 0xff0000ffu : 0xff00ff00u));
  ZeldaReset(false);
  assert(!srm_var1 && SaveLoadSlot(kSaveLoad_Replay, 0));
  frame_input = -1;
  assert(ZeldaRunFrame(0) && frame_input == tag);
  assert(link_rupees_actual == balance && !memcmp(committed, g_zenv.sram, sizeof(committed)));
  CheckOwner();
  SDL_Quit();
  return 0;
}

int main(int argc, char **argv) {
  assert(argc >= 3 && strlen(argv[1]) == 1);
  tag = argv[1][0] - '0';
  assert(tag >= 0 && tag <= 2);
  writing = strcmp(argv[2], "save") == 0;
  missing = !strcmp(argv[2], "missing");
  looks = missing || !strcmp(argv[2], "looks");
  // Drop the two test arguments before entering the actual SDL dispatcher.
  argv[2] = argv[0];
  assert(SDL_main(argc - 2, argv + 2) == 0 && calls == 1);
  return 0;
}
