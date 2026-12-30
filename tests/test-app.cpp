// The desktop engine is linked normally. The GL probe substitutes only scene capture.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <SDL.h>
#include <csignal>
#include <sys/resource.h>
#include <unistd.h>

extern "C" {
#include "src/assets.h"
#include "src/config.h"
#include "src/util.h"
#include "src/variables.h"
#include "src/zelda_rtl.h"
#include "snes/ppu.h"
#include "hd2d/hd2d.h"
#include "hd2d/settings.h"
#include "hd2d/stage.h"
#include "third_party/gl_core/gl_core_3_1.h"
void OpenGLRenderer_Create(struct RendererFuncs *, bool);
const Hd2dScene *__real_Hd2dScene_Capture(void);
}
#include "hd2d/terrain.h"

static void Require(bool condition, const char *name) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", name);
    std::exit(1);
  }
}

static uint16_t vram[0x8000];
static uint16_t colors[256];
static uint16_t blocks[0x1000 * 4];
static Hd2dScene scene;

static void SetOverworld(int area, bool big) {
  scene = {};
  const int margin = kHd2dMargin;
  scene.w = scene.h = (big ? 128 : 64) + 2 * margin;
  scene.x0 = (area & 7) * 512 - margin * 8;
  scene.y0 = ((area & 63) >> 3) * 512 - margin * 8;
  scene.dark_world = (area & 64) != 0;
  scene.vram = vram;
  scene.cgram = scene.full_colours = colors;
  scene.blocks = blocks;
  scene.bg_tile_addr = 0x2000;
  scene.view_x = scene.focus_x = scene.x0 + (margin + 24) * 8;
  scene.view_y = scene.focus_y = scene.y0 + (margin + 24) * 8;
  scene.iris = -1;
  scene.brightness = 1;
  scene.valid = true;
  scene.map_version = 1;
  for (int y = 0; y < scene.h; y++) {
    for (int x = 0; x < scene.w; x++) {
      const int world_x = scene.x0 / 8 + x, world_y = scene.y0 / 8 + y;
      scene.from[y * scene.w + x] =
          world_x < 0 || world_x >= 512 || world_y < 0 || world_y >= 512
              ? -1 : world_y * 512 + world_x;
    }
  }
}

static void TestTerrain(int selected) {
  int count = 0;
  for (int area = 0; area < 128; area++) {
    const int x = (area & 7) * 512, y = ((area & 63) >> 3) * 512;
    const int head = Seamless_AreaAt(x, y);
    if (head != (area & 63) || (selected >= 0 && selected != area)) continue;
    const bool big = Seamless_AreaAt(x + 512, y) == head;
    SetOverworld(area, big);
    std::printf("terrain screen %02x %dx%d\n", area, scene.w, scene.h);
    std::fflush(stdout);
    hd2d::Terrain terrain;
    terrain.Build(scene);
    Require(!terrain.vertices().empty(), "terrain produces a synthetic surface");
    count++;
  }
  Require(count == (selected < 0 ? 80 : 1), "all canonical area heads in both worlds");
  std::printf("PASS %d terrain configurations\n", count);
}

static void TestTerrainEdge() {
  SetOverworld(0x6d, false);
  // Put the position-recognized model anchor in a capture's bottom-right cell.
  constexpr int kIcePalacePosition = 476033 - 512 * 512;
  scene.from[scene.w * scene.h - 1] = kIcePalacePosition;
  hd2d::Terrain terrain;
  terrain.Build(scene);
  Require(!terrain.vertices().empty(), "clipped model leaves the terrain surface");
  std::puts("PASS positioned terrain model at capture edge");
}

extern "C" const Hd2dScene *__wrap_Hd2dScene_Capture(void) { return &scene; }
extern "C" const Hd2dStage *__wrap_Hd2dStage_Capture(void) {
  static Hd2dStage stage;
  return &stage;
}

static void TestRoom() {
  ZeldaInitialize();
  player_is_indoors = 1;
  main_module_index = 7;
  overworld_map_state = 5;
  dungeon_room_index = 1;
  g_zenv.ppu->mode = 1;
  g_zenv.ppu->forcedBlank = false;
  g_zenv.ppu->screenEnabled[0] = 2;
  g_zenv.vram[g_zenv.ppu->bgLayer[1].tileAdr + 0x100 * 16] = 1;
  link_x_coord = 640;
  link_y_coord = 128;
  for (int i = 0; i < 128; i++) oam_buf[i].y = 0xf0;
  std::fill_n(dung_bg2, 4096, (uint16)0x100);
  const auto capture = []() { return __real_Hd2dScene_Capture()->rooms[0]; };
  auto room = capture();
  Require(room.number == 1 && room.num_bars == 0, "current synthetic room without bars");
  submodule_index = 6;
  dungeon_room_index = 2;
  // Recognition markers for the pending room. The previous room stays visible.
  dung_bg1[0] = 0x298d;
  dung_bg1[1] = 0x298e;
  dung_bg1[15] = 0x698d;
  dung_bg1[64 + 2] = 0x299e;
  dung_bg1[128 + 1] = 0x298f;
  dung_bg1[192 + 2] = 0x299d;
  room = capture();
  Require(room.number == 1 && room.num_bars == 0, "pending room cannot mutate retained bars");
  submodule_index = 0;
  room = capture();
  Require(room.number == 2 && room.num_bars == 1, "bars appear when room is accepted");
  std::puts("PASS room transition");
}

static void DrawColorFrame(const RendererFuncs &funcs, bool require_pixels, bool centered) {
  uint8 *pixels = nullptr;
  int pitch = 0;
  funcs.BeginDraw(128, 64, &pixels, &pitch);
  Require(pixels && pitch >= 128 * 4, "allocate synthetic framebuffer");
  for (int y = 0; y < 64; y++)
    std::fill_n(reinterpret_cast<uint32 *>(pixels + y * pitch), 128, 0xffb06018);
  funcs.EndDraw();
  Require(glGetError() == GL_NO_ERROR, "draw submits no GL errors");
  GLint fbo = -1;
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
  Require(fbo == 0, "draw restores presentation framebuffer");
  if (require_pixels) {
    uint8 pixel[4]{};
    glReadPixels(100, 75, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    Require(pixel[0] > 100 && pixel[1] > 40, "custom shader renders visible pixels");
  }
  if (centered) {
    GLint viewport[4]{};
    glGetIntegerv(GL_VIEWPORT, viewport);
    Require(viewport[0] == 0 && viewport[1] == 50 &&
            viewport[2] == 200 && viewport[3] == 100, "2D frame is vertically centered");
  }
}

static decltype(glCompileShader) native_compile;
static void GL_APIENTRY FailShaderCompile(GLuint shader) {
  const char *source = "#version 330 core\n#error synthetic renderer initialization failure\n";
  glShaderSource(shader, 1, &source, nullptr);
  native_compile(shader);
}

static void TestGraphics(const char *mode, const char *shader_path) {
  Require(SDL_Init(SDL_INIT_VIDEO) == 0, SDL_GetError());
  RendererFuncs funcs{};
  const bool unsupported = std::strcmp(mode, "unsupported") == 0;
  const bool custom = std::strcmp(mode, "shader") == 0 || std::strcmp(mode, "effect") == 0;
  g_config.shader = custom ? shader_path : nullptr;
  OpenGLRenderer_Create(&funcs, false);
  auto *window = SDL_CreateWindow("Synthetic test", 0, 0, 200, 200,
                                   SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
  Require(window != nullptr, SDL_GetError());
  const bool initialized = funcs.Initialize(window);
  if (unsupported) {
    Require(!initialized && !SDL_GL_GetCurrentContext(), "unsupported context gives controlled failure");
  } else {
    Require(initialized, "desktop context initializes");
    std::printf("GL %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    if (std::strcmp(mode, "viewport") == 0) {
      Hd2d_SetEnabled(false, true);
      DrawColorFrame(funcs, false, true);
    } else if (std::strcmp(mode, "shader-init") == 0) {
      SetOverworld(2, false);
      Hd2d_SetEnabled(false, true);
      DrawColorFrame(funcs, true, false);
      Hd2d_SetEnabled(true, true);
      native_compile = glCompileShader;
      glCompileShader = FailShaderCompile;
      DrawColorFrame(funcs, true, false);
      glCompileShader = native_compile;
      Require(!Hd2d_IsOn(0), "failed HD-2D shader selects the 2D fallback");
    } else {
      Require(shader_path != nullptr, "custom GLSL path supplied");
      SetOverworld(2, false);
      Hd2d_SetEnabled(false, true);
      DrawColorFrame(funcs, true, false);
      Hd2d_SetEnabled(true, true);
      DrawColorFrame(funcs, false, false);
      GLint vao = -1;
      glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
      Require(vao == 0, "real HD-2D draw leaves its vertex array unbound");
      Hd2d_SetEnabled(false, true);
      if (std::strcmp(mode, "effect") == 0) {
        // Distinguish the offscreen framebuffer defect from the vertex-array defect.
        GLuint bound;
        glGenVertexArrays(1, &bound);
        glBindVertexArray(bound);
        g_hd2d_prefs.grey = 1;
        DrawColorFrame(funcs, true, false);
        g_hd2d_prefs.grey = 0;
        glDeleteVertexArrays(1, &bound);
      }
      DrawColorFrame(funcs, true, false);
    }
    funcs.Destroy();
  }
  SDL_DestroyWindow(window);
  SDL_Quit();
  std::printf("PASS software GL %s\n", mode);
}

#ifndef BASELINE_HARNESS
static void Put16(std::vector<uint8> &bytes, unsigned value) {
  bytes.push_back(value);
  bytes.push_back(value >> 8);
}

static std::vector<uint8> Pack(const std::vector<std::vector<uint8>> &records) {
  std::vector<uint8> bytes;
  size_t offset = 0;
  for (size_t i = 0; i + 1 < records.size(); i++) {
    offset += records[i].size();
    Require(offset < 65536, "fixture uses short offsets");
    Put16(bytes, offset);
  }
  for (const auto &record : records) bytes.insert(bytes.end(), record.begin(), record.end());
  Put16(bytes, records.size() - 1);
  return bytes;
}

static void Put32(std::vector<uint8> &bytes, size_t index, uint32 value) {
  for (size_t i = 0; i < 4; i++) bytes[index + i] = value >> (i * 8);
}

static void TestAssetTable() {
  std::vector<std::vector<uint8>> records(kNumberOfAssets, {1});
  for (int index : {4, 5, 7}) records[index].resize(320 * 2);
  records[57].resize(0x7000);
  records[64] = Pack(std::vector<std::vector<uint8>>(108, {1}));
  records[65] = Pack({{1}});
  records[70].resize(3752 * 8);
  records[79].resize(1800 * 2);
  records[81].resize(75 * 2);
  records[94] = Pack({Pack({Pack({{1}}), Pack(std::vector<std::vector<uint8>>(397, {1}))})});
  records[95] = Pack({Pack({std::vector<uint8>(0x1000), std::vector<uint8>(99, 1)})});
  records[96] = Pack({Pack({{'x'}, {0, 0, 0}})});
  for (int index : {97, 98}) records[index] = Pack(std::vector<std::vector<uint8>>(14, {1}));
  for (int index : {105, 106}) records[index] = Pack(std::vector<std::vector<uint8>>(160, {1}));
  records[107].resize(64);
  records[163].resize(512);
  records[164].resize(3824);
  const uint8 signature[] = {kAssets_Sig};
  std::vector<uint8> file(88 + kNumberOfAssets * 4);
  std::memcpy(file.data(), signature, sizeof(signature));
  Put32(file, 80, kNumberOfAssets);
  for (size_t i = 0; i < records.size(); i++) {
    Put32(file, 88 + i * 4, records[i].size());
    while (file.size() % 4) file.push_back(0);
    file.insert(file.end(), records[i].begin(), records[i].end());
  }
  MemBlk output[kNumberOfAssets]{};
  Require(ParseAssetTable({file.data(), file.size()}, output), "valid synthetic asset table");
  const uint8 marker = 42;
  output[0] = {&marker, 1};
  Require(!ParseAssetTable({file.data(), file.size() - 1}, output) && output[0].ptr == &marker,
          "short asset file leaves previous output intact");
  FILE *fp = std::fopen("zelda3_assets.dat", "wb");
  Require(fp && fwrite(file.data(), 1, file.size(), fp) == file.size() && std::fclose(fp) == 0,
          "write synthetic asset envelope");
  Require(ZeldaReadAssets(true) == kAssetsReady, "publish valid synthetic assets");
  auto *before = g_asset_ptrs[0];
  Require(truncate("zelda3_assets.dat", file.size() - 1) == 0, "truncate fixture");
  Require(ZeldaReadAssets(true) == kAssetsInvalid && g_asset_ptrs[0] == before,
          "invalid reread preserves published assets");
}

static std::vector<uint8> ReadBytes(const char *path) {
  size_t size = 0;
  auto *bytes = ReadWholeFile(path, &size);
  Require(bytes, path);
  std::vector<uint8> result(bytes, bytes + size);
  free(bytes);
  return result;
}

static void TestNative() {
  const uint8 narrow[] = {0, 'Q', 0, 0};
  auto first = FindIndexInMemblk({narrow + 1, 3}, 0);
  Require(first.size == 1 && first.ptr[0] == 'Q', "valid unaligned narrow packed data");
  const uint8 wide[] = {0, 1, 0, 0, 0, 'A', 'B', 1, 32};
  auto second = FindIndexInMemblk({wide + 1, 8}, 1);
  Require(second.size == 1 && second.ptr[0] == 'B', "valid unaligned wide packed data");
  size_t count = 0;
  Require(PackedArrayCount({wide + 1, 8}, &count) && count == 2, "wide offsets validate");
  Require(!FindIndexInMemblk({wide + 1, 1}, 0).ptr, "short packed input rejected");
  const auto patch = ReadBytes("copy.bps");
  const uint8 source[] = {'a', 'b', 'c'};
  size_t length = 0;
  uint8 *target = ApplyBps(source, sizeof(source), patch.data(), patch.size(), 32, &length);
  Require(target && length == 3 && memcmp(target, source, length) == 0, "valid BPS copy");
  free(target);
  Require(!ApplyBps(source, sizeof(source), patch.data(), 4, 32, &length) && length == 3,
          "truncated BPS rejects without publishing output length");
  Require(!ApplyBps(source, sizeof(source), patch.data(), patch.size(), 2, &length),
          "patch respects the caller's output limit");
  TestAssetTable();
  std::puts("PASS packed data, BPS and asset publication");
}

static void TestPersistence() {
  ZeldaInitialize();
  const char *slot = "saves/save7.sav", *prefs = "saves/hd2d_settings.txt";
  g_ram[0x1234] = 42;
  SaveLoadSlot(kSaveLoad_Save, 7);
  Hd2dSettings_Save();
  std::vector<uint8> saved_slot = ReadBytes(slot), saved_prefs = ReadBytes(prefs);
  g_ram[0x1234] = 12;
  SaveLoadSlot(kSaveLoad_Load, 7);
  Require(g_ram[0x1234] == 42, "existing-format snapshot round trip");

  g_zenv.sram[0] = 17;
  ZeldaWriteSram();
  g_zenv.sram[0] = 23;
  ZeldaWriteSram();
  Require(ReadBytes("saves/sram.bak")[0] == 17 && ReadBytes("saves/sram.dat")[0] == 23,
          "SRAM backup contains the previous file");

  struct rlimit old_limit{};
  Require(getrlimit(RLIMIT_FSIZE, &old_limit) == 0, "read file size limit");
  struct rlimit limit{16, old_limit.rlim_max};
  signal(SIGXFSZ, SIG_IGN);
  Require(setrlimit(RLIMIT_FSIZE, &limit) == 0, "inject short writes");
  g_ram[0x1234] = 99;
  SaveLoadSlot(kSaveLoad_Save, 7);
  g_hd2d_prefs.volume = 25;
  Hd2dSettings_Save();
  Require(setrlimit(RLIMIT_FSIZE, &old_limit) == 0, "restore file size limit");
  Require(ReadBytes(slot) == saved_slot && ReadBytes(prefs) == saved_prefs,
          "save and settings preserve previous exports after short writes");
  Require(truncate(slot, 12) == 0, "make a truncated snapshot");
  SaveLoadSlot(kSaveLoad_Load, 7);
  Require(g_ram[0x1234] == 99, "invalid snapshot does not overwrite current RAM");
  Require(truncate("saves/sram.dat", 1) == 0, "make a truncated SRAM file");
  g_zenv.sram[0] = 77;
  ZeldaReadSram();
  Require(g_zenv.sram[0] == 77, "invalid SRAM does not overwrite live data");
  std::puts("PASS snapshot round trip, transactional reads and failed writes");
}
#endif

int main(int argc, char **argv) {
  Require(argc >= 2, "choose a test");
  if (std::strcmp(argv[1], "terrain") == 0)
    TestTerrain(argc > 2 ? std::strtol(argv[2], nullptr, 16) : -1);
  else if (std::strcmp(argv[1], "terrain-edge") == 0)
    TestTerrainEdge();
  else if (std::strcmp(argv[1], "room") == 0)
    TestRoom();
  #ifndef BASELINE_HARNESS
  else if (std::strcmp(argv[1], "native") == 0)
    TestNative();
  else if (std::strcmp(argv[1], "persistence") == 0)
    TestPersistence();
  #endif
  else
    TestGraphics(argv[1], argc > 2 ? argv[2] : nullptr);
}
