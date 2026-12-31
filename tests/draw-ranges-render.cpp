#include <SDL.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <vector>

#include "hd2d/hd2d.h"
#include "hd2d/stage.h"
#include "third_party/gl_core/gl_core_3_1.h"

namespace {

constexpr int kWidth = 384, kHeight = 336;
Hd2dScene scene;
Hd2dStage stage;
uint16_t vram[0x8000], colours[256], blocks[0x1000 * 4];

void Require(bool ok, const char *message) {
  if (!ok) {
    std::fprintf(stderr, "FAIL: %s\n", message);
    std::exit(1);
  }
}

void RequireNoGlError(const char *operation) {
  const GLenum error = glGetError();
  if (error != GL_NO_ERROR) {
    std::fprintf(stderr, "FAIL: %s: OpenGL error %#x\n", operation, error);
    std::exit(1);
  }
}

constexpr uint16_t Rgb(int r, int g, int b) { return r | g << 5 | b << 10; }

void MakeScene(std::string_view name) {
  scene.grove = name == "grove-north" || name == "grove-south";
  scene.indoors = name == "room";
  Require(scene.grove || scene.indoors || name == "terrain", "unknown scene");
  scene.valid = true;
  scene.iris = -1;
  scene.brightness = 1;
  scene.map_version = 1;
  scene.w = scene.h = 64 + 2 * kHd2dMargin;
  const int margin = 8 * kHd2dMargin;
  scene.x0 = (scene.grove || scene.indoors ? 0 : 1024) - margin;
  scene.y0 = (scene.grove || scene.indoors ? 0 : 512) - margin;
  scene.view_x = scene.focus_x = scene.x0 + margin + (scene.grove ? 128 : 256);
  scene.view_y = scene.focus_y = scene.y0 + margin + (name == "grove-north" ? 190 : name == "grove-south" ? 415 : 256);
  scene.mood = name == "grove-north" ? kHd2dMood_GroveFog : name == "grove-south" ? kHd2dMood_GroveClear : kHd2dMood_None;
  scene.vram = vram;
  scene.cgram = scene.full_colours = colours;
  scene.blocks = blocks;
  scene.bg_tile_addr = 0x2000;
  if (scene.indoors) {
    scene.num_rooms = 1;
    scene.rooms[0].x = scene.rooms[0].y = kHd2dMargin;
    scene.rooms[0].number = 1;
  }

  // Four solid synthetic tiles. The grove builder recognizes these lawn and
  // leaf colours, so the procedural trees and ground are both visible.
  colours[1] = scene.grove ? Rgb(9, 19, 9) : Rgb(13, 23, 18);
  colours[2] = scene.grove ? Rgb(5, 19, 12) : Rgb(20, 13, 7);
  colours[3] = scene.grove ? Rgb(5, 16, 9) : Rgb(11, 15, 22);
  colours[4] = scene.grove ? Rgb(4, 13, 6) : Rgb(16, 9, 17);
  for (int tile = 1; tile <= 4; ++tile) {
    uint16_t *data = vram + scene.bg_tile_addr + tile * 16;
    std::fill_n(data, 8, ((tile & 1) ? 0xff : 0) | ((tile & 2) ? 0xff00 : 0));
    std::fill_n(data + 8, 8, (tile & 4) ? 0xff : 0);
  }
  std::fill_n(blocks, std::size(blocks), 1);
  for (int y = 0; y < scene.h; ++y) {
    for (int x = 0; x < scene.w; ++x) {
      const int i = y * scene.w + x, mx = x - kHd2dMargin, my = y - kHd2dMargin;
      scene.words[i] = scene.grove ? 1 : 1 + ((x / 4 + y / 4) % 4);
      if (scene.grove && mx >= 0 && mx < 32 && my >= 0 && my < 64 &&
          (mx < 4 || mx >= 28 || my < 6))
        scene.words[i] = 2 + ((x / 2 + y / 2) % 3);
      const int world_x = scene.x0 / 8 + x, world_y = scene.y0 / 8 + y;
      scene.from[i] = !scene.grove && !scene.indoors && world_x >= 0 && world_x < 512 && world_y >= 0 && world_y < 512
          ? world_y * 512 + world_x : -1;
    }
  }
}

enum class Mode { kRaw, kReference, kSerial, kVerify };
Mode mode;
decltype(glMultiDrawArrays) native_multi_draw;

struct DrawStats {
  unsigned calls = 0, zeros = 0, mixed = 0, all_empty = 0, nonempty = 0;
  uint64_t signature = UINT64_C(14695981039346656037);
} stats;

void Hash(uint32_t value) {
  stats.signature = (stats.signature ^ value) * UINT64_C(1099511628211);
}

void CODEGEN_FUNCPTR ObserveMultiDraw(GLenum primitive, const GLint *first, const GLsizei *count, GLsizei size) {
  unsigned zeros = 0;
  for (GLsizei i = 0; i < size; ++i)
    if (count[i] == 0) ++zeros;
  ++stats.calls;
  stats.zeros += zeros;
  stats.mixed += zeros > 0 && zeros < static_cast<unsigned>(size);
  stats.all_empty += zeros == static_cast<unsigned>(size);
  if (zeros < static_cast<unsigned>(size)) {
    Hash(primitive);
    Hash(size - zeros);
    for (GLsizei i = 0; i < size; ++i) {
      if (count[i] == 0) continue;
      ++stats.nonempty;
      Hash(first[i]);
      Hash(count[i]);
    }
  }

  if (mode == Mode::kVerify)
    Require(zeros == 0 && size > 0, "renderer submitted empty multi-draw ranges");
  if (mode == Mode::kSerial) {
    for (GLsizei i = 0; i < size; ++i)
      if (count[i] != 0) glDrawArrays(primitive, first[i], count[i]);
    return;
  }
  if (mode != Mode::kReference || zeros == 0) {
    native_multi_draw(primitive, first, count, size);
    return;
  }
  // Independent reference for comparing the unmodified renderer with only its
  // empty ranges removed. Leave the original ranges and all GL state alone.
  std::vector<GLint> kept_first;
  std::vector<GLsizei> kept_count;
  for (GLsizei i = 0; i < size; ++i) {
    if (count[i] == 0) continue;
    kept_first.push_back(first[i]);
    kept_count.push_back(count[i]);
  }
  if (!kept_first.empty()) native_multi_draw(primitive, kept_first.data(), kept_count.data(), static_cast<GLsizei>(kept_count.size()));
}

GLuint MakeTexture(int width, int height, const void *pixels) {
  GLuint texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
  return texture;
}

void SaveFrame(GLuint target, const char *path) {
  std::vector<uint8_t> pixels(kWidth * kHeight * 3);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, target);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, kWidth, kHeight, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
  RequireNoGlError("frame readback");
  FILE *file = std::fopen(path, "wb");
  Require(file != nullptr, "open output frame");
  Require(std::fprintf(file, "P6\n%d %d\n255\n", kWidth, kHeight) > 0, "write frame header");
  for (int y = kHeight - 1; y >= 0; --y)
    Require(std::fwrite(pixels.data() + y * kWidth * 3, 1, kWidth * 3, file) == kWidth * 3, "write frame row");
  Require(std::fclose(file) == 0, "close output frame");
}

}  // namespace

extern "C" const Hd2dScene *__wrap_Hd2dScene_Capture(void) { return &scene; }
extern "C" const Hd2dStage *__wrap_Hd2dStage_Capture(void) { return &stage; }

// The room builder looks up pillar patterns even when the synthetic room has
// no pillars. Return a pattern that cannot match the fixture's tile words.
extern "C" const uint16_t *__wrap_Dungeon_ObjectTiles(int) {
  static constexpr uint16_t tiles[8] = {0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff};
  return tiles;
}

extern "C" int __wrap_main(int argc, char **argv) {
  Require(argc == 4, "usage: draw-ranges-render.out SCENE raw|reference|serial|verify OUTPUT.ppm");
  const std::string_view policy = argv[2];
  Require(policy == "raw" || policy == "reference" || policy == "serial" || policy == "verify", "unknown submission policy");
  if (policy == "raw") mode = Mode::kRaw;
  if (policy == "reference") mode = Mode::kReference;
  if (policy == "serial") mode = Mode::kSerial;
  if (policy == "verify") mode = Mode::kVerify;
  MakeScene(argv[1]);

  SDL_SetMainReady();
  Require(SDL_Init(SDL_INIT_VIDEO) == 0, SDL_GetError());
  Require(SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE) == 0, SDL_GetError());
  Require(SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3) == 0, SDL_GetError());
  Require(SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3) == 0, SDL_GetError());
  SDL_Window *window = SDL_CreateWindow("ROM-free renderer test", 0, 0, kWidth, kHeight, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
  Require(window != nullptr, SDL_GetError());
  SDL_GLContext context = SDL_GL_CreateContext(window);
  Require(context != nullptr, SDL_GetError());
  Require(ogl_LoadFunctions() != ogl_LOAD_FAILED && glMultiDrawArrays, "load desktop graphics functions");
  // The bundled GL loader's enums stop at desktop 3.1.
  constexpr GLenum kContextProfileMask = 0x9126;
  constexpr GLint kCoreProfileBit = 0x0001;
  GLint profile = 0;
  glGetIntegerv(kContextProfileMask, &profile);
  Require((profile & kCoreProfileBit) != 0, "expected a desktop core context");
  SDL_version sdl;
  SDL_GetVersion(&sdl);
  std::printf("SDL %u.%u.%u (%s); OpenGL %s; GLSL %s; %s; %s\n", sdl.major, sdl.minor, sdl.patch,
              SDL_GetCurrentVideoDriver(), glGetString(GL_VERSION), glGetString(GL_SHADING_LANGUAGE_VERSION),
              glGetString(GL_VENDOR), glGetString(GL_RENDERER));

  const std::vector<uint32_t> flat(256 * 224, 0xff141418);
  const GLuint flat_tex = MakeTexture(256, 224, flat.data());
  const GLuint target_tex = MakeTexture(kWidth, kHeight, nullptr);
  GLuint target = 0;
  glGenFramebuffers(1, &target);
  glBindFramebuffer(GL_FRAMEBUFFER, target);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target_tex, 0);
  Require(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "complete capture framebuffer");
  RequireNoGlError("test setup");

  native_multi_draw = glMultiDrawArrays;
  glMultiDrawArrays = ObserveMultiDraw;
  Hd2d_SetEnabled(true, true);
  Require(Hd2d_Draw(flat_tex, 256, 224, target, kWidth, kHeight), "warm-up renderer");
  RequireNoGlError("warm-up renderer");
  g_hd2d_dev_tick = 60;
  stats = {};
  Require(Hd2d_Draw(flat_tex, 256, 224, target, kWidth, kHeight), "draw synthetic scene");
  RequireNoGlError("draw synthetic scene");
  Require(stats.nonempty > 0, "scene must submit nonempty geometry");
  SaveFrame(target, argv[3]);
  std::printf("scene=%s policy=%s calls=%u zero_ranges=%u mixed_calls=%u all_empty_calls=%u nonempty_ranges=%u signature=%016llx\n",
              argv[1], argv[2], stats.calls, stats.zeros, stats.mixed, stats.all_empty, stats.nonempty,
              static_cast<unsigned long long>(stats.signature));

  glMultiDrawArrays = native_multi_draw;
  glDeleteFramebuffers(1, &target);
  glDeleteTextures(1, &target_tex);
  glDeleteTextures(1, &flat_tex);
  SDL_GL_DeleteContext(context);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
