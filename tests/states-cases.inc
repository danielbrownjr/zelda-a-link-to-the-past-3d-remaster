// All slot, artwork and preview probes use fresh directories under the harness.
#include "hd2d/figures.h"
#include "hd2d/states.h"
#ifndef BASELINE_HARNESS
static std::vector<uint8> ReadBytes(const char *path);
static void WriteBytes(const char *path, const std::vector<uint8> &bytes);

struct SyntheticAdventure {
  std::filesystem::path previous = std::filesystem::current_path();
  SyntheticAdventure() {
    char name[] = "profile-XXXXXX";
    Require(mkdtemp(name) && !chdir(name) && !mkdir("saves", 0700), "isolated adventure");
  }
  ~SyntheticAdventure() { std::filesystem::current_path(previous); }
};

static void TestStates() {
  SyntheticAdventure first;
  ZeldaInitialize();
  WriteBytes("saves/sram.dat", {1, 2, 3});
  char when[32];
  bool save = false;
  int slot = -1;
  for (int i = 0; i < kHd2dStates; ++i) {
    Require(!Hd2dStates_Time(i, when, sizeof(when)), "new profile has no slots");
    Hd2dStates_Ask(true, i);
    Hd2dStates_Ask(false, i);  // a second event cannot replace an outstanding action
    Require(Hd2dStates_Take(&save, &slot) && save && slot == i &&
            !Hd2dStates_Take(&save, &slot), "one save request");
    g_ram[0x1234] = 10 + i;
    Require(SaveLoadSlot(kSaveLoad_Save, slot) && Hd2dStates_Time(i, when, sizeof(when)),
            "committed save has a timestamp");
  }
  for (int i = kHd2dStates - 1; i >= 0; --i) {
    Hd2dStates_Ask(false, i);
    Require(Hd2dStates_Take(&save, &slot) && !save && slot == i &&
            SaveLoadSlot(kSaveLoad_Load, slot) && g_ram[0x1234] == 10 + i,
            "independent slots load without PPMs");
  }
  const auto command = [](int button) { Hd2dSettings_Key(0, kKeys_Controls + button); };
  enum { down = 1, left = 2, right = 3, confirm = 6, back = 7 };
  g_zenv.ppu->forcedBlank = false;
  g_zenv.ppu->brightness = 15;
  Hd2dSettings_Ask();
  Require(Hd2dSettings_Open(), "open native settings");
  command(confirm);  // Save state
  command(confirm);  // used slot 0
  Require(Hd2dSettings_Open() && !Hd2dStates_Take(&save, &slot), "occupied slot needs a second confirm");
  Hd2dSettings_CancelPending();
  command(confirm);
  Require(!Hd2dStates_Take(&save, &slot), "lost focus cancels overwrite approval");
  command(right);
  command(confirm);
  Require(!Hd2dStates_Take(&save, &slot), "moving to another slot cancels overwrite approval");
  command(back);
  command(back);
  Require(!Hd2dSettings_Open() && !Hd2dStates_Take(&save, &slot), "back cancels without dispatch");

  for (bool saving : {true, false}) {
    Hd2dSettings_Ask();
    Require(Hd2dSettings_Open(), "reopen native settings");
    if (!saving) command(down);
    command(confirm);
    command(down);
    command(left);
    Require(Hd2dSettings_Open() && !Hd2dStates_Take(&save, &slot), "slot navigation only moves focus");
    command(confirm);
    if (saving) {
      Require(Hd2dSettings_Open() && !Hd2dStates_Take(&save, &slot), "overwrite pending");
      command(confirm);
    }
    Require(!Hd2dSettings_Open() && Hd2dStates_Take(&save, &slot) && save == saving && slot == 4 &&
            !Hd2dStates_Take(&save, &slot), "controller confirms exactly one operation in slot 4");
  }
  std::puts("PASS controller slot focus, overwrite approval, cancellation and save/load dispatch");
  Hd2dStates_Ask(true, -1);
  Hd2dStates_Ask(false, kHd2dStates);
  Require(!Hd2dStates_Take(&save, &slot) && !SaveLoadSlot(kSaveLoad_Save, 256),
          "invalid menu slots ignored and references read-only");
  {
    SyntheticAdventure second;
    Require(!Hd2dStates_Time(0, when, sizeof(when)) && !SaveLoadSlot(kSaveLoad_Load, 0),
            "other adventure cannot load first profile");
  }
  const char *state = "saves/save0.sav", *pic = "saves/save0.ppm";
  const std::vector<uint8> image{'P','6',' ','1',' ','1',' ','2','5','5','\n',1,2,3};
  WriteBytes(pic, image);
  Hd2dStates_ReleaseGraphics(false);
  unsigned pixels[4] = {};
  auto place = [&](int i) { return Hd2dStates_Place(i, pixels, 2, 0, 0, 2, 2, 0); };
  Require(place(0) && pixels[0] == 0xff030201 && pixels[3] == pixels[0], "P6 RGB menu placement");
  const auto saved = ReadBytes(state);
  struct rlimit prior{};
  Require(!getrlimit(RLIMIT_FSIZE, &prior), "get file limit");
  const struct rlimit tiny{16, prior.rlim_max};
  signal(SIGXFSZ, SIG_IGN);
  Require(!setrlimit(RLIMIT_FSIZE, &tiny), "inject short slot write");
  g_ram[0x1234] = 77;
  Require(!SaveLoadSlot(kSaveLoad_Save, 0), "short slot write reports failure");
  Require(!setrlimit(RLIMIT_FSIZE, &prior), "restore file limit");
  Require(ReadBytes(state) == saved && ReadBytes(pic) == image, "failed replacement keeps snapshot and preview");
  Require(SaveLoadSlot(kSaveLoad_Save, 0) && !std::filesystem::exists(pic) && !place(0),
          "committed replacement invalidates obsolete preview");
  Require(SaveLoadSlot(kSaveLoad_Load, 0), "load with pending preview");
  Hd2dStates_Frame(16, 0, 0, 16, 16, 0, 0, 1, 1);  // load cancelled capture, no GL context
  WriteBytes("saves/save1.ppm", {'P','6',' ','9','9','9',' ','1',' ','2','5','5','\n'});
  WriteBytes("saves/save2.ppm", {'P','6',' ','1',' ','1',' ','2','5','5','\n',1});
  Require(!symlink("save2.sav", "saves/save3.ppm"), "symlink preview fixture");
  Require(!place(1) && !place(2) && !place(3), "oversized, truncated and linked preview rejected");
  Require(truncate("saves/save4.sav", 64 * 1024 * 1024 + 1) == 0 &&
          !SaveLoadSlot(kSaveLoad_Load, 4) && g_ram[0x1234] == 77, "oversized snapshot rejected");
  Require(ReadBytes("saves/sram.dat") == std::vector<uint8>({1, 2, 3}), "slots leave committed SRAM alone");

  std::vector<uint8> figure(27 + 0x7000 + 124);
  std::memcpy(figure.data(), "ZSPR", 4);
  figure[9] = 27, figure[14] = 0x70, figure[15] = 27, figure[16] = 0x70, figure[19] = 124;
  WriteBytes("fixture.zspr", figure);
  Require(LinkFigures_Fits("fixture.zspr"), "unaligned little-endian optional figure fields");
  figure[18] = 255;
  WriteBytes("fixture.zspr", figure);
  Require(!LinkFigures_Fits("fixture.zspr"), "truncated optional figure rejected");
  std::puts("PASS ten adventure slots, atomic replacement, bounded previews and figure header");
}

static void TestPreviewGraphics() {
  SyntheticAdventure profile;
  WriteBytes("saves/save0.sav", {1});  // only the slot timestamp is consulted
  GLfloat clear[4];
  glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
  const bool scissor = glIsEnabled(GL_SCISSOR_TEST);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glDisable(GL_SCISSOR_TEST);
  glClearColor(1, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  Hd2dStates_Saved(0);
#ifdef POCKET_MEASURE
  Qual_Start();
  Qual_Enable(true);
  Qual_BeginStep(kQualPlay);
  Qual_EndSimulation(kQualPlay);
  Qual_BeginRender();
#endif
  Hd2dStates_Frame(200, 0, 0, 200, 200, 0, 0, 1, 1);
#ifdef POCKET_MEASURE
  Qual_EndStep();
  char poll[kQualJsonSize];
  Require(Qual_Poll(poll, sizeof(poll), true) && std::strstr(poll, "\"loading\"") &&
          std::strstr(poll, "\"windows\":[]"), "preview readback excluded from steady-state timings");
  Qual_Enable(false);
#endif
  Require(glGetError() == GL_NO_ERROR && ReadBytes("saves/save0.ppm").size() == 15 + 200 * 200 * 3,
          "RGBA readback and packed P6 output");
  auto &ppu = *g_zenv.ppu;
  const auto blank = ppu.forcedBlank;
  const auto brightness = ppu.brightness;
  ppu.forcedBlank = false, ppu.brightness = 15;
  Hd2dSettings_Ask();
  Require(Hd2dSettings_Open(), "open settings for preview");
  unsigned menu[16 * 16] = {};
  Hd2dStates_NoPlaces();
  Require(Hd2dStates_Place(0, menu, 16, 0, 0, 16, 16, 0) && menu[0] == 0xff0000ff, "red CPU preview");
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  Hd2dStates_Frame(200, 0, 0, 200, 200, 0, 0, 1, 1);
  uint8 pixel[4] = {};
  glReadPixels(2, 196, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
  Require(glGetError() == GL_NO_ERROR && pixel[0] == 255 && !pixel[1] && !pixel[2], "sharp preview blit");
  Hd2dSettings_Ask();
  Hd2dStates_NoPlaces();
  ppu.forcedBlank = blank, ppu.brightness = brightness;
  struct rlimit prior{};
  Require(!getrlimit(RLIMIT_FSIZE, &prior), "preview file limit");
  const struct rlimit limit{16, prior.rlim_max};
  signal(SIGXFSZ, SIG_IGN);
  Hd2dStates_Saved(0);
  Require(!setrlimit(RLIMIT_FSIZE, &limit), "inject short preview write");
  Hd2dStates_Frame(200, 0, 0, 200, 200, 0, 0, 1, 1);
  Require(!setrlimit(RLIMIT_FSIZE, &prior), "restore file limit");
  Require(!std::filesystem::exists("saves/save0.ppm") && ReadBytes("saves/save0.sav") == std::vector<uint8>({1}),
          "failed preview publication never leaves a partial preview or changes the snapshot");
  glClearColor(clear[0], clear[1], clear[2], clear[3]);
  if (scissor) glEnable(GL_SCISSOR_TEST);
  std::puts("PASS preview capture, upload, sharp menu blit and failed publication");
}
#else
static void TestPreviewGraphics() {}
#endif
