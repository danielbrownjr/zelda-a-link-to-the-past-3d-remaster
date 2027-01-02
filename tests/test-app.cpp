// The desktop engine is linked normally. The GL probe substitutes only scene capture.
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <SDL.h>
#include <csignal>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

extern "C" {
#include "src/assets.h"
#include "src/config.h"
#include "src/quick_draw.h"
#include "src/hud.h"
#include "src/ancilla.h"
#include "src/player.h"
void ZeldaHandleControllerEvent(const SDL_Event *event);
#include "src/features.h"
#include "src/nmi.h"
#include "src/opengl.h"
#include "src/qualification.h"
#include "src/misc.h"
#include "src/load_gfx.h"
#include "src/overworld.h"
#include "src/sprite.h"
#include "src/tile_detect.h"
#include "hd2d/gameplay_state.h"
#include "src/util.h"
#include "src/variables.h"
#include "src/sprite_main.h"
#include "src/zelda_rtl.h"
#include "snes/dma.h"
#include "snes/ppu.h"
#include "snes/snes_regs.h"
#include "hd2d/hd2d.h"
#include "hd2d/settings.h"
#include "hd2d/stage.h"
#include "third_party/gl_core/gl_core_3_1.h"
const Hd2dScene *__real_Hd2dScene_Capture(void);
}
#include "hd2d/terrain.h"
#include "hd2d/clock.h"
#include "hd2d/texts.h"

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
static Hd2dStage test_stage;

static void SetOverworld(int area, bool big, Hd2dScene &scene = ::scene) {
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

static int prefetch_area = -1;
static bool capture_view;
static Hd2dRect rendered_view;

extern "C" void __real_Hd2dScene_SetView(const Hd2dRect *);
extern "C" void __wrap_Hd2dScene_SetView(const Hd2dRect *view) {
  if (capture_view && view) rendered_view = *view;
  __real_Hd2dScene_SetView(view);
}

extern "C" int __real_Hd2dScene_Ahead(int *);
extern "C" int __wrap_Hd2dScene_Ahead(int *areas) {
  if (prefetch_area == -1) return __real_Hd2dScene_Ahead(areas);
  if (prefetch_area == -2) return 0;
  areas[0] = prefetch_area;
  prefetch_area = -2;
  return 1;
}

extern "C" void __real_Hd2dScene_CaptureAhead(Hd2dScene *, int);
extern "C" void __wrap_Hd2dScene_CaptureAhead(Hd2dScene *target, int area) {
  if (prefetch_area == -1) {
    __real_Hd2dScene_CaptureAhead(target, area);
    return;
  }
  SetOverworld(area, !kOverworldMapIsSmall[area], *target);
  target->open_world = true;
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
  return &test_stage;
}

// Feed the production open-neighbor builder a second synthetic floor.
// Leave the rest of the harness and the missing-table control unmodified.
static uint64_t GameplayDigest();
static bool room_fixture;
static int unpacked_rooms;
extern "C" void __real_Dungeon_LoadRoom();
extern "C" void __real_Dungeon_LoadAttributeTable();
extern "C" void __wrap_Dungeon_LoadRoom() {
  if (!room_fixture) return __real_Dungeon_LoadRoom();
  ++unpacked_rooms;
  std::fill_n(dung_bg2, 4096, (uint16)0x100);
  std::fill_n(dung_bg1, 4096, (uint16)0);
}
extern "C" void __wrap_Dungeon_LoadAttributeTable() {
  if (!room_fixture) return __real_Dungeon_LoadAttributeTable();
  std::fill_n(dung_bg2_attr_table, 4096, (uint8)0);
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
  room_fixture = true;
  static const uint16 zero[320] = {};
  for (int i = 3; i <= 7; ++i) {
    g_asset_ptrs[i] = reinterpret_cast<const uint8 *>(zero);
    g_asset_sizes[i] = sizeof(zero);
  }
  const auto capture = []() { return __real_Hd2dScene_Capture()->rooms[0]; };
  const auto before = GameplayDigest();
  auto room = capture();
  Require(room.number == 1 && room.num_bars == 0, "current synthetic room without bars");
  Require(unpacked_rooms > 0 && __real_Hd2dScene_Capture()->num_rooms >= 2 &&
          GameplayDigest() == before, "visible adjacent room restores simulation memory");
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
  std::puts("PASS room transition and open-neighbor capture");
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

static void SaveFixtureFrame(const RendererFuncs &funcs, const char *prefix, const char *name) {
  uint8 *pixels = nullptr;
  int pitch = 0;
  funcs.BeginDraw(128, 112, &pixels, &pitch);
  Require(pixels && pitch == 128 * 4, "fixture framebuffer allocated");
  for (int y = 0; y < 112; ++y)
    std::fill_n(reinterpret_cast<uint32 *>(pixels + y * pitch), 128, y < 56 ? 0xffcf4525 : 0xff1763d9);
  funcs.EndDraw();
  Require(glGetError() == GL_NO_ERROR, "fixture rendered without GL errors");
  std::vector<uint8> rgba(200 * 200 * 4);
  glReadPixels(0, 0, 200, 200, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  Require(glGetError() == GL_NO_ERROR, "fixture readback succeeded");
  if (std::strcmp(name, "flat") == 0) {
    const uint8 *low = &rgba[(45 * 200 + 100) * 4], *high = &rgba[(155 * 200 + 100) * 4];
    Require(low[2] > 200 && low[0] < 40 && high[0] > 200 && high[2] < 50,
            "flat fixture keeps channel order and vertical orientation");
  }
  const std::string path = std::string(prefix) + "-" + name + ".ppm";
  FILE *file = std::fopen(path.c_str(), "wb");
  Require(file != nullptr, "open fixture output");
  std::fprintf(file, "P6\n200 200\n255\n");
  for (size_t i = 0; i < rgba.size(); i += 4)
    Require(std::fwrite(&rgba[i], 1, 3, file) == 3, "write fixture pixel");
  Require(std::fclose(file) == 0, "close fixture output");
}

static void TestFrameFixtures(const RendererFuncs &funcs, const char *prefix) {
  Require(prefix != nullptr, "fixture output prefix");
  ZeldaInitialize();
  Hd2d_SetEnabled(false, true);
  SaveFixtureFrame(funcs, prefix, "flat");
  Hd2d_SetEnabled(true, true);
  SetOverworld(2, false);
  std::fill(std::begin(blocks), std::end(blocks), 1);
  std::fill_n(&vram[scene.bg_tile_addr], 8, 0x00ff);
  std::fill_n(&vram[0x4000], 8, 0x00ff);
  colors[1] = 9 | 21 << 5 | 13 << 10;
  colors[129] = 31 | 8 << 5 | 3 << 10;
  const int center = kHd2dMargin + 24;
  scene.words[center * scene.w + center - 3] = 0x188;
  scene.words[(center + 1) * scene.w + center - 3] = 0x198;
  scene.num_parts = 1;
  Hd2dPart &part = scene.parts[0];
  part.x = scene.focus_x - 4;
  part.y = scene.focus_y - 8;
  part.base_y = part.foot_y = scene.focus_y;
  part.foot_x = scene.focus_x;
  part.level_x = -1;
  part.addr = 0x4000;
  part.figure = kHd2dOwner_Link * 32;
  part.stone = -1;
  part.size = 8;
  scene.num_lights = 1;
  scene.lights[0] = {scene.focus_x + 10, scene.focus_y, 28, 64, 0.9f, 0.3f, 0.2f};
  SaveFixtureFrame(funcs, prefix, "terrain");
  Require(Hd2d_IsOn(0), "terrain fixture retains HD-2D");

  // A synthetic lawn and platform exercise the grove's sparse draw ranges.
  SetOverworld(0, false);
  scene.grove = true;
  scene.map_version = 2;
  scene.mood = kHd2dMood_GroveClear;
  scene.view_x = scene.focus_x = scene.x0 + kHd2dMargin * 8 + 120;
  scene.view_y = scene.focus_y = scene.y0 + kHd2dMargin * 8 + 205;
  colors[1] = 9 | 19 << 5 | 9 << 10;
  colors[2] = 21 | 18 << 5 | 13 << 10;
  colors[3] = 5 | 19 << 5 | 12 << 10;
  colors[4] = 5 | 16 << 5 | 9 << 10;
  colors[5] = 4 | 13 << 5 | 6 << 10;
  std::fill_n(vram + scene.bg_tile_addr + 16, 8, 0xff00);
  std::fill_n(vram + scene.bg_tile_addr + 32, 8, 0xffff);
  std::fill_n(vram + scene.bg_tile_addr + 56, 8, 0x00ff);
  std::fill_n(vram + scene.bg_tile_addr + 64, 8, 0x00ff);
  std::fill_n(vram + scene.bg_tile_addr + 72, 8, 0x00ff);
  for (int y = 0; y < 64; ++y) {
    for (int x = 0; x < 32; ++x) {
      auto &word = scene.words[(y + kHd2dMargin) * scene.w + x + kHd2dMargin];
      if (x < 4 || x >= 28 || y < 5)
        word = 2 + (x + y) % 3;
      else if (x >= 12 && x < 19 && y >= 16 && y < 27)
        word = 1;
    }
  }
  SaveFixtureFrame(funcs, prefix, "grove");
  Require(Hd2d_IsOn(0), "grove fixture retains HD-2D");

  test_stage.kind = kHd2dStage_Floors;
  test_stage.shown[0] = true;
  test_stage.brightness = 1;
  for (int y = 0; y < 224; ++y)
    for (int x = 0; x < 256; ++x)
      test_stage.px[0][y * 256 + x] = ((x / 32 + y / 32) & 1) ? 0xff406eb0 : 0xff8aaf24;
  SaveFixtureFrame(funcs, prefix, "stage");
  Require(Hd2d_IsOn(0), "stage fixture retains HD-2D");
}

static decltype(glCompileShader) native_compile;
static decltype(glCheckFramebufferStatus) native_fbo_status;
static decltype(glBufferData) native_buffer_data;
static decltype(glLinkProgram) native_link;
static decltype(glTexImage2D) native_tex_image;
static size_t fail_realloc_size;
static decltype(glDrawArrays) native_draw_arrays;
static decltype(glTexSubImage2D) native_tex_sub_image;
static unsigned draw_calls;

static void GL_APIENTRY DrawWithLateError(GLenum mode, GLint first, GLsizei count) {
  native_draw_arrays(mode, first, count);
  native_draw_arrays(mode, first, -1);
  ++draw_calls;
}

static void GL_APIENTRY FailTextureUpdate(GLenum target, GLint level, GLint x, GLint y,
                                           GLsizei width, GLsizei height,
                                           GLenum format, GLenum type, const void *pixels) {
  glTexSubImage2D = native_tex_sub_image;
  native_tex_sub_image(target, level, x, y, -1, height, format, type, pixels);
}

extern "C" void *__real_realloc(void *, size_t);
extern "C" void *__wrap_realloc(void *data, size_t size) {
  if (fail_realloc_size && size == fail_realloc_size) {
    fail_realloc_size = 0;
    return nullptr;
  }
  return __real_realloc(data, size);
}

static GLenum GL_APIENTRY FailFramebuffer(GLenum target) {
  glCheckFramebufferStatus = native_fbo_status;
  return GL_FRAMEBUFFER_UNSUPPORTED;
}

static void GL_APIENTRY FailBuffer(GLenum target, GLsizeiptr size, const void *data, GLenum usage) {
  glBufferData = native_buffer_data;
  native_buffer_data(target, -1, data, usage);
}

static void GL_APIENTRY FailLink(GLuint program) {
  glLinkProgram = native_link;
}

static void GL_APIENTRY FailTexture(GLenum target, GLint level, GLint format,
                                    GLsizei width, GLsizei height, GLint border,
                                    GLenum source, GLenum type, const void *pixels) {
  glTexImage2D = native_tex_image;
  native_tex_image(target, level, format, -1, height, border, source, type, pixels);
}
static void GL_APIENTRY FailShaderCompile(GLuint shader) {
  const char *source = "#version 330 core\n#error synthetic renderer initialization failure\n";
  glShaderSource(shader, 1, &source, nullptr);
  native_compile(shader);
}

static void TestErrorAttribution(const RendererFuncs &funcs) {
  Hd2d_SetEnabled(false, true);
  DrawColorFrame(funcs, true, false);
  native_draw_arrays = glDrawArrays;
  glDrawArrays = DrawWithLateError;
  for (unsigned frame = 1; frame <= 4; ++frame) {
    DrawColorFrame(funcs, true, false);
    Require(draw_calls == frame, "a late draw error does not discard the next frame");
  }

  native_tex_sub_image = glTexSubImage2D;
  glTexSubImage2D = FailTextureUpdate;
  DrawColorFrame(funcs, false, false);
  Require(draw_calls == 4, "an actual upload error skips the frame");
  DrawColorFrame(funcs, true, false);
  Require(draw_calls == 5, "the next valid upload is presented");
  glDrawArrays = native_draw_arrays;
}

static void TestReconstructedAnimation(const RendererFuncs &funcs) {
  Hd2d_SetEnabled(true, true);
  g_hd2d_dev_tick = 0;
  DrawColorFrame(funcs, false, false);
  Hd2d_SetEnabled(true, false);
  Require(OpenGLRenderer_RecreateContext(), "animation context replacement");
  DrawColorFrame(funcs, false, false);

  const auto pixel = [&]() {
    uint32_t rgba = 0;
    glReadPixels(100, 75, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &rgba);
    Require(glGetError() == GL_NO_ERROR, "read animated frame");
    return rgba;
  };
  const auto full = pixel();
  Hd2d_Toggle();
  g_hd2d_dev_tick = 6;
  DrawColorFrame(funcs, false, false);
  const auto fading = pixel();
  for (int tick = 12; tick <= 30; tick += 6) {
    g_hd2d_dev_tick = tick;
    DrawColorFrame(funcs, false, false);
  }
  const auto flat = pixel();
  Require(fading != full && fading != flat, "context replacement retains an animated cross-fade");

  Hd2d_SetEnabled(true, true);
  DrawColorFrame(funcs, false, false);
  Require(OpenGLRenderer_RecreateContext(), "immediate mode context replacement");
  DrawColorFrame(funcs, false, false);
  Hd2d_Toggle();
  DrawColorFrame(funcs, true, false);
  Require(pixel() == flat, "intentional immediate mode survives context replacement");
  g_hd2d_dev_tick = -1;
}

static decltype(glGetUniformLocation) native_uniform_location;
static decltype(glUniform1f) native_uniform_write;
static GLint share_location = -1;
static float terrain_share;

static GLint GL_APIENTRY TrackShareUniform(GLuint program, const GLchar *name) {
  const GLint location = native_uniform_location(program, name);
  share_location = std::strcmp(name, "uShare") == 0 ? location : -1;
  return location;
}

static void GL_APIENTRY TrackUniformWrite(GLint location, GLfloat value) {
  if (location >= 0 && location == share_location && value > 0) terrain_share = value;
  native_uniform_write(location, value);
}

// Probe the actual linked programs in each profile, including the draw after context replacement.
static GLuint scene_program, lens_program;
static decltype(glMultiDrawArrays) native_multi_draw;
static unsigned ranges_drawn;

static GLint GL_APIENTRY TrackSceneProgram(GLuint program, const GLchar *name) {
  if (!std::strcmp(name, "uSeason")) scene_program = program;
  if (!std::strcmp(name, "uLong")) lens_program = program;
  return native_uniform_location(program, name);
}

static void GL_APIENTRY CheckDrawRanges(GLenum mode, const GLint *first, const GLsizei *counts, GLsizei n) {
  for (int i = 0; i < n; ++i)
    Require(counts[i] > 0, "llvmpipe never receives an empty multi-draw range");
  ranges_drawn += n;
  native_multi_draw(mode, first, counts, n);
}

static void TestV15Graphics(const RendererFuncs &funcs, bool gles) {
  ZeldaInitialize();
  Hd2d_SetEnabled(true, true);
  if (!Hd2d_IsOn(1)) Hd2d_ToggleFilters();
  const auto draw = [&]() {
    scene_program = lens_program = 0;
    native_uniform_location = glGetUniformLocation;
    native_multi_draw = glMultiDrawArrays;
    glGetUniformLocation = TrackSceneProgram;
    if (!gles) glMultiDrawArrays = CheckDrawRanges;
    DrawColorFrame(funcs, false, false);
    glGetUniformLocation = native_uniform_location;
    glMultiDrawArrays = native_multi_draw;
    Require(Hd2d_IsOn(0) && scene_program && lens_program, "v1.5 real scene and lens passes ran");
  };
  const auto uniform = [](GLuint program, const char *name, int index = 0) {
    GLint location = glGetUniformLocation(program, name);
    Require(location >= 0, name);
    float value[16] = {};
    glGetUniformfv(program, location, value);
    Require(glGetError() == GL_NO_ERROR, "read linked shader input");
    return value[index];
  };
  SetOverworld(2, false);
  std::fill_n(vram + scene.bg_tile_addr, 8, 0x00ff);
  colors[1] = 9 | 21 << 5 | 13 << 10;
  setenv("SEASON", "3", 1);
  setenv("WEATHER", "0.6,0.4,0.5,0.3,0.8", 1);
  draw();
  Require(uniform(scene_program, "uSeason", 1) == 1 &&
          std::fabs(uniform(scene_program, "uDrops") - 0.6f) < 0.001f,
          "autumn and controlled rain reach the scene shader");
  setenv("SEASON", "4", 1);
  setenv("WEATHER", "0,0,0,0,0", 1);
  draw();
  Require(uniform(scene_program, "uSeason", 2) == 1 && uniform(scene_program, "uIce") == 1,
          "winter reaches the ice pass");

  static Hd2dScene next;
  SetOverworld(3, false, next);
  Hd2d_Prepare(&next);
  Require(OpenGLRenderer_RecreateContext(), "rebuild with a crossing under construction");
  Require(!Hd2d_Prepared(), "new context has no stale crossing geometry");
  Hd2d_TakePrepared(2, true);
  draw();
  Hd2d_Prepare(&next);
  Hd2d_CancelPrepare();
  Require(!Hd2d_Prepared(), "cancelled geometry cannot be taken");
  Hd2d_Prepare(&next);
  Hd2d_TakePrepared(2, true);
  scene = next;
  scene.map_version = 2;
  draw();

  // One synthetic room in the height-map path. Black in both profiles would also pass a parity check.
  // Dungeon_ObjectTiles reads the four pillar signatures. None matches the test floor.
  static const uint16 pillar_tiles[0x1000] = {};
  const auto *saved_tiles = g_asset_ptrs[69];
  g_asset_ptrs[69] = reinterpret_cast<const uint8 *>(pillar_tiles);
  scene.map_version++;
  scene.indoors = true;
  scene.num_rooms = 1;
  scene.rooms[0].x = scene.rooms[0].y = kHd2dMargin;
  scene.rooms[0].number = 1;
  scene.rooms[0].group2 = -1;
  std::fill_n(scene.words, scene.w * scene.h, 0x100);
  std::fill_n(vram + scene.bg_tile_addr + 0x100 * 16, 8, 0x00ff);
  draw();
  const float rad = 3.14159f / 180;
  Require(std::fabs(uniform(scene_program, "uView", 6) - std::sin(55 * rad)) < 0.001f &&
          std::fabs(uniform(scene_program, "uRise") - std::tan(52 * rad)) < 0.001f &&
          uniform(lens_program, "uLong") == 2 && g_hd2d_prefs.wall_steep == 0,
          "v1.5 room defaults use 55 degree pitch, 52 degree walls, no slope and a 2x lens");
  std::vector<uint8> pixels(200 * 200 * 4);
  glReadPixels(0, 0, 200, 200, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
  size_t visible = 0;
  for (size_t i = 0; i < pixels.size(); i += 4)
    if (pixels[i + 1] > 30 && pixels[i + 1] > pixels[i]) ++visible;
  Require(glGetError() == GL_NO_ERROR && visible > 1000, "synthetic green room floor remains visible");
  Require(gles || ranges_drawn, "desktop sent nonempty geometry batches");
  g_hd2d_prefs.angle = g_hd2d_prefs.room_lens = 0;
  g_hd2d_prefs.wall_less = 15;
  draw();
  Require(std::fabs(uniform(scene_program, "uView", 6) - std::sin(41 * rad)) < 0.001f &&
          std::fabs(uniform(scene_program, "uRise") - 1) < 0.001f &&
          uniform(lens_program, "uLong") == 1, "matched legacy camera and wall height");
  g_hd2d_prefs.wall_steep = 1;
  draw();
  g_asset_ptrs[69] = saved_tiles;

  // A failed upload from a callback in C must wait for capture to restore game state before fallback.
  Hd2d_Prepare(&next);
  native_buffer_data = glBufferData;
  glBufferData = FailBuffer;
  Hd2d_TakePrepared(4, true);
  Require(glBufferData == native_buffer_data && Hd2d_IsOn(0), "crossing upload error deferred until draw");
  DrawColorFrame(funcs, true, false);
  Require(!Hd2d_IsOn(0), "failed crossing upload uses the normal 2D fallback");
  std::printf("PASS v1.5 weather, ice, prepared terrain, context, room (%zu visible pixels), default and legacy camera\n", visible);
}

static void TestRebuiltCameraAndTerrain(const RendererFuncs &funcs) {
  SetOverworld(2, false);
  Hd2d_SetEnabled(true, true);
  Hd2d_SetEnabled(true, false);
  g_hd2d_dev_tick = 0;
  Require(OpenGLRenderer_RecreateContext(), "rebuild before camera and terrain checks");
  g_hd2d_prefs.soft = 1;
  capture_view = true;
  DrawColorFrame(funcs, false, false);
  const float initial = rendered_view.x0;
  scene.view_x += 32;
  g_hd2d_dev_tick = 2;
  DrawColorFrame(funcs, false, false);
  const float eased = rendered_view.x0;
  Hd2d_SetEnabled(true, true);
  DrawColorFrame(funcs, false, false);
  std::printf("Camera left edge, initial %.2f, eased %.2f, immediate %.2f\n",
              initial, eased, rendered_view.x0);
  Require(std::fabs(eased - initial) > 0.1f &&
          std::fabs(eased - initial) < std::fabs(rendered_view.x0 - initial),
          "camera easing survives replacement and responds to immediate mode");
  capture_view = false;

  Hd2d_SetEnabled(true, false);
  Require(OpenGLRenderer_RecreateContext(), "rebuild before a prefetched terrain handoff");
  // The prefetch cache consults the shared area's size table even with synthetic capture.
  static uint8_t area_sizes[128] = {};
  area_sizes[3] = 1;
  const auto *previous_area_sizes = g_asset_ptrs[107];
  g_asset_ptrs[107] = area_sizes;
  prefetch_area = 3;
  scene.open_world = true;
  scene.map_version = 2;
  g_hd2d_dev_tick = 0;
  DrawColorFrame(funcs, false, false);
  Require(prefetch_area == -2, "synthetic neighbor was requested by shared renderer");
  SetOverworld(3, !kOverworldMapIsSmall[3]);
  scene.open_world = true;
  scene.map_version = 3;
  native_uniform_location = glGetUniformLocation;
  native_uniform_write = glUniform1f;
  glGetUniformLocation = TrackShareUniform;
  glUniform1f = TrackUniformWrite;
  g_hd2d_dev_tick = 2;
  terrain_share = 0;
  DrawColorFrame(funcs, false, false);
  const float first = terrain_share;
  g_hd2d_dev_tick = 4;
  terrain_share = 0;
  DrawColorFrame(funcs, false, false);
  Require(first > 0 && terrain_share > first && terrain_share < 1,
          "prefetched terrain continues cross-fading after context replacement");
  Hd2d_SetEnabled(true, true);
  terrain_share = 0;
  DrawColorFrame(funcs, false, false);
  Require(terrain_share == 0, "immediate mode ends the terrain fade");
  glGetUniformLocation = native_uniform_location;
  glUniform1f = native_uniform_write;
  prefetch_area = -1;
  g_asset_ptrs[107] = previous_area_sizes;
  g_hd2d_dev_tick = -1;
  std::printf("Terrain fade advanced from %.3f to the next blended frame\n", first);
  std::puts("PASS reconstructed camera easing and terrain fades");
}

static bool report_requested_version;
extern "C" int SDLCALL __real_SDL_GL_GetAttribute(SDL_GLattr attr, int *value);
extern "C" int SDLCALL __wrap_SDL_GL_GetAttribute(SDL_GLattr attr, int *value) {
  // Simulate SDL reporting the original request despite a lower context.
  if (report_requested_version &&
      (attr == SDL_GL_CONTEXT_MAJOR_VERSION || attr == SDL_GL_CONTEXT_MINOR_VERSION)) {
    *value = 3;
    return 0;
  }
  return __real_SDL_GL_GetAttribute(attr, value);
}

#include "states-cases.inc"

static void TestViewPolicy(const RendererFuncs *draw);
#ifdef TOUCH_QUICK_TEST
static void TestTouchQuick(const RendererFuncs *draw);
#define QuickProbe TestTouchQuick
#else
static void TestQuickDraw(const RendererFuncs *draw);
#define QuickProbe TestQuickDraw
#endif
static void CheckFallbackPolicy();

#include "knight.inc"

static void TestGraphics(const char *mode, const char *shader_path) {
  Require(SDL_Init(SDL_INIT_VIDEO) == 0, SDL_GetError());
  const bool gles = std::strncmp(mode, "gles-", 5) == 0;
  if (gles) mode += 5;
  RendererFuncs funcs{};
  const bool lower_version = std::strcmp(mode, "lower-version") == 0;
  const bool unsupported = lower_version || std::strcmp(mode, "unsupported") == 0;
  const bool custom = std::strcmp(mode, "shader") == 0 || std::strcmp(mode, "effect") == 0;
  g_config.shader = custom ? shader_path : nullptr;
  OpenGLRenderer_Create(&funcs, gles);
  if (lower_version) {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
  }
  const bool knight = std::strcmp(mode, "knight") == 0;
  auto *window = SDL_CreateWindow("Synthetic test", 0, 0, knight ? kKnightWidth : 200, knight ? kKnightHeight : 200,
                                   SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
  Require(window != nullptr, SDL_GetError());
  if (lower_version) {
    SDL_GLContext probe = SDL_GL_CreateContext(window);
    Require(probe != nullptr, "software driver can create the lower-version context");
    SDL_GL_DeleteContext(probe);
  }
  report_requested_version = lower_version;
  const bool initialized = funcs.Initialize(window);
  report_requested_version = false;
  if (unsupported) {
    Require(!initialized && !SDL_GL_GetCurrentContext(), "unsupported context gives controlled failure");
  } else {
    Require(initialized, "desktop context initializes");
    std::printf("GL %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    const char *version = reinterpret_cast<const char *>(glGetString(GL_VERSION));
    Require((std::strncmp(version, "OpenGL ES ", 10) == 0) == gles, "the negotiated GL profile matches the request");
    if (knight) {
      TestKnight(funcs);
    } else if (std::strcmp(mode, "viewport") == 0) {
      Hd2d_SetEnabled(false, true);
      DrawColorFrame(funcs, false, true);
    } else if (std::strcmp(mode, "error-attribution") == 0) {
      TestErrorAttribution(funcs);
    } else if (std::strcmp(mode, "parity") == 0) {
      TestFrameFixtures(funcs, shader_path);
    } else if (std::strcmp(mode, "v15-graphics") == 0) {
      TestV15Graphics(funcs, gles);
      CheckFallbackPolicy();
    } else if (std::strcmp(mode, "quick-draw-gl") == 0) {
      QuickProbe(&funcs);
    } else if (std::strcmp(mode, "view-policy-skip") == 0) {
      TestViewPolicy(&funcs);
    } else if (std::strcmp(mode, "post-effects") == 0) {
      SetOverworld(2, false);
      Hd2d_SetEnabled(true, true);
      Hd2d_ToggleFilters();
      g_hd2d_prefs.grey = 1;
      DrawColorFrame(funcs, false, false);
      Require(Hd2d_IsOn(0), "lit scene and post effects remain active");
      Hd2d_SetEnabled(false, true);
      DrawColorFrame(funcs, false, false);
      g_hd2d_prefs.grey = 0;
    } else if (std::strcmp(mode, "staging-failure") == 0) {
      Hd2d_SetEnabled(false, true);
      fail_realloc_size = 113 * 73 * 4;
      uint8 *pixels = nullptr;
      int pitch = -1;
      funcs.BeginDraw(113, 73, &pixels, &pitch);
      Require(!fail_realloc_size && !pixels && pitch == 0, "staging failure skips the frame");
      DrawColorFrame(funcs, true, false);
    } else if (std::strcmp(mode, "fbo-failure") == 0 || std::strcmp(mode, "buffer-failure") == 0 ||
               std::strcmp(mode, "link-failure") == 0 || std::strcmp(mode, "texture-failure") == 0) {
      SetOverworld(2, false);
      Hd2d_SetEnabled(false, true);
      DrawColorFrame(funcs, true, false);
      Hd2d_SetEnabled(true, true);
      if (std::strcmp(mode, "fbo-failure") == 0) {
        native_fbo_status = glCheckFramebufferStatus;
        glCheckFramebufferStatus = FailFramebuffer;
      } else if (std::strcmp(mode, "buffer-failure") == 0) {
        native_buffer_data = glBufferData;
        glBufferData = FailBuffer;
      } else if (std::strcmp(mode, "texture-failure") == 0) {
        native_tex_image = glTexImage2D;
        glTexImage2D = FailTexture;
      } else {
        native_link = glLinkProgram;
        glLinkProgram = FailLink;
      }
      DrawColorFrame(funcs, true, false);
      Require(!Hd2d_IsOn(0), "failed HD-2D setup releases partial resources and falls back");
      Require(OpenGLRenderer_RecreateContext(), "failed graphics initialization permits context recreation");
      Hd2d_SetEnabled(true, true);
      DrawColorFrame(funcs, false, false);
      Require(Hd2d_IsOn(0), "HD-2D initializes after the injected failure");
    } else if (std::strcmp(mode, "recreate") == 0) {
      ZeldaInitialize();
      TestPreviewGraphics();
      SetOverworld(2, false);
      const uint64_t before = GameplayDigest();
      Hd2d_SetEnabled(true, true);
      for (int i = 0; i < 3; ++i) {
        DrawColorFrame(funcs, false, false);
        Require(Hd2d_IsOn(0), "HD-2D draw succeeds in each context");
        Require(OpenGLRenderer_RecreateContext(), "recreate context on the same SDL window");
        Require(SDL_GL_GetCurrentWindow() == window && Hd2d_IsOn(0), "window and rendering option survive");
        TestPreviewGraphics();
        Require(GameplayDigest() == before, "context replacement preserves gameplay and persistence");
      }
      TestReconstructedAnimation(funcs);
      TestRebuiltCameraAndTerrain(funcs);
      Require(GameplayDigest() == before, "reconstructed animation preserves gameplay and persistence");
      Hd2d_SetEnabled(false, true);
      funcs.Destroy();
      Require(!SDL_GL_GetCurrentContext(), "destroy releases the renderer context");
      Require(funcs.Initialize(window), "initialize again after destruction");
      DrawColorFrame(funcs, true, false);
    } else if (std::strcmp(mode, "recover-lost-context") == 0) {
      Hd2d_SetEnabled(false, true);
      DrawColorFrame(funcs, true, false);
#ifdef POCKET_MEASURE
      Qual_Start();
      Qual_Enable(true);
      Qual_BeginStep(kQualPlay);
      Qual_EndSimulation(kQualPlay);
      Qual_BeginRender();
      DrawColorFrame(funcs, true, false);
      Qual_EndStep();
#endif
      auto replacement = SDL_GL_CreateContext(window);
      Require(replacement && SDL_GL_GetCurrentContext() == replacement, "SDL supplies a replacement context");
      GLuint texture = 0;
      glGenTextures(1, &texture);
      glBindTexture(GL_TEXTURE_2D, texture);
      Require(OpenGLRenderer_RecoverLostContext(window, true), "adopt SDL's replacement context");
      Require(glIsTexture(texture), "abandon old GL names without deleting replacement textures");
      glDeleteTextures(1, &texture);
      DrawColorFrame(funcs, true, false);

      SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 99);
      Require(!OpenGLRenderer_RecoverLostContext(window, false), "unavailable replacement fails cleanly");
      Require(!OpenGLRenderer_RecreateContext() && !SDL_GL_GetCurrentContext(),
              "failed replacement leaves no renderer-owned context");
      OpenGLRenderer_Create(&funcs, gles);
      Require(funcs.Initialize(window), "fresh initialize recovers on the existing window");
#ifdef POCKET_MEASURE
      char snapshot[kQualJsonSize];
      Require(Qual_Poll(snapshot, sizeof(snapshot), true) &&
              std::strstr(snapshot, "context_adopted") && std::strstr(snapshot, "context_recovery_failed") &&
              std::strstr(snapshot, "\"presented\":1") && std::strstr(snapshot, "\"live\":null"),
              "adoption and failed replacement delimit measured swaps");
      Qual_Enable(false);
      std::puts("PASS observed real GL swap, adoption, failed recovery and window reset");
#endif
      DrawColorFrame(funcs, true, false);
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
    funcs.Destroy();
  }
  SDL_DestroyWindow(window);
  SDL_Quit();
  std::printf("PASS software %s %s\n", gles ? "GLES" : "GL", mode);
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
  fp = std::fopen("synthetic-good-assets.dat", "wb");
  Require(fp && fwrite(file.data(), 1, file.size(), fp) == file.size() && std::fclose(fp) == 0,
          "save synthetic fixture for the launcher");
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

static void TestPreferences() {
  ZeldaInitialize();
  ParseConfigFile("/dev/null");
  const auto &p = g_hd2d_prefs;
  Require(p.angle + kHd2dAngle_Usual == 55 && kHd2dWall_Most - p.wall_less == 52 &&
          p.wall_steep == 0 && p.room_lens == 2 && p.vsync && p.seamless,
          "fresh v1.5 camera, geometry and presentation defaults");
  const auto write = [](const char *path, const char *text) {
    WriteBytes(path, std::vector<uint8>(text, text + std::strlen(text)));
  };
  const char *settings = "saves/hd2d_settings.txt";
  write(settings, "german 1\nangle 41\nsoft 0\nvolume 57\nvsync 0\nseamless 0\nitems 1\nsharp 75\n");
  write("saves/hd2d_time.txt", "11.750 1\n");
  const auto original = ReadBytes(settings);
  Hd2dSettings_Load();
  Require(p.menu_language == kMenu_De && p.angle == 0 && p.volume == 57 && !p.vsync &&
          !p.seamless && !g_seamless_wanted && !p.soft && p.sharp == 75 && p.item_switch &&
          ReadBytes(settings) == original, "alpha.3 preferences load without replacing user values");
  Require(hd2d::ClockMode() == 1 && hd2d::ClockHour() == 11.75f, "legacy two-field clock");
  hd2d::ClockSet(2);
  const auto clock = ReadBytes("saves/hd2d_time.txt");
  Require(std::string(clock.begin(), clock.end()).find("11.750 2 ") == 0, "real-time mode and year persisted");
  Require(p.quick_draw == 0 && QuickDraw_Binding() == kGamepadBtn_R2, "old preferences default to free RT");
  auto &live = g_hd2d_prefs;
  live.quick_draw = 1;
  live.wall_less = 15;
  live.wall_steep = -3;
  live.room_lens = 4;
  live.season = hd2d::kSeason_Winter;
  live.year = 3;
  live.weather_often = 4;
  Require(SetControlButton(12, kGamepadBtn_R3), "assign a free button to quick save");
  Hd2dSettings_Save();
  live.quick_draw = 4;
  live.wall_less = live.wall_steep = live.room_lens = live.season = live.year = live.weather_often = 0;
  ResetControlButtons();
  Hd2dSettings_Load();
  Require(QuickDraw_Binding() == kGamepadBtn_L2, "persist Quick Draw separately");
  Require(p.angle == 0 && p.wall_less == 15 && p.wall_steep == -3 && p.room_lens == 4 &&
          p.year == 3 && p.season == hd2d::kSeason_Winter && p.weather_often == 4 &&
          GetControlButton(12) == kGamepadBtn_R3 && p.volume == 57, "round trip camera, sky and shortcuts");
  Require(Hd2d_SeasonStep(), "fixed winter active");
  const float winter = hd2d::SeasonRun(0).winter;
  live.season = hd2d::kSeason_Summer;
  for (int i = 0; i < 90; ++i) hd2d::SeasonRun(0.1f);
  Require(hd2d::SeasonRun(0).winter == winter, "repeated draws do not advance seasonal physics");
  for (int i = 0; i < 60; ++i) Hd2d_SeasonStep();
  Require(hd2d::SeasonRun(0).summer > 0.99f, "logical steps change season without draws");
  std::puts("PASS alpha.3 settings, v1.5 defaults, real clock, camera, weather, remaps and logical season");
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
  std::puts("PASS snapshot round trip, transactional reads and failed writes");
}
static void WriteBytes(const char *path, const std::vector<uint8> &bytes) {
  FILE *file = std::fopen(path, "wb");
  Require(file && (bytes.empty() || fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size()) &&
          fclose(file) == 0,
          path);
}

static unsigned FileMode(const char *path) {
  struct stat info{};
  Require(lstat(path, &info) == 0, path);
  return info.st_mode & 0777;
}

static void TestSram() {
  ZeldaInitialize();
  constexpr size_t kSize = 8192;
  const char *save = "saves/sram.dat", *backup = "saves/sram.bak";
  std::vector<uint8> complete(kSize, 17), updated(kSize, 23);
  mode_t previous_mask = umask(0027);
  std::memcpy(g_zenv.sram, complete.data(), kSize);
  ZeldaWriteSram();
  Require(ReadBytes(save) == complete && FileMode(save) == 0640, "new SRAM honors umask");
  Require(chmod(save, 0660) == 0, "set ordinary existing SRAM permissions");
  std::memset(g_zenv.sram, 0, kSize);
  ZeldaReadSram();
  Require(std::memcmp(g_zenv.sram, complete.data(), kSize) == 0, "legacy valid SRAM loads in full");
  std::memcpy(g_zenv.sram, updated.data(), kSize);
  ZeldaWriteSram();
  Require(ReadBytes(backup) == complete && ReadBytes(save) == updated && FileMode(save) == 0660,
          "valid SRAM backs up and retains the existing mode across replacement");
  umask(previous_mask);

  const size_t unusual_sizes[] = {0, 100, kSize + 1, 32768};
  std::vector<std::vector<uint8>> expected_recovery;
  for (size_t bytes : unusual_sizes) {
    std::vector<uint8> unusual(bytes, 41);
    WriteBytes(save, unusual);
    std::memset(g_zenv.sram, 77, kSize);
    ZeldaReadSram();
    const std::vector<uint8> expected_read(kSize, bytes >= kSize ? 41 : 77);
    Require(std::memcmp(g_zenv.sram, expected_read.data(), kSize) == 0,
            "short SRAM is rejected and oversized SRAM loads the supported prefix");
    std::memcpy(g_zenv.sram, updated.data(), kSize);
    ZeldaWriteSram();
    Require(ReadBytes(save) == updated && ReadBytes(backup) == complete,
            "unusual SRAM is replaced without overwriting the valid backup");
    expected_recovery.push_back(unusual);
  }

  // A short old file can be archived within the limit, but the new 8 KiB write fails.
  const std::vector<uint8> prior(4, 54);
  WriteBytes(save, prior);
  struct rlimit old_limit{};
  Require(getrlimit(RLIMIT_FSIZE, &old_limit) == 0, "read file size limit");
  struct rlimit limit{16, old_limit.rlim_max};
  auto previous_handler = signal(SIGXFSZ, SIG_IGN);
  Require(previous_handler != SIG_ERR && setrlimit(RLIMIT_FSIZE, &limit) == 0, "inject SRAM write failure");
  ZeldaWriteSram();
  Require(setrlimit(RLIMIT_FSIZE, &old_limit) == 0, "restore file size limit");
  signal(SIGXFSZ, previous_handler);
  Require(ReadBytes(save) == prior && ReadBytes(backup) == complete,
          "failed SRAM publication leaves both canonical and good backup files intact");
  expected_recovery.push_back(prior);

  std::vector<std::vector<uint8>> recovered;
  for (const auto &entry : std::filesystem::directory_iterator("saves")) {
    const auto name = entry.path().filename().string();
    if (name.rfind("sram-recovery.", 0) == 0)
      recovered.push_back(ReadBytes((entry.path() / "sram.dat").c_str()));
    Require(name.find(".tmp.") == std::string::npos, "failed SRAM write cleans staging");
  }
  std::sort(recovered.begin(), recovered.end());
  std::sort(expected_recovery.begin(), expected_recovery.end());
  Require(recovered == expected_recovery, "each complete unusual file has a distinct recovery copy");

  Require(unlink(save) == 0 && symlink("sram.bak", save) == 0, "create final-component SRAM symlink");
  std::memcpy(g_zenv.sram, updated.data(), kSize);
  ZeldaReadSram();
  ZeldaWriteSram();
  Require(std::memcmp(g_zenv.sram, updated.data(), kSize) == 0 && std::filesystem::is_symlink(save) &&
          ReadBytes(backup) == complete, "SRAM symlink and target are left alone");
  std::puts("PASS SRAM compatibility, unusual backups, permissions and failed writes");
}

static bool WriteOneByte(FILE *file, void *) {
  return fputc('x', file) == 'x';
}

static void TestAtomicPermissions() {
  const char *path = "target", *link = "link";
  mode_t previous_mask = umask(0027);
  Require(AtomicWriteFile(path, WriteOneByte, nullptr) && FileMode(path) == 0640, "new native file honors umask");
  Require(chmod(path, 0664) == 0, "set native target permissions");
  Require(AtomicWriteFile(path, WriteOneByte, nullptr) && FileMode(path) == 0664, "native replacement keeps mode");
  umask(previous_mask);
  Require(symlink(path, link) == 0, "create native destination symlink");
  Require(!AtomicWriteFile(link, WriteOneByte, nullptr) && std::filesystem::is_symlink(link),
          "native replacement refuses a symlink");
  Require(ReadBytes(path) == std::vector<uint8>{'x'} && FileMode(path) == 0664, "native link target unchanged");
  std::puts("PASS native atomic replacement permissions and symlink policy");
}
#endif

// Synthetic route fixtures stub resource decoding and unrelated module/NMI
// dispatch. The recorder, area transfer, map ownership and actor code are live.
static bool simulation_fixture, patterned_overworld, distinguish_worlds;
static bool forest_fixture, record_forest_route;
static constexpr uint8 kNeighbourList[] = {0x08, 0x01, 0x41, 0xff};
static constexpr uint8 kEmptyList[] = {0xff};
static uint8 fixture_tile_attributes[3824] = {};
static uint8 fixture_area_sizes[64], fixture_area_look[128];
static uint32_t fixture_pixels[256 * 224];

static constexpr uint16 kEditedBlock = 252;

static uint16 PatternedBlock(int x, int y, bool dark = false) {
  if (x < 0 || x >= 4096 || y < 0 || y >= 4096) return 0;
  return 1 + ((x / 16) * 7 + (y / 16) * 17 + (dark ? 29 : 0)) % 251;
}

static void FillPatternedMap(uint16 *dst, int area, int width) {
  const int left = (area & 7) * 512, top = ((area & 63) >> 3) * 512;
  for (int y = 0; y < width; y++)
    for (int x = 0; x < width; x++)
      dst[y * 64 + x] = PatternedBlock(left + x * 16, top + y * 16, distinguish_worlds && (area & 64));
}

extern "C" void __real_Module_MainRouting();
extern "C" void __real_Interrupt_NMI(uint16 input);
extern "C" void __real_Overworld_DecompressAndDrawAllQuadrants();
extern "C" void __real_Overworld_DecompressAndDrawOneQuadrant(uint16 *dst, int screen);
extern "C" void __real_InitializeTilesets();
extern "C" void __real_DecodeAnimatedSpriteTile_variable(uint8);
extern "C" void __real_Overworld_LoadOverlays2();
extern "C" void __wrap_DecodeAnimatedSpriteTile_variable(uint8 which) {
  if (!forest_fixture) __real_DecodeAnimatedSpriteTile_variable(which);
}
extern "C" void __wrap_Overworld_LoadOverlays2() {
  if (!forest_fixture) __real_Overworld_LoadOverlays2();
}
extern "C" void __real_Overworld_LoadPalettes(uint8 bg, uint8 spr);
extern "C" void __real_Palette_SpecialOw();
extern "C" void __real_DecompressAnimatedOverworldTiles(uint8 which);
extern "C" void __real_OverworldLoadScreensPaletteSet();
extern "C" void __real_Sprite_OverworldReloadAll_justLoad_Seamless(int area);
extern "C" bool __real_Gfx_SpritesLoaded(int index);
extern "C" bool __real_Gfx_SpriteColoursLoaded(int set, int palette);
extern "C" const uint8 *__real_Sprite_ListOfArea(int area);
extern "C" void __real_Intro_InitializeMemory_darken();
extern "C" void __real_Overworld_LoadAllPalettes();
extern "C" void __real_LoadOverworldSongs();
extern "C" void __wrap_Intro_InitializeMemory_darken() {
  if (!patterned_overworld) return __real_Intro_InitializeMemory_darken();
  // Keep the title handoff, replacing its resource-backed art upload.
  EnableForceBlank();
  EraseTileMaps_normal();
}
extern "C" void __wrap_Overworld_LoadAllPalettes() {
  if (!patterned_overworld) return __real_Overworld_LoadAllPalettes();
}
extern "C" void __wrap_LoadOverworldSongs() {
  if (!patterned_overworld) return __real_LoadOverworldSongs();
}
extern "C" void __wrap_Interrupt_NMI(uint16 input) {
  if (simulation_fixture) NMI_ReadJoypads(input);
  else __real_Interrupt_NMI(input);
}
extern "C" void __wrap_Overworld_DecompressAndDrawOneQuadrant(uint16 *dst, int screen) {
  if (!simulation_fixture) return __real_Overworld_DecompressAndDrawOneQuadrant(dst, screen);
  if (patterned_overworld) return FillPatternedMap(dst, screen, 32);
  for (int y = 0; y < 32; y++) std::fill_n(dst + y * 64, 32, (uint16)(!forest_fixture && screen == 2 ? 0 : 1));
}
extern "C" void __wrap_Overworld_DecompressAndDrawAllQuadrants() {
  if (!simulation_fixture) return __real_Overworld_DecompressAndDrawAllQuadrants();
  if (patterned_overworld) return FillPatternedMap(dung_bg2, overworld_screen_index, 64);
  std::fill_n(dung_bg2, 4096, (uint16)1);
}
extern "C" void __wrap_InitializeTilesets() {
  if (!simulation_fixture) __real_InitializeTilesets();
}
extern "C" void __wrap_Overworld_LoadPalettes(uint8 bg, uint8 spr) {
  if (!simulation_fixture) __real_Overworld_LoadPalettes(bg, spr);
}
extern "C" void __wrap_DecompressAnimatedOverworldTiles(uint8 which) {
  if (!simulation_fixture) __real_DecompressAnimatedOverworldTiles(which);
}
extern "C" void __wrap_OverworldLoadScreensPaletteSet() {
  if (!simulation_fixture) __real_OverworldLoadScreensPaletteSet();
}
extern "C" void __wrap_Palette_SpecialOw() {
  if (!simulation_fixture) __real_Palette_SpecialOw();
}
extern "C" bool __wrap_Gfx_SpritesLoaded(int index) {
  return simulation_fixture || __real_Gfx_SpritesLoaded(index);
}
extern "C" bool __wrap_Gfx_SpriteColoursLoaded(int set, int palette) {
  return simulation_fixture || __real_Gfx_SpriteColoursLoaded(set, palette);
}
extern "C" const uint8 *__wrap_Sprite_ListOfArea(int area) {
  return simulation_fixture ? (area == 3 ? kNeighbourList : kEmptyList) : __real_Sprite_ListOfArea(area);
}
extern "C" void __wrap_Sprite_OverworldReloadAll_justLoad_Seamless(int area) {
  if (!simulation_fixture) return __real_Sprite_OverworldReloadAll_justLoad_Seamless(area);
  const uint8 *dead = Seamless_Loaded(area & 63);
  std::fill_n(overworld_sprite_was_loaded, 512, 0);
  std::fill_n(sprite_where_in_overworld, 4096, 0);
  if (dead) std::memcpy(overworld_sprite_was_loaded, dead, 512);
  sprcoll_x_base = (area & 7) * 512;
  sprcoll_y_base = (area & 63) / 8 * 512;
  sprcoll_x_size = sprcoll_y_size = area == 3 ? 1024 : 512;
  if (area == 2) sprite_where_in_overworld[0x18a] = 0x42;
  if (area == 3) sprite_where_in_overworld[0x81] = 0x42;
  Seamless_MarkAway(area);
  Hd2dFar_EnterArea(area);
}

static bool exercise_items;
extern "C" void __wrap_Module_MainRouting() {
  if (!simulation_fixture) return __real_Module_MainRouting();
  if (exercise_items) Link_HandleYItem();
  if (record_forest_route) {
    if (submodule_index == 0) OverworldHandleTransitions();
    else if (submodule_index == 13) Overworld_StartMosaicTransition();
    return;
  }
  Seamless_BeginStep();
  if (joypad1H_last & 1) link_x_coord += 6;
  if (joypad1H_last & 2) link_x_coord -= 6;
  BG2HOFS_copy2 = link_x_coord - 120;
  BG2VOFS_copy2 = link_y_coord - 100;
  Seamless_EndStep();
  Hd2dFar_WakeUp();
  Seamless_Followers();
  for (int k = 0; k < 16; k++) {
    if (sprite_state[k] == 8) {
      sprite_state[k] = 9;
      sprite_bump_damage[k] = 1;
      sprite_room[k] = overworld_area_index;
      Hd2dFar_Ready(k);
    }
    if (sprite_state[k] == 9) {
      cur_sprite_x = Sprite_GetX(k);
      cur_sprite_y = Sprite_GetY(k);
      PrepOamCoordsRet coords{};
      Sprite_PrepOamCoordOrDoubleRet(k, &coords);
    }
  }
  if (frame_counter % 4 == 1) irq_flag = 0xff;
}

static void InstallSimulationAssets() {
  g_asset_ptrs[70] = reinterpret_cast<const uint8 *>(blocks);
  g_asset_sizes[70] = sizeof(blocks);
  fixture_tile_attributes[1] = 9;
  for (int area = 0; area < 64; area++)
    fixture_area_sizes[area] = Seamless_AreaAt((area & 7) * 512 + 512, (area >> 3) * 512) != area;
  g_asset_ptrs[107] = fixture_area_sizes;
  g_asset_sizes[107] = sizeof(fixture_area_sizes);
  g_asset_ptrs[108] = g_asset_ptrs[109] = fixture_area_look;
  g_asset_ptrs[164] = fixture_tile_attributes;
  g_asset_sizes[164] = sizeof(fixture_tile_attributes);
}

static void InitSimulation(bool seamless) {
  simulation_fixture = true;
  ZeldaInitialize();
  g_seamless_wanted = seamless;
  g_hd2d_prefs.seamless = seamless;
  enhanced_features0 = seamless ? kFeatures0_SeamlessWorld : 0;
  animated_tile_data_src = 0xa680;  // begin at an initialized game state
  main_module_index = 9;
  overworld_screen_index = overworld_area_index = 2;
  link_x_coord = 1510;
  link_y_coord = 128;
  BG2HOFS_copy2 = link_x_coord - 120;
  BG2VOFS_copy2 = link_y_coord - 100;
  g_zenv.ppu->extraLeftRight = 0;
  InstallSimulationAssets();
  Overworld_LoadGFXAndScreenSize();
  Overworld_SetCameraBoundaries(false, 2);
  Sprite_OverworldReloadAll_justLoad_Seamless(2);
  sprite_N_word[0] = 0x18a;
  sprite_state[0] = 9;
  sprite_type[0] = 0x41;
  sprite_bump_damage[0] = 1;
  sprite_room[0] = 2;
  Sprite_SetX(0, 1440);
  Sprite_SetY(0, 128);
  PatchCommand('k');
}

static uint64_t MixBytes(uint64_t hash, const uint8 *bytes, size_t size) {
  for (size_t i = 0; i < size; i++) hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
  return hash;
}

static uint64_t GameplayDigest() {
  ByteArray sidecar{};
  Seamless_SaveGameplay(&sidecar);
  Hd2dFar_SaveGameplay(&sidecar);
  auto hash = MixBytes(UINT64_C(14695981039346656037), g_ram, sizeof(g_ram));
  hash = MixBytes(hash, g_zenv.sram, 8192);
  hash = MixBytes(hash, sidecar.data, sidecar.size);
  ByteArray_Destroy(&sidecar);
  return hash;
}

static void TestBoundaries() {
  InitSimulation(true);
  Seamless_Followers();
  Require(Seamless_Away(3, 0x81), "neighbor wakes before crossing");
  int neighbour = -1;
  for (int k = 0; k < 16; k++)
    if (sprite_state[k] && sprite_N_word[k] == 0xffff) neighbour = k;
  Require(neighbour >= 0, "neighbor holds an active slot");
  const int start_x = Sprite_GetX(neighbour);
  sprite_state[neighbour] = 9;
  sprite_bump_damage[neighbour] = 1;
  link_x_coord = 1600;
  for (int offset = 24; offset <= 168; offset += 24) {
    Sprite_SetX(neighbour, start_x + offset);
    Seamless_Followers();
  }
  SaveLoadSlot(kSaveLoad_Save, 11);
  Seamless_Forget();
  SaveLoadSlot(kSaveLoad_Load, 11);
  Seamless_Followers();
  Require(Sprite_GetX(neighbour) == start_x + 167 && Seamless_IsFollowing(neighbour),
          "loaded pursuer continues returning along its saved trail");
  link_x_coord = 1510;
  Sprite_SetX(neighbour, 1900);
  Require(Hd2dFar_Moves(neighbour), "generic culling leaves migration eviction to the follower step");
  Seamless_Followers();
  Require(!sprite_state[neighbour] && !Seamless_Away(3, 0x81), "out-of-range neighbor is sent home");
  Seamless_Followers();
  for (int k = 0; k < 16; k++)
    if (sprite_state[k] && sprite_N_word[k] == 0xffff) sprite_state[k] = 0;
  Seamless_Followers();
  Require(Seamless_Away(3, 0x81), "defeated neighbor remains absent");
  Sprite_SetX(0, 1281);
  sprite_ai_state[0] = 7;
  dung_bg2[0] = 2;
  Require(Overworld_ReadTileAttribute(1536 >> 3, 144) == 9, "neighbor collision uses neighbor map");
  const auto before = GameplayDigest();
  Overworld_BombTile(1536, 144);
  Require(before == GameplayDigest(), "neighbor tile mutation is refused");
  link_x_coord = 1529;
  Seamless_EndStep();
  Require(overworld_screen_index == 2, "hysteresis keeps the loaded area at the edge");
  link_x_coord = 1534;
  trigger_special_entrance = 1;
  Seamless_EndStep();
  Require(overworld_screen_index == 2, "scripted entrance retains ownership");
  trigger_special_entrance = 0;
  Seamless_EndStep();
  Require(overworld_screen_index == 3 && overworld_area_is_big, "small to large transfer");
  Require(Overworld_ReadTileAttribute(1536 >> 3, 144) == 9, "new owner agrees with prior collision lookup");
  SaveLoadSlot(kSaveLoad_Save, 10);
  Seamless_Forget();
  SaveLoadSlot(kSaveLoad_Load, 10);
  Require(Seamless_Away(3, 0x81), "saved defeated-neighbor mask survives reload");
  link_x_coord = 1523;
  Seamless_EndStep();
  Require(overworld_screen_index == 2 && !overworld_area_is_big && dung_bg2[0] == 2,
          "large to small transfer restores retained tile edits");
  link_x_coord = 1310;
  Hd2dFar_WakeUp();
  int restored = -1;
  for (int k = 0; k < 16; k++)
    if (sprite_state[k] == 8 && sprite_N_word[k] == 0x18a) restored = k;
  Require(restored >= 0, "retained resident wakes at its saved home identity");
  sprite_state[restored] = 9;
  Hd2dFar_Ready(restored);
  Require(Sprite_GetX(restored) == 1281 && sprite_ai_state[restored] == 7,
          "resident position and AI survive a boundary and snapshot round trip");
  enhanced_features0 &= ~kFeatures0_SeamlessWorld;
  link_x_coord = 1538;
  Require(!Seamless_EndStep() && overworld_screen_index == 2, "disabled seamless defers to stock transition");
  std::puts("PASS seamless crossing, ownership, retained map and actor eviction");
}

// Synthetic area 00 and its four neighbours use the real edge tests, map
// lookup, recoil guard, seamless Enter and classic dispatch. Resource-backed
// sprite tiles and fog uploads are outside the fixture.
static void ForestPosition(int x, int y, int dx, int dy) {
  link_x_coord = x;
  link_y_coord = y;
  link_x_coord_prev = x - dx;
  link_y_coord_prev = y - dy;
  current_area_of_player = ((y & 0x1e00) >> 5) | ((x & 0x1e00) >> 8);
}

static void ForestArea(int area, int dir, bool solid, uint32 policy) {
  Seamless_Forget();
  std::memset(g_ram, 0, sizeof(g_ram));
  forest_fixture = true;
  main_module_index = 9;
  animated_tile_data_src = 0xa680;
  sram_progress_indicator = 3;
  nmi_disable_core_updates = 1;
  enhanced_features0 = policy;
  g_seamless_wanted = (policy & kFeatures0_SeamlessWorld) != 0;
  overworld_screen_index = overworld_area_index = area;
  Overworld_LoadGFXAndScreenSize();
  Overworld_SetCameraBoundaries(overworld_area_is_big != 0, area);
  BYTE(overworld_right_bottom_bound_for_scroll) = 0xe4;
  tilemap_location_calc_mask = 0xfff8;
  link_direction = dir;
  link_x_vel = (dir == 1) - (dir == 2);
  link_y_vel = (dir == 4) - (dir == 8);
  std::fill_n(blocks, 4, 0);
  std::fill_n(blocks + 4, 4, 1);
  fixture_tile_attributes[1] = solid;
  g_asset_ptrs[163] = fixture_tile_attributes;
  g_asset_sizes[163] = sizeof(fixture_tile_attributes);
  Seamless_BeginStep();
}

static void TestForest() {
  InitSimulation(true);
  constexpr uint32 seamless = kFeatures0_SeamlessWorld | kFeatures0_ForestFallback;
  for (int dir : {1, 2, 4, 8}) {
    const int dx = (dir == 1) - (dir == 2), dy = (dir == 4) - (dir == 8);
    for (int lane : {240, 752}) {
      const int other = (dy ? 0x10 : 2) + (lane / 512) * (dy ? 1 : 8);
      const int from = dx + dy > 0 ? 0 : other, to = from ? 0 : other;
      const int x = dx ? (dx > 0 ? 1000 : 1029) : lane, y = dy ? (dy > 0 ? 996 : 1027) : lane;
      enum Mode { Classic, Legacy, Solid, Open, Swimming, SpecialHandler, Still, Denied, Interrupted };
      for (Mode m : {Classic, Legacy, Solid, Open, Swimming, SpecialHandler, Still, Denied, Interrupted}) {
        ForestArea(from, dir, m != Open, m == Classic ? 0 : m == Legacy ? kFeatures0_SeamlessWorld : seamless);
        if (m == Swimming) link_is_in_deep_water = 1;
        if (m == SpecialHandler) link_player_handler_state = 1;
        if (m == Still) link_x_vel = link_y_vel = 0;
        if (m == Denied) link_incapacitated_timer = 1;
        if (m == Interrupted) trigger_special_entrance = 1;
        int step = -1;
        for (; step <= 32; ++step) {
          ForestPosition(x + step * dx, y + step * dy, dx, dy);
          if (dx) TileDetect_Movement_X(DirToEnum(dir));
          else TileDetect_Movement_Y(DirToEnum(dir));
          if (R14 & 7) {
            Require(m == Legacy && (R14 & 7) == 7 && step > 0, "only legacy solid controls stop on collision");
            break;
          }
          OverworldHandleTransitions();
          if (step < 0) {
            Require(overworld_screen_index == from && !submodule_index, "no early forest transition");
          } else if (m == Open) {
            Require(!submodule_index, "open border does not transfer to classic scroll");
            if (overworld_screen_index == to) break;
          } else if (m == Classic || m == Solid) {
            Require(submodule_index == 13 && overworld_screen_index == to && overworld_screen_trans_dir_bits == dir,
                    "forest mosaic dispatched exactly at threshold");
            break;
          } else {
            Require(!submodule_index && overworld_screen_index == from, "guarded forest approach retains source");
            if (m == Denied)
              Require(link_recoilmode_timer == 3 && link_x_coord == x - dx && link_y_coord == y - dy,
                      "classic recoil guard runs and restores player coordinates");
            if (m != Legacy) break;
          }
        }
        Require(step <= 32, "forest route reaches dispatch, guard or collision");
        if (m == Open) Require(step > 0 && Seamless_Loaded(from), "open crossing keeps previous area");
      }
      std::printf("PASS forest %02x -> %02x classic + fallback at threshold, legacy collision, seamless open, guards\n", from, to);
    }
  }

  // A real neighbour is following us when we reach a solid approach. A
  // denied or interrupted attempt must not reset the world or abandon it.
  ForestArea(2, 1, true, seamless);
  ForestPosition(1512, 128, 1, 0);
  Seamless_Followers();
  int slot = -1;
  for (int k = 0; k < 16; ++k) if (Seamless_IsFollowing(k)) slot = k;
  Require(slot >= 0 && Seamless_Away(3, 0x81), "a visitor exists before the attempted exit");
  const int world_right = ow_scroll_vars0.xend;
  link_incapacitated_timer = 1;
  OverworldHandleTransitions();
  Require(link_recoilmode_timer == 3 && !submodule_index && ow_scroll_vars0.xend == world_right &&
          Seamless_IsFollowing(slot) && Seamless_Away(3, 0x81), "denial keeps world bounds and follower ownership");
  link_incapacitated_timer = 0;
  ForestPosition(1512, 128, 1, 0);
  trigger_special_entrance = 1;
  OverworldHandleTransitions();
  Require(Seamless_IsFollowing(slot) && !submodule_index, "interruption keeps the visiting actor");
  trigger_special_entrance = 0;
  SaveLoadSlot(kSaveLoad_Save, 21);
  for (int i = 0; i < 2; ++i) {
    if (i) SaveLoadSlot(kSaveLoad_Load, 21);
    Require(Seamless_IsFollowing(slot), "snapshot retains original follower");
    OverworldHandleTransitions();
    Require(submodule_index == 1 && overworld_screen_index == 3 && ow_scroll_vars0.xend != world_right &&
            !sprite_state[slot] && !Seamless_IsFollowing(slot) && !Seamless_Away(3, 0x81),
            "permitted exit settles once and releases visitor without a defeat");
  }
  std::puts("PASS denied, interrupted and accepted exit with active follower and restored ownership");

  for (int y : {240, 1007, 1008, 1011, 1012}) {
    ForestArea(0, 0, false, seamless);
    ForestPosition(240, y, 0, 0);
    blocks[0] = 0x105;
    OverworldHandleTransitions();
    Require(y + 16 < 1024 ? submodule_index == 23 && main_module_index == 11 && dungeon_room_index == 0x180
                          : !submodule_index && main_module_index == 9, "special grove switch uses the accepted feet anchor");
  }
  ForestArea(0, 0, false, seamless);
  main_module_index = 11;
  overworld_screen_index = 0x80;
  ForestPosition(240, 240, 0, 0);
  ScrollAndCheckForSOWExit();
  Require(!submodule_index, "ordinary tile cannot start the return");
  blocks[0] = 0x17c;
  ScrollAndCheckForSOWExit();
  Require(submodule_index == 36 && link_direction == 4, "special area return selects its own transition");
  std::puts("PASS special area entry, last row anchor and special return");

  ForestArea(0, 4, true, seamless);
  ForestPosition(240, 996, 0, 1);
  Hd2d_SetEnabled(true, true);
  Ppu *ppu = g_zenv.ppu;
  ppu->mode = 1;
  ppu->forcedBlank = false;
  ppu->screenEnabled[0] = 2;
  ppu->bgLayer[1].tileAdr = 0xf000;
  ppu->vram[0x7000] = 0x1234;
  ppu->vram[0] = 0x5678;
  for (int i = 0; i < 128; ++i) oam_buf[i].y = 0xf0;
  Require(__real_Hd2dScene_Capture()->valid, "capture outgoing tile bank");
  OverworldHandleTransitions();
  ppu->vram[0x7000] = ppu->vram[0] = 0;
  const auto before = GameplayDigest();
  const Hd2dScene *picture = __real_Hd2dScene_Capture();
  Require(picture->crossing && picture->vram[0x7000] == 0x1234 && picture->vram[0] == 0x5678 &&
          !ppu->vram[0x7000] && !ppu->vram[0] && before == GameplayDigest(),
          "crossing presents wrapped outgoing tiles without changing simulation or live VRAM");
  SaveLoadSlot(kSaveLoad_Save, 24);
  SaveLoadSlot(kSaveLoad_Load, 24);
  Require(!__real_Hd2dScene_Capture()->crossing, "loading a snapshot discards old crossing artwork");
  std::puts("PASS wrapped crossing capture and interrupted snapshot artwork");
}

// Exercise the real tile and sprite consumers, including both kinds of tree drops.
static void CheckSeasonalDrops(bool winter) {
  TileDetect_ResetState();
  TileDetect_ExecuteInner(9, 0, 7, false);
  bool ice = tiledetect_icy_floor == 0x70 && !tiledetect_shallow_water;
  bool water = tiledetect_shallow_water == 7 && !tiledetect_icy_floor;
  auto spawns = [](void (*release)(int), uint8 type) {
    std::fill_n(sprite_state, 16, 0);
    sprite_ai_state[0] = sprite_E[0] = 0;
    release(0);
    int count = 0;
    for (int i = 0; i < 16; ++i)
      if (sprite_state[i] && sprite_type[i] == type) ++count;
    return count;
  };
  int apples = spawns(Sprite_AC_Apple, 0xac), bees = spawns(Bee_DormantHive, 0x79);
  std::printf("water=%d ice=%d bare=%d apples=%d bees=%d\n", water, ice, Hd2d_TreesBare(), apples, bees);
  Require((winter ? ice : water) && Hd2d_TreesBare() == winter, "view gates winter water and trees");
  Require(winter ? !apples && !bees : apples >= 3 && bees == 12, "view gates apple and bee release");
}

static void BeginViewCrossing(bool seamless) {
  ForestArea(0, 4, true, seamless ? kFeatures0_SeamlessWorld : 0);
  ForestPosition(240, 996, 0, 1);
  record_forest_route = true;
  g_ram[kRam_BugsFixed] = kBugFix_Latest;
  PatchCommand('k');
}

static void TestViewPolicy(const RendererFuncs *draw) {
  InitSimulation(false);
  if (draw) SetOverworld(2, false);
#ifdef POCKET_MEASURE
  Qual_Start();
  Qual_Enable(draw != nullptr);
#endif
  for (bool seamless : {false, true}) for (const char *season : {"4", "2", "0"}) for (bool hd : {false, true}) {
    const bool winter = hd && *season == '4';
    setenv("SEASON", season, 1);
    Hd2d_SetEnabled(hd, true);
    BeginViewCrossing(seamless);
    uint64_t trace[34];
    int steps = 0;
    do {
#ifdef POCKET_MEASURE
      if (draw) Qual_BeginStep(Qual_Classify(main_module_index, submodule_index));
#endif
      Require(!ZeldaRunFrame(0), "live view policy");
      trace[steps] = GameplayDigest();
      std::printf("TRACE %d %s %d %d %016llx\n", seamless, season, hd, steps, (unsigned long long)trace[steps]);
#ifdef POCKET_MEASURE
      if (draw) Qual_EndSimulation(Qual_Classify(main_module_index, submodule_index));
#endif
      if (draw && steps % 5 == 0) {
#ifdef POCKET_MEASURE
        Qual_BeginRender();
#endif
        DrawColorFrame(*draw, false, false);
        Require(GameplayDigest() == trace[steps] && Hd2d_IsOn(0) == hd, "draw preserves seasonal step");
      }
#ifdef POCKET_MEASURE
      if (draw) Qual_EndStep();
#endif
      ++steps;
    } while (submodule_index == 13 && steps < 34);
    Require(SaveLoadSlot(kSaveLoad_Save, 25), "record view policy");
    std::printf("seamless=%d season=%s hd=%d mosaic=%d ", seamless, season, hd, steps - 1);
    CheckSeasonalDrops(winter);
    Require(submodule_index == 14 && steps - 1 == (hd ? 3 : 33), "view gates mosaic duration independently of season");
    if (!hd && !seamless) {
      auto data = ReadBytes("saves/save25.sav");
      Require(data.size() >= 32 && ReadLe32(&data[8]) == 0, "legacy control has no input or feature patches");
    }
    Hd2d_SetEnabled(!hd, true);
    setenv("SEASON", winter ? "2" : "4", 1);
    Require(SaveLoadSlot(kSaveLoad_Replay, 25), "load policy under opposite preferences");
    for (int i = 0; i < steps; ++i) {
      Require(ZeldaRunFrame(0) && GameplayDigest() == trace[i], "replay follows recorded view policy");
      if (i == 1) {
        Require(SaveLoadSlot(kSaveLoad_Save, 26), "snapshot mid-fade");
        enhanced_features0 ^= kFeatures0_Winter | kFeatures0_FastCrossing;
        Require(SaveLoadSlot(kSaveLoad_Load, 26) && GameplayDigest() == trace[i] &&
                Hd2d_TreesBare() == winter && Hd2d_NoFade() == hd, "restore recorded decisions mid-fade");
      }
    }
  }
#ifdef POCKET_MEASURE
  Qual_Enable(false);
#endif
  BeginViewCrossing(true);
  setenv("SEASON", "4", 1);
  Hd2d_SetEnabled(true, true);
  Require(!ZeldaRunFrame(0) && Hd2d_TreesBare(), "live winter before view toggle");
  Hd2d_Switch(0);
  Require(!ZeldaRunFrame(0) && !Hd2d_TreesBare() && !Hd2d_NoFade(), "turn off before next live step");
  Hd2d_Switch(0);
  Require(!ZeldaRunFrame(0) && Hd2d_TreesBare() && Hd2d_NoFade(), "turn back on without a draw");
  std::puts("PASS view policy, tree drops, water, mosaic, live toggles, replay with and without patches and restore");
}

static void CheckFallbackPolicy() {
  // The injected upload failure has already switched the session to 2D.
  simulation_fixture = true;
  InstallSimulationAssets();
  BeginViewCrossing(true);
  setenv("SEASON", "4", 1);
  Require(!ZeldaRunFrame(0) && !ZeldaRunFrame(0) && submodule_index == 13 &&
          !Hd2d_TreesBare() && !Hd2d_NoFade(), "automatic fallback clears live winter and fast crossing");
  std::puts("PASS 2D fallback on next live steps");
}

static void TestSeasonReplay() {
  InitSimulation(true);
  ForestArea(0, 4, true, kFeatures0_SeamlessWorld);
  ForestPosition(240, 996, 0, 1);
  PatchCommand('k');
  record_forest_route = true;
  setenv("SEASON", "4", 1);
  uint64_t trace[4];
  for (int replay = 0; replay < 2; ++replay) {
    if (replay) {
      setenv("SEASON", "2", 1);
      SaveLoadSlot(kSaveLoad_Replay, 22);
    }
    for (int i = 0; i < 4; ++i) {
      Require(ZeldaRunFrame(0) == bool(replay), "record or replay forest step");
      Require(overworld_screen_index == 0x10 && submodule_index == (i == 3 ? 14 : 13),
              "recorded fallback and accelerated mosaic advance on simulation steps without rendering");
      Require(Hd2d_TreesBare() && Hd2d_Frozen(9) == 15 && Hd2d_Frozen(8) == 8, "recorded season affects shallow water only");
      if (!replay) trace[i] = GameplayDigest();
      else Require(GameplayDigest() == trace[i], "season and transition replay despite changed live preference");
      if (i == 1) {
        SaveLoadSlot(kSaveLoad_Save, 23);
        Seamless_Forget();
        submodule_index = 0;
        SaveLoadSlot(kSaveLoad_Load, 23);
        Require(GameplayDigest() == trace[i] && Hd2d_NoFade(), "snapshot resumes mid-mosaic with recorded policy");
      }
    }
    if (!replay) SaveLoadSlot(kSaveLoad_Save, 22);
  }
  TileDetect_ResetState();
  TileDetect_ExecuteInner(9, 0, 7, false);
  Require(tiledetect_icy_floor == 0x70 && !tiledetect_shallow_water, "winter ice mask");
  link_is_in_deep_water = 1;
  TileDetect_ResetState();
  TileDetect_ExecuteInner(9, 0, 7, false);
  Require(tiledetect_shallow_water == 7 && !tiledetect_icy_floor, "swimmer climbs onto the ice first");
  std::puts("PASS forest fallback, winter and accelerated mosaic under replay, changed season, snapshot and restore");
}

static void TestReplayPreference(bool initial) {
  InitSimulation(initial);
  constexpr int kSteps = 8, kChange = 3;
  const auto enabled = [] { return (enhanced_features0 & kFeatures0_SeamlessWorld) != 0; };
  for (int step = 0; step < kSteps; step++) {
    if (step == kChange) {
      g_seamless_wanted = !initial;
      g_hd2d_prefs.seamless = !initial;
    }
    Require(!ZeldaRunFrame(0) && enabled() == (step < kChange ? initial : !initial),
            "live setting changes on the recorded step");
  }
  SaveLoadSlot(kSaveLoad_Save, 15);
  SaveLoadSlot(kSaveLoad_Replay, 15);
  Require(g_hd2d_prefs.seamless == !initial, "replay base does not change saved preference");
  // Give the persistent default a different value from the final recorded policy.
  g_hd2d_prefs.seamless = initial;
  for (int step = 0; step < kSteps; step++) {
    const bool expected = step < kChange ? initial : !initial;
    Require(ZeldaRunFrame(0) && enabled() == expected, "replay reproduces the recorded toggle");
    if (step == kChange + 1) {
      SaveLoadSlot(kSaveLoad_Save, 16);
      const auto before = GameplayDigest();
      g_seamless_wanted = initial;
      SaveLoadSlot(kSaveLoad_Load, 16);
      Require(GameplayDigest() == before && g_seamless_wanted == expected &&
              g_hd2d_prefs.seamless == initial, "mid-replay load restores only session policy");
    }
  }
  for (int step = 0; step < 3; step++)
    Require(!ZeldaRunFrame(0) && enabled() == !initial && g_seamless_wanted == !initial,
            "live simulation keeps the last replayed setting");
  Require(g_hd2d_prefs.seamless == initial, "natural handoff leaves the persistent default alone");

  SaveLoadSlot(kSaveLoad_Replay, 15);
  for (int step = 0; step <= kChange; step++)
    Require(ZeldaRunFrame(0), "resume at the same recorded transition");
  PatchCommand('l');
  Require(!ZeldaRunFrame(0) && enabled() == !initial && g_hd2d_prefs.seamless == initial,
          "explicit stop also keeps the current recorded policy");

  g_seamless_wanted = initial;
  SaveLoadSlot(kSaveLoad_Load, 15);
  Require(g_seamless_wanted == !initial && g_hd2d_prefs.seamless == initial &&
          !ZeldaRunFrame(0) && enabled() == !initial, "ordinary v2 load restores only session policy");
  std::printf("PASS replay preference %s -> %s, mid-replay load, completion, explicit stop and ordinary load\n",
              initial ? "on" : "off", initial ? "off" : "on");
}

static void TestFollowerMenus(bool defeat) {
  InitSimulation(true);
  Seamless_Followers();
  int slot = -1;
  for (int k = 0; k < 16; k++)
    if (sprite_state[k] && sprite_N_word[k] == 0xffff) slot = k;
  Require(slot >= 0, "neighbor follower is registered");
  sprite_state[slot] = 9;
  sprite_bump_damage[slot] = 1;
  const auto prep = [&] {
    cur_sprite_x = Sprite_GetX(slot);
    cur_sprite_y = Sprite_GetY(slot);
    PrepOamCoordsRet coords{};
    return Sprite_PrepOamCoordOrDoubleRet(slot, &coords);
  };
  for (const int distance : {180, 188, 193}) {
    Sprite_SetX(slot, link_x_coord + 8 + distance);
    Sprite_SetY(slot, Seamless_PlayerFeetY());
    Require(Hd2dFar_InRetentionRange(slot) == (distance <= 192), "logical retention control");
    // The stock right-edge threshold is 304 pixels from the camera.
    BG2HOFS_copy2 = link_x_coord + 8 - 120;
    BG2VOFS_copy2 = link_y_coord - 100;
    Require((Sprite_GetX(slot) - BG2HOFS_copy2 >= 304) == (distance >= 184),
            "fixture brackets the inherited culling threshold");
    main_module_index = 14;
    saved_module_for_menu = 9;
    submodule_index = 1;
    Require(!prep() && Seamless_IsFollowing(slot), "HUD menu keeps the existing follower identity");
    submodule_index = 2;
    Require(!prep() && Seamless_IsFollowing(slot), "message keeps the existing follower identity");
    if (distance <= 192) {
      main_module_index = 9;
      submodule_index = 0;
      Seamless_Followers();
      Require(Seamless_IsFollowing(slot), "normal step still tracks the same follower");
    }
  }

  // Save while the menu is open, with the follower just outside logical range.
  SaveLoadSlot(kSaveLoad_Save, 17);
  Seamless_Forget();
  SaveLoadSlot(kSaveLoad_Load, 17);
  Require(main_module_index == 14 && Seamless_IsFollowing(slot) && !prep(),
          "restored menu retains the same pursuing actor");
  main_module_index = 9;
  submodule_index = 0;
  if (defeat) {
    Sprite_SetX(slot, link_x_coord + 8 + 188);
    sprite_state[slot] = 6;  // Engine death animation still holds the follower's slot.
    Seamless_Followers();
    sprite_state[slot] = 0;  // Ordinary completion of that animation.
  }
  // Stay in the loaded small area but step far enough from the other
  // area's spawn that automatic reactivation cannot mask the result.
  link_x_coord = 1310;
  for (int step = 0; step < 3; step++) Seamless_Followers();
  Require(!Seamless_IsFollowing(slot) && Seamless_Away(3, 0x81) == defeat,
          "only defeat leaves the home marked absent");
  SaveLoadSlot(kSaveLoad_Save, 18);
  Seamless_Forget();
  SaveLoadSlot(kSaveLoad_Load, 18);
  Seamless_Followers();
  Require(Seamless_Away(3, 0x81) == defeat, "snapshot preserves eviction or defeat classification");
  std::printf("PASS follower HUD and message at 180/188/193 px, snapshot and %s\n",
              defeat ? "genuine defeat" : "ordinary eviction");
}

static void WriteTileRouteNmi() {
  BG2HOFS_copy = BG2HOFS_copy2;
  BG2VOFS_copy = BG2VOFS_copy2;
  nmi_disable_core_updates = 1;  // No resource-backed player graphics in this fixture.
  NMI_DoUpdates();
  zelda_ppu_write(BG2HOFS, BG2HOFS_copy);
  zelda_ppu_write(BG2HOFS, BG2HOFS_copy >> 8);
  zelda_ppu_write(BG2VOFS, BG2VOFS_copy);
  zelda_ppu_write(BG2VOFS, BG2VOFS_copy >> 8);
}

static void InitTileRoute(bool seamless, int area, int x, int y) {
  InitSimulation(seamless);
  patterned_overworld = true;
  for (int i = 0; i < 4 * (kEditedBlock + 1); i++) blocks[i] = i;
  std::fill_n(fixture_tile_attributes, kEditedBlock + 1, 9);
  fixture_tile_attributes[kEditedBlock] = 0x48;
  overworld_screen_index = overworld_area_index = area;
  Overworld_LoadGFXAndScreenSize();
  Overworld_SetCameraBoundaries(overworld_area_is_big != 0, area);
  FillPatternedMap(dung_bg2, area, overworld_area_is_big ? 64 : 32);
  BG2HOFS_copy2 = x;
  BG2VOFS_copy2 = y;
  link_x_coord = x + 112;
  link_y_coord = y + 88;
  camera_x_coord_scroll_hi = x + 119;
  camera_x_coord_scroll_low = x + 121;
  camera_y_coord_scroll_hi = y + 99;
  camera_y_coord_scroll_low = y + 101;
  const int local_x = x - (area & 7) * 512;
  const int local_y = y - (area >> 3) * 512;
  map16_load_src_off = (local_y / 16) * 128 + (local_x / 16) * 2;
  map16_load_var2 = ((map16_load_src_off - 0x400) & 0xf80) >> 7;
  map16_load_dst_off = ((map16_load_src_off - 0x10) & 0x3e) >> 1;
  overworld_unk1_neg = local_y & 15;
  overworld_unk1 = -(local_y & 15);
  overworld_unk3_neg = local_x & 15;
  overworld_unk3 = -(local_x & 15);
  zelda_ppu_write(BGMODE, 9);
  zelda_ppu_write(BG2SC, 3);
  zelda_ppu_write(TM, 2);
  zelda_ppu_write(INIDISP, 15);
  Overworld_LoadAmbientOverlayFalse();
  submodule_index = 0;
  WriteTileRouteNmi();
}

static void StepTileRoute(int dx, int dy) {
  Seamless_BeginStep();
  link_x_vel = dx;
  link_y_vel = dy;
  link_x_coord += dx;
  link_y_coord += dy;
  current_area_of_player = ((link_y_coord & 0x1e00) >> 5) | ((link_x_coord & 0x1e00) >> 8);
  Overworld_OperateCameraScroll();
  Seamless_FollowLink();
  OverworldHandleTransitions();
  WriteTileRouteNmi();
}

static bool check_tilemap;
static int tile_mismatches, edge_mismatches;
static int edited_x = -16, edited_y = -16;
static int tile_frames, tile_total;
extern "C" void __real_PpuBeginDrawing(Ppu *ppu, uint8 *pixels, size_t pitch, uint32 flags);
extern "C" void __wrap_PpuBeginDrawing(Ppu *ppu, uint8 *pixels, size_t pitch, uint32 flags) {
  if (check_tilemap) {
    const BgLayer &bg = ppu->bgLayer[1];
    const int left = BG2HOFS_copy, top = BG2VOFS_copy;
    Require(bg.tilemapWider && bg.tilemapHigher && ppu->mode == 1 &&
            bg.hScroll == (left & 0x3ff) && bg.vScroll == (top & 0x3ff),
            "fixture observes the scroll and tilemap of the presented PPU");
    const auto mismatch = [&](int x, int y) {
      const int mx = x & 0x1ff, my = y & 0x1ff;
      const int page = mx / 256 + 2 * (my / 256);
      const int word = bg.tilemapAdr + page * 1024 + ((my / 8) % 32) * 32 + (mx / 8) % 32;
      const auto block = (x & ~15) == edited_x && (y & ~15) == edited_y ? kEditedBlock : PatternedBlock(x, y);
      const int quad = ((y & 8) >> 2) + ((x & 8) >> 3);
      return ppu->vram[word & 0x7fff] != block * 4 + quad;
    };
    tile_mismatches = edge_mismatches = 0;
    for (int y = 0; y < 224; y += 8)
      for (int x = 0; x < 256; x += 8)
        tile_mismatches += mismatch(left + x, top + y);
    // For unaligned scroll, include the right/bottom partial tiles. Also
    // check the extra widescreen columns and 240-line presentation.
    const int first_x = (left - ppu->extraLeftCur) & ~7;
    const int last_x = left + 255 + ppu->extraRightCur;
    const int last_y = top + ((flags & kPpuRenderFlags_Height240) ? 240 : 224);
    for (int y = top & ~7; y <= last_y; y += 8)
      for (int x = first_x; x <= last_x; x += 8)
        if (x < (left & ~7) || x >= (left & ~7) + 256 || y >= (top & ~7) + 224)
          edge_mismatches += mismatch(x, y);
    ++tile_frames;
    tile_total += tile_mismatches + edge_mismatches;
  }
  __real_PpuBeginDrawing(ppu, pixels, pitch, flags);
}

static void DrawTileRoute(const RendererFuncs *funcs = nullptr, uint32 flags = 0,
                          bool ordinary_view = true) {
  static uint32 frame[kPpuXPixels * 240];
  uint8 *pixels = reinterpret_cast<uint8 *>(frame);
  const int width = 256 + 2 * g_zenv.ppu->extraLeftRight;
  int pitch = width * 4;
  const auto before = GameplayDigest();
  const Ppu live_ppu = *g_zenv.ppu;
  if (funcs) funcs->BeginDraw(width, flags & kPpuRenderFlags_Height240 ? 240 : 224, &pixels, &pitch);
  Require(pixels != nullptr, "allocate tilemap framebuffer");
  check_tilemap = ordinary_view;
  ZeldaDrawPpuFrame(pixels, pitch, flags);
  check_tilemap = false;
  if (funcs) {
    funcs->EndDraw();
    Require(glGetError() == GL_NO_ERROR, "tilemap presentation restores valid GL state");
  }
  Require(before == GameplayDigest() && std::memcmp(&live_ppu, g_zenv.ppu, sizeof(Ppu)) == 0,
          "tilemap presentation leaves full gameplay RAM, SRAM, actors and live PPU intact");
}

static void TestTileRoute(const char *route) {
  const auto is = [route](const char *what) { return std::strcmp(route, what) == 0; };
  const bool stock = is("stock");
  if (is("large")) Require(g_hd2d_prefs.seamless, "default settings enable seamless");
  if (is("horizontal")) InitTileRoute(true, 2, 1320, 96);
  else if (is("vertical")) InitTileRoute(true, 3, 1696, 760);
  else InitTileRoute(!stock, 3, 1696, 192);

  if (is("horizontal") || is("vertical")) {
    const bool vertical = is("vertical");
    const int origin = vertical ? 3 : 2, other = vertical ? 19 : 3;
    const int steps = vertical ? 110 : 76;
    DrawTileRoute();
    for (int pass = 0; pass < 4; pass++) {
      const int velocity = pass & 1 ? -2 : 2;
      for (int step = 1; step <= steps; step++) {
        StepTileRoute(vertical ? 0 : velocity, vertical ? velocity : 0);
        if (step % 8 == 0) DrawTileRoute();
      }
      const int owner = pass & 1 ? origin : other;
      Require(overworld_screen_index == owner && (overworld_area_is_big != 0) == (owner == 3),
              "repeated crossings use the expected small and large owners");
      if (pass == 0) {
        edited_x = (BG2HOFS_copy + 128) & ~15;
        edited_y = (BG2VOFS_copy + 112) & ~15;
        Require(Seamless_AreaAt(edited_x, edited_y) == owner, "tile edit belongs to loaded area");
        const int x = edited_x - (owner & 7) * 512;
        const int y = edited_y - (owner >> 3) * 512;
        Overworld_DrawMap16_Persist(y / 16 * 128 + x / 16 * 2, kEditedBlock);
        nmi_load_bg_from_vram = 1;
        WriteTileRouteNmi();
        Require(Overworld_ReadTileAttribute(edited_x / 8, edited_y) == 0x48,
                "authoritative collision sees the same mutated tile");
      }
      DrawTileRoute();
    }
  } else if (is("switch") || is("fallback")) {
    Require(SDL_Init(SDL_INIT_VIDEO) == 0, SDL_GetError());
    RendererFuncs funcs{};
    OpenGLRenderer_Create(&funcs, false);
    auto *window = SDL_CreateWindow("Seamless tilemap fixture", 0, 0, 480, 240,
                                    SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    Require(window && funcs.Initialize(window), "initialize local software GL");
    SetOverworld(3, true);
    Hd2d_SetEnabled(true, true);
    if (is("switch")) {
      DrawTileRoute(&funcs);
      Require(Hd2d_IsOn(0), "HD-2D presentation initializes");
    }
    for (int step = 0; step < 200; step++) StepTileRoute(2, step < 50 ? 2 : 0);
    g_zenv.ppu->extraLeftRight = kPpuExtraLeftRight;
    if (is("switch")) Hd2d_SetEnabled(false, true);
    else {
      native_compile = glCompileShader;
      glCompileShader = FailShaderCompile;
    }
    DrawTileRoute(&funcs, kPpuRenderFlags_NewRenderer | kPpuRenderFlags_Height240);
    if (is("fallback")) glCompileShader = native_compile;
    DrawTileRoute(&funcs, kPpuRenderFlags_NewRenderer | kPpuRenderFlags_Height240);
    Require(!Hd2d_IsOn(0) && Seamless_On(), "display uses original 2D with seamless gameplay still active");
    funcs.Destroy();
    SDL_DestroyWindow(window);
    SDL_Quit();
  } else {
    Require(stock || is("large"), "select the tile route");
    Hd2d_SetEnabled(false, true);
    for (int step = 0; step <= 200; step++) {
      if (step) StepTileRoute(2, step <= 50 ? 2 : 0);
      if (step % 5 == 0) DrawTileRoute();
      if (step == 0 || step == 50 || step == 100 || step == 200)
        std::printf("TILES %s step %d: %d/896 mismatches, %d at margins\n",
                    route, step, tile_mismatches, edge_mismatches);
    }
    Require(BG2HOFS_copy > 1996 && BG2VOFS_copy > 256, "200-step route advances both camera axes");
    Require(overworld_screen_index == 3 && Seamless_On() == !stock,
            "large-area route stays in the loaded area with the chosen gameplay policy");
  }
  std::printf("TILES %s: %d frames, %d total mismatches\n", route, tile_frames, tile_total);
  Require(tile_total == 0, "no unexpected visible BG2 tile mismatches");
  std::printf("PASS visible BG2 tilemap %s\n", route);
}

static unsigned SimulationInput(int step) {
  if (step < 10 || (step >= 20 && step < 33) || (step >= 57 && step < 68)) return 0x80;
  if (step < 20 || step < 52) return 0x40;
  return 0;
}

static void TestSimulation(const char *condition, bool seamless) {
  InitSimulation(seamless);
  constexpr int kSteps = 72;
  auto is = [condition](const char *mode) { return std::strcmp(condition, mode) == 0; };
  const bool draw = is("flat") || is("narrow") || is("wide") || is("skip");
#ifdef POCKET_MEASURE
  const bool observe = std::getenv("HYRULE_TEST_MEASURE") != nullptr;
  constexpr int kSampleSteps = 18;
  unsigned expected_presentations = 0;
  Qual_Start();
  Qual_Enable(observe);
#endif
  if (draw) Require(SDL_Init(SDL_INIT_VIDEO) == 0, SDL_GetError());
  RendererFuncs funcs{};
  SDL_Window *window = nullptr;
  if (draw) {
    OpenGLRenderer_Create(&funcs, false);
    window = SDL_CreateWindow("Simulation fixture", 0, 0, is("wide") ? 480 : 220, 220,
                              SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    Require(window && funcs.Initialize(window), "initialize software GL for determinism trace");
    SetOverworld(2, false);
    Hd2d_SetEnabled(!is("flat"), true);
    g_hd2d_prefs.angle = is("wide") ? 13 : -9;
  }
  if (is("replay")) {
    for (int i = 0; i < kSteps; i++) ZeldaRunFrame(SimulationInput(i));
    SaveLoadSlot(kSaveLoad_Save, 11);
    g_seamless_wanted = !seamless;
    SaveLoadSlot(kSaveLoad_Replay, 11);
  }
  for (int i = 0; i < kSteps; i++) {
#ifdef POCKET_MEASURE
    if (observe) Qual_BeginStep(kQualPlay);
#endif
    const bool replay = ZeldaRunFrame(is("replay") ? 0 : SimulationInput(i));
#ifdef POCKET_MEASURE
    if (observe) Qual_EndSimulation(kQualPlay);
#endif
    Require(replay == is("replay"), "replay consumes the recorded logical inputs");
    const uint64_t before = GameplayDigest();
    if (draw && (!is("skip") || i % 5 == 0)) {
#ifdef POCKET_MEASURE
      if (observe) {
        ++expected_presentations;  // Pacing records one presentation per drawn step, even in wide mode.
        Qual_BeginRender();
      }
#endif
      ZeldaDrawPpuFrame(reinterpret_cast<uint8 *>(fixture_pixels), 256 * 4, 0);
      DrawColorFrame(funcs, false, false);
      if (is("wide") && i % 4 == 0) DrawColorFrame(funcs, false, false);
      Require(before == GameplayDigest(), "draw leaves full gameplay RAM, SRAM and actor sidecar intact");
    }
#ifdef POCKET_MEASURE
    if (observe) {
      Qual_EndStep();
      if ((i + 1) % kSampleSteps == 0) {
        char sample[kQualJsonSize];
        Require(Qual_Poll(sample, sizeof(sample), true) && std::strstr(sample, "\"windows\":[{") &&
                std::strstr(sample, "\"live\":null"), "collect measured trace windows");
        // A five-second boundary can leave a final window containing only skipped draws.
        // Check the entire 18-step sample, including any windows sealed before this poll.
        unsigned steps = 0, presented = 0;
        for (const char *p = sample; (p = std::strstr(p, "\"steps\":")); ++p) {
          unsigned n, swaps;
          Require(std::sscanf(p, "\"steps\":%u,\"presented\":%u", &n, &swaps) == 2 && swaps <= n,
                  "valid measured window counts");
          steps += n;
          presented += swaps;
        }
        Require(steps == kSampleSteps && presented == expected_presentations && (!draw || presented),
                "collect actual swaps in measured traces");
        expected_presentations = 0;
      }
    }
#endif
    if (is("snapshot") && (i == 5 || i == 17)) {
      SaveLoadSlot(kSaveLoad_Save, 12);
      Seamless_Forget();
      link_x_coord = 0;
      SaveLoadSlot(kSaveLoad_Load, 12);
      Require(before == GameplayDigest(), "v2 save/load restores full logical state");
      if (i == 5) {
        auto bytes = ReadBytes("saves/save12.sav");
        const size_t prefix = 32 + ReadLe32(&bytes[8]) +
            ReadLe32(&bytes[24]) * (1 + (bytes[20] & 1));
        const size_t current_sidecar = prefix + 8 + ReadLe32(bytes.data() + prefix);
        Require(bytes[0] == 2 && current_sidecar < bytes.size(), "v2 sidecar exists");
        bytes[current_sidecar] = 2;  // invalid gameplay preference field
        WriteBytes("saves/save14.sav", bytes);
        SaveLoadSlot(kSaveLoad_Load, 14);
        Require(before == GameplayDigest(), "invalid v2 sidecar cannot publish state");
      }
    }
    if (is("replay") && i == 31) {
      SaveLoadSlot(kSaveLoad_Save, 13);
      Seamless_Forget();
      SaveLoadSlot(kSaveLoad_Load, 13);
      Require(before == GameplayDigest(), "mid-replay v2 restores the current logical state");
    }
    std::printf("TRACE %02d %016llx\n", i, (unsigned long long)GameplayDigest());
  }
  if (draw) {
    funcs.Destroy();
    SDL_DestroyWindow(window);
    SDL_Quit();
  }
#ifdef POCKET_MEASURE
  if (observe) {
    Qual_Enable(false);
    std::puts("PASS measured simulation trace");
  }
#endif
  std::puts("PASS deterministic simulation trace");
}


struct TransitionTiles {
  bool read = false;
  bool dark = false;
  bool require_native = false;
  bool seen[4096]{};
  int checked = 0, bad = 0, clipped_pixels = 0, visible_pixels = 0;
  int first_scroll = -1;
  bool warped = false;
};
static TransitionTiles transition_tiles;
static const Ppu *transition_live_ppu;

extern "C" void __real_ppu_runLine(Ppu *ppu, int line);
extern "C" void __wrap_ppu_runLine(Ppu *ppu, int line) {
  auto &t = transition_tiles;
  if (t.require_native) {
    Require(std::memcmp(ppu->vram, transition_live_ppu->vram, sizeof(ppu->vram)) == 0,
            "a specialized or hidden background keeps its native VRAM");
  }
  if (t.read && line && !ppu->forcedBlank && ppu->brightness && ppu->mode == 1) {
    const auto &bg = ppu->bgLayer[1];
    const unsigned window = (ppu->windowsel >> 4) & 15;
    int left = 256, right = -1;
    for (int screen = 0; screen < 2; screen++) {
      if (!(ppu->screenEnabled[screen] & 2)) continue;
      if (!(ppu->screenWindowed[screen] & 2) || !window) {
        left = 0;
        right = 255;
        break;
      }
      // These iris fixtures use a single inside WH0/WH1 window for BG2.
      Require(window == 3, "transition fixture uses the production iris window");
      if (ppu->window1left <= ppu->window1right) {
        left = ppu->window1left;
        right = ppu->window1right;
      }
    }
    const int count = right < left ? 0 : right - left + 1;
    t.clipped_pixels += 256 - count;
    t.visible_pixels += count;
    if (count) {
      if (t.first_scroll == -1) t.first_scroll = bg.hScroll;
      t.warped |= bg.hScroll != t.first_scroll;
      const int origin_x = (BG2HOFS_copy & ~1023) + bg.hScroll;
      const int origin_y = (BG2VOFS_copy & ~1023) + bg.vScroll;
      const bool mosaic = (ppu->mosaicEnabled & 2) != 0;
      const int y = origin_y + line - (mosaic ? (line - 1) % ppu->mosaicSize : 0);
      for (int sx = left; sx <= right;) {
        const int x = origin_x + sx - (mosaic ? sx % ppu->mosaicSize : 0);
        const int mx = x & 511, my = y & 511;
        const int word = (mx / 256 + 2 * (my / 256)) * 1024 +
                         ((my / 8) % 32) * 32 + (mx / 8) % 32;
        if (!t.seen[word]) {
          t.seen[word] = true;
          ++t.checked;
          const int expected = PatternedBlock(x, y, t.dark) * 4 + ((y & 8) >> 2) + ((x & 8) >> 3);
          t.bad += ppu->vram[(bg.tilemapAdr + word) & 0x7fff] != expected;
        }
        sx += mosaic ? ppu->mosaicSize - sx % ppu->mosaicSize : 8 - (x & 7);
      }
    }
  }
  __real_ppu_runLine(ppu, line);
}

extern "C" void WritePpuRegisters();

static void DrawTransitionTiles(bool read, bool dark = false) {
  transition_tiles = {};
  transition_tiles.read = read;
  transition_tiles.dark = dark;
  transition_tiles.require_native = !read;
  transition_live_ppu = g_zenv.ppu;
  const Dma live_dma = *g_zenv.dma;
  DrawTileRoute(nullptr, 0, false);
  Require(std::memcmp(&live_dma, g_zenv.dma, sizeof(Dma)) == 0,
          "transition draws leave live DMA intact");
  transition_tiles.read = transition_tiles.require_native = false;
}

struct TransitionResult {
  int frames = 0, wrong_frames = 0, clipped = 0, tiles = 0, bad = 0;
  int first_tiles = 0, first_bad = 0, last_tiles = 0, last_bad = 0;
  bool warped = false;

  void Add() {
    const auto &t = transition_tiles;
    if (!t.checked) return;
    if (!frames) {
      first_tiles = t.checked;
      first_bad = t.bad;
    }
    ++frames;
    wrong_frames += t.bad != 0;
    clipped += t.clipped_pixels != 0;
    tiles += t.checked;
    bad += t.bad;
    last_tiles = t.checked;
    last_bad = t.bad;
    warped |= t.warped;
  }
};

static void ShowTransitionResult(const char *name, const TransitionResult &r) {
  std::printf("TRANSITION %s: %d visible frames, %d wrong frames, %d clipped frames, "
              "%d/%d tiles wrong, first %d/%d, last %d/%d\n",
              name, r.frames, r.wrong_frames, r.clipped, r.bad, r.tiles,
              r.first_bad, r.first_tiles, r.last_bad, r.last_tiles);
  Require(r.frames > 0 && r.bad == 0, "every visible transition frame uses the correct BG2 tiles");
}

static void InitTransitionRoute(bool seamless, int x = 1696) {
  InitTileRoute(seamless, 3, x, 192);
  for (int step = 0; step < 200; step++) StepTileRoute(2, step < 50 ? 2 : 0);
  DrawTileRoute();
  Require(tile_total == 0, "transition starts after a correctly scrolled frame");
  // Leave normal BG2 visible and use synthetic entrance metadata. These
  // routines otherwise run through the same production module dispatch.
  static uint8 entrance_music[256];
  g_asset_ptrs[27] = entrance_music;
  g_asset_sizes[27] = sizeof(entrance_music);
  std::fill_n(sprite_state, 16, 0);
  link_x_vel = link_y_vel = 0;
  link_z_coord = 0xffff;
  TM_copy = 2;
  TS_copy = 0;
  WriteLe16(g_ram + 0x219, 0x6040);  // HUD uploads target BG3, as on a loaded game.
  BGMODE_copy = 9;
  INIDISP_copy = 15;
  saved_module_for_menu = 9;
  WritePpuRegisters();
}

static void TransitionStep() {
  ++frame_counter;
  __real_Module_MainRouting();
  nmi_disable_core_updates = 1;  // Keep asset-backed player DMA outside the fixture.
  NMI_DoUpdates();
  WritePpuRegisters();
}

static void TestPrimaryTransition(const char *name, bool seamless) {
  InitTransitionRoute(seamless);
  const bool entry = std::strcmp(name, "entry") == 0;
  const bool death = std::strcmp(name, "death") == 0;
  Require(entry || death || std::strcmp(name, "quit") == 0, "choose a primary transition");
  const int module = entry ? 15 : death ? 18 : 23;
  main_module_index = module;
  submodule_index = module == 23 ? 1 : 0;  // The save menu enters the fade at phase 1.
  subsubmodule_index = 0;
  if (entry) saved_module_for_menu = 6;
  if (entry && seamless) SaveLoadSlot(kSaveLoad_Save, 19);
  TransitionResult result;
  DrawTransitionTiles(true);
  result.Add();  // Initial visible frame with the transition selected.
  int steps = 0;
  for (; steps < 100; steps++) {
    TransitionStep();
    if (entry && seamless && steps == 5) {
      const auto before = GameplayDigest();
      SaveLoadSlot(kSaveLoad_Save, 20);
      spotlight_var1 = 0;
      SaveLoadSlot(kSaveLoad_Load, 20);
      Require(before == GameplayDigest(), "an interrupted iris reloads its exact logical state");
    }
    DrawTransitionTiles(true);
    result.Add();
    if (main_module_index != module || (death && submodule_index == 4)) break;
  }
  Require(steps < 100, "production transition reached its expected handoff");
  if (entry || death)
    Require(result.clipped == 17 && result.first_tiles > result.last_tiles,
            "production iris shrinks to its last visible frame");
  if (entry && seamless) {
    const auto continuous = GameplayDigest();
    SaveLoadSlot(kSaveLoad_Load, 19);
    for (int step = 0; step <= steps; step++) {
      TransitionStep();
      if (step % 3 == 0) {
        DrawTransitionTiles(true);
        const int count = transition_tiles.checked, bad = transition_tiles.bad;
        DrawTransitionTiles(true);
        Require(count == transition_tiles.checked && bad == transition_tiles.bad,
                "repeat draw of a transition step presents the same tiles");
      }
    }
    Require(continuous == GameplayDigest(), "transition draws and v2 interruption are deterministic");
  }
  ShowTransitionResult(name, result);
  if (!entry && !death)
    Require(main_module_index == 0 && TM_copy == 16 && g_zenv.ppu->forcedBlank,
            "save-and-quit hands BG2 off to the blanked title screen");
  DrawTransitionTiles(false);  // Authentic forced blank or game-over layer.
}

static void TestBackgroundHandoffs(const char *name) {
  const bool mirror = std::strcmp(name, "mirror") == 0;
  const bool legacy_mosaic = std::strcmp(name, "legacy-mosaic") == 0;
  distinguish_worlds = mirror;
  InitTransitionRoute(!legacy_mosaic, mirror ? 1920 : 1696);
  TransitionResult result;
  if (legacy_mosaic) {
    // The engine has already selected the next area's metadata in this
    // route. The outgoing legacy VRAM, including any scripted tiles, owns
    // BG2 until the inherited scroll/mosaic loader replaces it.
    enhanced_features0 |= kFeatures0_SeamlessWorld;
    overworld_screen_index = overworld_area_index = 5;
    submodule_index = 13;
    for (int step = 0; step < 45 && submodule_index == 13; step++) {
      TransitionStep();
      DrawTransitionTiles(false);
    }
    Require(submodule_index == 14 && g_zenv.ppu->forcedBlank,
            "legacy area mosaic held native tiles until its blanked handoff");
    std::puts("PASS legacy area mosaic preserves native departing VRAM");
    return;
  } else if (mirror) {
    submodule_index = 35;
    for (int step = 0; step < 22; step++) {
      TransitionStep();
      Require((overworld_screen_index & 64) && overworld_map_state < 8,
              "mirror changed world identity while the old map is still displayed");
      DrawTransitionTiles(true);
      result.Add();
    }
    Require(result.warped, "real mirror HDMA displaced the background by scanline");
    // The destination's asset-backed decode is represented by synthetic
    // map publication at the same phase boundary.
    FillPatternedMap(dung_bg2, overworld_screen_index, 64);
    overworld_map_state = 8;
    DrawTransitionTiles(true, true);
    result.Add();
  } else if (std::strcmp(name, "exit") == 0) {
    main_module_index = 16;
    for (int step = 0; step < 20 && main_module_index == 16; step++) {
      TransitionStep();
      DrawTransitionTiles(true);
      result.Add();
    }
    Require(main_module_index == 9 && result.clipped > 0,
            "production opening iris returns the outdoor background to play");
  } else if (std::strcmp(name, "whirlpool") == 0) {
    submodule_index = 46;
    for (int step = 0; step < 110 && subsubmodule_index < 3; step++) {
      TransitionStep();
      DrawTransitionTiles(true);
      result.Add();
    }
    Require(subsubmodule_index == 3, "whirlpool reached the blue transfer handoff");
  } else if (std::strcmp(name, "mosaic") == 0) {
    // The special-area path fades the same outgoing terrain before loading
    // the new map. It is distinct from the inherited area-scroll mosaic.
    main_module_index = 11;
    submodule_index = 23;
    for (int step = 0; step < 60 && submodule_index == 23; step++) {
      TransitionStep();
      DrawTransitionTiles(true);
      result.Add();
    }
    Require(submodule_index == 24 && g_zenv.ppu->forcedBlank, "mosaic handed off under forced blank");
  } else if (std::strcmp(name, "pit") == 0) {
    main_module_index = 17;
    for (int step = 0; step < 90 && subsubmodule_index < 2; step++) {
      TransitionStep();
      DrawTransitionTiles(true);
      result.Add();
    }
    Require(subsubmodule_index == 2, "pit reached the dungeon entrance loader");
  } else if (std::strcmp(name, "map") == 0) {
    main_module_index = 14;
    submodule_index = 7;
    overworld_map_state = 0;
    for (int step = 0; step < 15; step++) {
      TransitionStep();
      if (step < 14) {
        DrawTransitionTiles(true);
        result.Add();
      } else {
        Require(g_zenv.ppu->mode == 7 && g_zenv.ppu->forcedBlank, "world map claimed the PPU at blank");
        DrawTransitionTiles(false);
      }
    }
    zelda_ppu_write(INIDISP, 15);
    DrawTransitionTiles(false);  // Probe visible Mode 7 with synthetic native VRAM.
    // A dungeon uses the same Mode 1 BG geometry as the outdoor map.
    main_module_index = 7;
    player_is_indoors = 1;
    zelda_ppu_write(BGMODE, 9);
    zelda_ppu_write(TM, 2);
    DrawTransitionTiles(false);
  } else {
    Require(std::strcmp(name, "weathervane") == 0, "choose a background handoff");
    submodule_index = 45;
    TransitionStep();
    DrawTransitionTiles(true);
    result.Add();
  }
  ShowTransitionResult(name, result);
}

static void TestReferenceSnapshots() {
  ZeldaInitialize();
  for (int command : {kSaveLoad_Load, kSaveLoad_Replay}) {
    for (int slot = 256; slot < 269; slot++) {
      SaveLoadSlot(command, slot);
      std::printf("STATE %d %d %u %u %u %u %u\n", command, slot,
                  (unsigned)main_module_index, (unsigned)overworld_area_index,
                  (unsigned)dungeon_room_index, (unsigned)link_x_coord, (unsigned)link_y_coord);
    }
  }
}

static void TestCaptureRestoration() {
  ZeldaInitialize();
  player_is_indoors = 1;
  main_module_index = 7;
  overworld_map_state = 5;
  dungeon_room_index = 1;
  g_zenv.ppu->mode = 1;
  g_zenv.ppu->forcedBlank = false;
  g_zenv.ppu->screenEnabled[0] = 2;
  link_x_coord = 640;
  link_y_coord = 128;
  BG2HOFS_copy2 = 750;
  std::fill_n(dung_bg2, 4096, (uint16)0x100);
  for (int i = 0; i < 128; i++) oam_buf[i].y = 0xf0;
  Sprite_SetX(0, 640);
  Sprite_SetY(0, 132);
  sprite_state[0] = 9;
  sprite_type[0] = 0x41;
  const Hd2dRect view{530, 40, 790, 270};
  Hd2dScene_SetView(&view);
  const uint64_t before = GameplayDigest();
  const auto before_ppu = *g_zenv.ppu;
  const auto *picture = __real_Hd2dScene_Capture();
  Require(picture->valid && picture->num_parts != 0, "preview runs outside the 2D picture");
  Require(before == GameplayDigest() && std::memcmp(&before_ppu, g_zenv.ppu, sizeof(Ppu)) == 0,
          "actual sprite capture restores live gameplay and PPU state");
  Hd2dScene_SetView(nullptr);
  std::puts("PASS real scene capture restores gameplay and PPU state");
}

static void TestPackedWords() {
  alignas(uint16) uint8 bytes[] = {0xa5, 0x34, 0x12, 0x5a};
  Require(PACKED_WORD(bytes[1]) == 0x1234, "read an odd-address word");
  PACKED_WORD(bytes[1]) += 0x100;
  Require(bytes[0] == 0xa5 && bytes[1] == 0x34 && bytes[2] == 0x13 && bytes[3] == 0x5a,
          "update only the two little-endian bytes of a packed word");
  swimcoll_var5(0) = 0x1234;
  swimcoll_var5(1) = 0xaabb;
  Require(g_ram[0x32b] == 0x34 && g_ram[0x32c] == 0x12 &&
          g_ram[0x32d] == 0xbb && g_ram[0x32e] == 0xaa, "packed emulated words use a two-byte stride");
  Require(&BYTE(tiledetect_which_y_pos(1)) == &g_ram[0x53], "indexed tile detection keeps its byte stride");
  Require(&BYTE(selectfile_arr1(0)) == &BYTE(dung_line_ptrs_row0), "overlapping aliases keep their address");

  // Exercise production stores, including the eight odd words diagnosed by UBSan.
  std::fill_n(g_ram, 0x400, 0xa5);
  uint8 expected[0x400];
  std::memcpy(expected, g_ram, sizeof(expected));
  for (int offset : {0x0c, 0x0e, 0x38, 0x5f, 0x62, 0x2c0, 0x2e5, 0x2f6, 0x320, 0x341,
                     0x343, 0x348, 0x34c, 0x357, 0x359, 0x35b, 0x366, 0x3f1})
    std::fill_n(expected + offset, 2, 0);
  for (int offset : {0x58, 0x59, 0x2e7, 0x2e8, 0x2ee, 0x2ef, 0x36d, 0x36e, 0x36f, 0x370})
    expected[offset] = 0;
  TileDetect_ResetState();
  Require(std::memcmp(expected, g_ram, sizeof(expected)) == 0, "tile detect resets exactly its emulated RAM fields");
  std::puts("PASS packed emulated words and tile detection reset");
}

#include "quick-draw.inc"
#ifdef TOUCH_QUICK_TEST
#include "touch-quick.inc"
#endif

int main(int argc, char **argv) {
  Require(argc >= 2, "choose a test");
  if (std::strcmp(argv[1], "terrain") == 0)
    TestTerrain(argc > 2 ? std::strtol(argv[2], nullptr, 16) : -1);
  else if (std::strcmp(argv[1], "terrain-edge") == 0)
    TestTerrainEdge();
  else if (std::strcmp(argv[1], "room") == 0)
    TestRoom();
  else if (std::strcmp(argv[1], "packed-words") == 0)
    TestPackedWords();
  else if (std::strcmp(argv[1], "forest") == 0)
    TestForest();
  else if (std::strcmp(argv[1], "season-replay") == 0)
    TestSeasonReplay();
  else if (std::strcmp(argv[1], "quick-refinement") == 0)
    TestQuickRefinement();
  else if (std::strcmp(argv[1], "quick-draw") == 0)
    QuickProbe(nullptr);
  else if (std::strcmp(argv[1], "view-policy") == 0)
    TestViewPolicy(nullptr);
  else if (std::strcmp(argv[1], "boundaries") == 0)
    TestBoundaries();
  else if (std::strcmp(argv[1], "background-transition") == 0 && argc >= 3)
    TestPrimaryTransition(argv[2], argc == 3);
  else if (std::strcmp(argv[1], "background-handoff") == 0 && argc == 3)
    TestBackgroundHandoffs(argv[2]);
  else if (std::strcmp(argv[1], "tilemap") == 0 && argc == 3)
    TestTileRoute(argv[2]);
  else if (std::strcmp(argv[1], "replay-preference") == 0 && argc == 3)
    TestReplayPreference(std::strcmp(argv[2], "on") == 0);
  else if (std::strcmp(argv[1], "follower-menus") == 0 && argc == 3)
    TestFollowerMenus(std::strcmp(argv[2], "defeat") == 0);
  else if (std::strcmp(argv[1], "references") == 0)
    TestReferenceSnapshots();
  else if (std::strcmp(argv[1], "capture-state") == 0)
    TestCaptureRestoration();
  else if (std::strcmp(argv[1], "simulation") == 0) {
    Require(argc == 4, "choose the trace condition and seamless setting");
    TestSimulation(argv[2], std::strcmp(argv[3], "on") == 0);
  }
  #ifndef BASELINE_HARNESS
  else if (std::strcmp(argv[1], "native") == 0)
    TestNative();
  else if (std::strcmp(argv[1], "persistence") == 0)
    TestPersistence();
  else if (std::strcmp(argv[1], "preferences") == 0)
    TestPreferences();
  else if (std::strcmp(argv[1], "states") == 0)
    TestStates();
  else if (std::strcmp(argv[1], "sram") == 0)
    TestSram();
  else if (std::strcmp(argv[1], "atomic-permissions") == 0)
    TestAtomicPermissions();
  #endif
  else
    TestGraphics(argv[1], argc > 2 ? argv[2] : nullptr);
}
