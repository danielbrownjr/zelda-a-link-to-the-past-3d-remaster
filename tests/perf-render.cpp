// ROM-free renderer benchmark. The tile case uses the real actor and scene capture.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <SDL.h>

extern "C" {
#include "src/assets.h"
#include "src/config.h"
#include "src/opengl.h"
#include "src/qualification.h"
#include "src/sprite_main.h"
#include "src/sprite.h"
#include "src/variables.h"
#include "src/zelda_rtl.h"
#include "snes/ppu.h"
#include "hd2d/hd2d.h"
#include "hd2d/settings.h"
#include "third_party/gl_core/gl_core_3_1.h"
const Hd2dScene *__real_Hd2dScene_Capture(void);
}
#include "hd2d/terrain.h"

static Hd2dScene outdoor;
static uint16 vram[0x8000], colors[256], blocks[0x1000 * 4], replacements[0x2000];
static bool indoor;
static unsigned terrain_uploads, terrain_patches, lookups;
static size_t terrain_bytes;
static decltype(glBufferData) real_buffer;
static decltype(glBufferSubData) real_patch;
static decltype(glGetUniformLocation) real_uniform;

static void Require(bool condition, const char *message) {
  if (!condition) {
    std::fprintf(stderr, "%s\n", message);
    std::exit(1);
  }
}

extern "C" const Hd2dScene *__wrap_Hd2dScene_Capture(void) {
  return indoor ? __real_Hd2dScene_Capture() : &outdoor;
}

static void GL_APIENTRY Buffer(GLenum target, GLsizeiptr size, const void *data, GLenum usage) {
  // Ground owns the dynamic array buffers. Sprites and rain use stream draw.
  if (target == GL_ARRAY_BUFFER && usage == GL_DYNAMIC_DRAW) {
    ++terrain_uploads;
    terrain_bytes += size;
  }
  real_buffer(target, size, data, usage);
}

static void GL_APIENTRY Patch(GLenum target, GLintptr offset, GLsizeiptr size, const void *data) {
  if (target == GL_ARRAY_BUFFER) {
    ++terrain_patches;
    terrain_bytes += size;
  }
  real_patch(target, offset, size, data);
}

static GLint GL_APIENTRY Uniform(GLuint program, const GLchar *name) {
  ++lookups;
  return real_uniform(program, name);
}

static uint64_t Digest(const void *data, size_t bytes) {
  const auto *p = static_cast<const uint8 *>(data);
  uint64_t hash = 0xcbf29ce484222325ull;
  while (bytes--) hash = (hash ^ *p++) * 0x100000001b3ull;
  return hash;
}

static void Room(int floor_word) {
  player_is_indoors = 1;
  main_module_index = 7;
  submodule_index = flag_unk1 = 0;
  overworld_map_state = 5;
  dungeon_room_index = 1;
  cur_palace_index_x2 = 0xff;
  link_x_coord = 512 + 144;
  link_y_coord = 176;
  BG2HOFS_copy2 = link_x_coord - 128;
  BG2VOFS_copy2 = link_y_coord - 112;
  g_zenv.ppu->mode = 1;
  g_zenv.ppu->forcedBlank = false;
  g_zenv.ppu->brightness = 15;
  g_zenv.ppu->screenEnabled[0] = 2;
  auto *tiles = g_zenv.vram + g_zenv.ppu->bgLayer[1].tileAdr;
  std::fill_n(tiles + 16 * floor_word, 8, 0x00ff);
  // Identical actor, tile writes and geometry with the old floor colour.
  std::fill_n(tiles + 16 * (floor_word + 1), 8, std::getenv("BENCH_SAME_COLOR") ? 0x00ff : 0xff00);
  std::fill_n(tiles + 16 * 0x102, 8, 0xffff);
  g_zenv.ppu->cgram[1] = 0x2b5f;
  g_zenv.ppu->cgram[2] = 0x32a8;
  g_zenv.ppu->cgram[3] = 0x6557;
  for (int y = 0; y < 64; ++y) {
    for (int x = 0; x < 64; ++x) {
      const int i = y * 64 + x;
      const bool border = x < 5 || y < 5 || x >= 59 || y >= 59;
      dung_bg2[i] = border ? 0x102 : floor_word;
      dung_bg2_attr_table[i] = border ? 1 : 0;
    }
  }
  for (int i = 0; i < 128; ++i) oam_buf[i].y = 0xf0;
  std::copy_n(g_zenv.ppu->cgram, 256, aux_palette_buffer);
  std::fill_n(replacements + 0x198 / 2, 4, floor_word + 1);
  g_asset_ptrs[69] = reinterpret_cast<const uint8 *>(replacements);
  g_asset_sizes[69] = sizeof(replacements);
}

static void Outside() {
  outdoor.w = outdoor.h = 128 + 2 * kHd2dMargin;
  outdoor.x0 = 512 - 8 * kHd2dMargin;
  outdoor.y0 = 512 - 8 * kHd2dMargin;
  outdoor.focus_x = outdoor.view_x = 742;
  outdoor.focus_y = outdoor.view_y = 742;
  outdoor.iris = -1;
  outdoor.brightness = 1;
  outdoor.valid = true;
  outdoor.map_version = 1;
  outdoor.vram = vram;
  outdoor.cgram = outdoor.full_colours = colors;
  outdoor.blocks = blocks;
  outdoor.bg_tile_addr = 0x2000;
  colors[1] = 9 | 21 << 5 | 13 << 10;
  colors[129] = 31 | 8 << 5 | 3 << 10;
  std::fill_n(vram + 0x2000, 8, 0x00ff);
  std::fill_n(vram + 0x4000, 8, 0x00ff);
  std::fill(std::begin(blocks), std::end(blocks), 1);
  for (int y = 0; y < outdoor.h; ++y) {
    for (int x = 0; x < outdoor.w; ++x) {
      const int i = y * outdoor.w + x;
      outdoor.from[i] = (outdoor.y0 / 8 + y) * 512 + outdoor.x0 / 8 + x;
      if (x % 9 == 4 && y % 9 == 4) {
        outdoor.words[i] = 0x188;
        outdoor.words[i + outdoor.w] = 0x198;
      }
    }
  }
  outdoor.num_parts = 24;
  for (int i = 0; i < outdoor.num_parts; ++i) {
    auto &p = outdoor.parts[i];
    p.x = outdoor.focus_x - 70 + (i % 8) * 20;
    p.y = outdoor.focus_y - 26 + i / 8 * 13;
    p.foot_x = p.x + 4;
    p.foot_y = p.base_y = p.y + 8;
    p.level_x = p.stone = -1;
    p.addr = 0x4000;
    p.size = 8;
    p.figure = i ? 0 : kHd2dOwner_Link * 32;
  }
  outdoor.num_lights = 1;
  outdoor.lights[0] = {outdoor.focus_x, outdoor.focus_y, 28, 64, 0.9f, 0.3f, 0.2f};
}

static void ActivateTile(int column) {
  const int pos = 20 * 64 + column;
  Sprite_SetX(0, 512 + column * 8);
  Sprite_SetY(0, 20 * 8 - 8);
  cur_sprite_x = Sprite_GetX(0);
  cur_sprite_y = Sprite_GetY(0);
  oam_cur_ptr = 0x830;
  sprite_state[0] = 9;
  sprite_pause[0] = sprite_hit_timer[0] = sprite_graphics[0] = 0;
  sprite_type[0] = 0x94;
  sprite_ai_state[0] = 0;
  nmi_load_bg_from_vram = 0;
  vram_upload_offset = 0;
  Sprite_94_Tile(0);
  const uint16 word = replacements[0x198 / 2];
  Require(sprite_ai_state[0] == 1 && sprite_delay_main[0] == 128 && nmi_load_bg_from_vram &&
          dung_bg2[pos] == word && dung_bg2[pos + 1] == word &&
          dung_bg2[pos + 64] == word && dung_bg2[pos + 65] == word,
          "tile activation did not reach the production four-cell update");
}

static void CompareRebuild(const Hd2dScene &scene, const hd2d::Terrain &retained) {
  hd2d::Terrain fresh;
  fresh.Build(scene);
  const auto &a = retained.vertices(), &b = fresh.vertices();
  Require(a.size() == b.size() && !std::memcmp(a.data(), b.data(), a.size() * sizeof(a[0])),
          "retained vertices differ from full reconstruction");
  const auto &x = retained.spare(), &y = fresh.spare();
  Require(x.size() == y.size() && retained.painted() == fresh.painted(), "supporting tile data differs");
  for (size_t i = 0; i < x.size(); ++i)
    Require(x[i].word == y[i].word && x[i].part == y[i].part && x[i].look == y[i].look, "spare cell differs");
}

int main(int argc, char **argv) {
  Require(argc == 4, "usage: perf-render gl|gles room|tile|tile-capture|floor|floor-capture|floor-recreate|outdoor|flat|recreate|plan frames");
  std::setvbuf(stdout, nullptr, _IOLBF, 0);
  const bool gles = std::strcmp(argv[1], "gles") == 0;
  const char *workload = argv[2];
  const int frames = std::atoi(argv[3]);
  if (std::strcmp(workload, "plan") == 0) {
    uint16 words[4096];
    uint8 attrs[4096], low[4096] = {};
    for (int y = 0; y < 64; ++y) {
      for (int x = 0; x < 64; ++x) {
        const int i = y * 64 + x;
        attrs[i] = x < 5 || x >= 59 || y < 5 || y >= 59;
        words[i] = attrs[i] ? 0x102 + (i % 4) + (y % 2) * 4 : 0x100;
      }
    }
    hd2d::RoomPlan plan;
    const double scale = 1000.0 / SDL_GetPerformanceFrequency();
    for (int i = -6; i < frames; ++i) {
      words[20 * 64 + 10] = 0x100 + (i & 1);
      const auto start = SDL_GetPerformanceCounter();
      plan.Make(words, attrs, low, 64);
      const auto done = SDL_GetPerformanceCounter();
      Require(plan.out_x == 0 && plan.out_y == 0 && plan.kind[0] == hd2d::RoomPlan::kOut &&
              plan.GroupAt(16, 16, 4) >= 0, "room plan preserves tie order and floor group");
      std::printf("{\"phase\":\"%s\",\"frame\":%d,\"wall_ms\":%.6f,\"kind_digest\":\"%016llx\"}\n",
                  i < 0 ? "warmup" : "plan", i, (done - start) * scale,
                  static_cast<unsigned long long>(Digest(plan.kind, sizeof(plan.kind))));
    }
    return 0;
  }
  const bool restore = std::strcmp(workload, "floor-recreate") == 0;
  const bool floor = std::strcmp(workload, "floor") == 0 || std::strcmp(workload, "floor-capture") == 0 || restore;
  // The original tile workload contains a room-wide pattern word. Keep it as a refusal control.
  const int floor_word = floor ? 0xe0 : 0x100;
  const bool tile = std::strcmp(workload, "tile") == 0 || std::strcmp(workload, "floor") == 0 || restore;
  const bool recreate = std::strcmp(workload, "recreate") == 0;
  const bool flat = std::strcmp(workload, "flat") == 0;
  const bool capture = std::strcmp(workload, "tile-capture") == 0 || std::strcmp(workload, "floor-capture") == 0;
  indoor = tile || capture || std::strcmp(workload, "room") == 0;
  Require(frames > 0 && (!(tile || capture) || frames <= 11), "invalid frame count");
  if (capture) {
    ZeldaInitialize();
    Room(floor_word);
    hd2d::Terrain terrain;
    const bool full = std::getenv("FULL") != nullptr;
    uint64_t first_mesh = 0;
    const double scale = 1000.0 / SDL_GetPerformanceFrequency();
    for (int i = -3; i <= frames; ++i) {
      if (i >= 0 && i < frames) ActivateTile(8 + i * 3);
      const auto start = SDL_GetPerformanceCounter();
      const Hd2dScene *s = __real_Hd2dScene_Capture();
      Require(s->valid && s->indoors && s->num_rooms == 1, "production room capture");
      const auto captured = SDL_GetPerformanceCounter();
      std::vector<std::pair<int, int>> changed;
      const bool changed_map = i >= 0 && i < frames;
      const bool rebuilt = i == -3 || (changed_map && (full || !terrain.Clear(*s, &changed)));
      const auto build_start = SDL_GetPerformanceCounter();
      if (rebuilt) terrain.Build(*s);
      const auto done = SDL_GetPerformanceCounter();
      const auto &mesh = terrain.vertices();
      Require(changed.empty(), "ordinary tile update patched vertices");
      Require(!mesh.empty(), "empty room mesh");
      if (changed_map && std::getenv("BENCH_ORACLE")) {
        Require(!rebuilt, "oracle requires a retained mesh");
        CompareRebuild(*s, terrain);
      }
      const auto digest = Digest(mesh.data(), mesh.size() * sizeof(mesh[0]));
      if (i == -3) first_mesh = digest;
      else Require(digest == first_mesh, "synthetic floor edit or steady capture changed room geometry");
      const char *phase = i < 0 ? "before" : changed_map ? "activation" : "after";
      char mesh_ms[32] = "null";
      if (rebuilt) std::snprintf(mesh_ms, sizeof(mesh_ms), "%.6f", (done - build_start) * scale);
      std::printf("{\"phase\":\"%s\",\"frame\":%d,\"capture_ms\":%.6f,\"terrain_ms\":%.6f,\"mesh_ms\":%s,"
                  "\"rebuild\":%d,\"vertices\":%zu,\"mesh_digest\":\"%016llx\",\"ram_digest\":\"%016llx\"}\n",
                  phase, i, (captured - start) * scale, (done - captured) * scale, mesh_ms, rebuilt, mesh.size(),
                  static_cast<unsigned long long>(digest),
                  static_cast<unsigned long long>(Digest(g_ram, 0x20000)));
    }
    return 0;
  }
  Require(SDL_Init(SDL_INIT_VIDEO) == 0, SDL_GetError());
  const bool measure = std::getenv("BENCH_DIAGNOSTICS") != nullptr;
  Qual_Start();
  Qual_Enable(measure);
  RendererFuncs renderer{};
  OpenGLRenderer_Create(&renderer, gles);
  auto *window = SDL_CreateWindow("Synthetic renderer benchmark", 0, 0, 320, 280,
                                  SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
  Require(window && renderer.Initialize(window), SDL_GetError());
  std::fprintf(stderr, "%s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  ZeldaInitialize();
  Outside();
  if (indoor) Room(floor_word);
  Hd2d_SetEnabled(!flat, true);
  g_hd2d_prefs.vsync = false;
  g_hd2d_dev_tick = 0;
  auto hook = [] {
    real_buffer = glBufferData;
    real_patch = glBufferSubData;
    real_uniform = glGetUniformLocation;
    glBufferData = Buffer;
    glBufferSubData = Patch;
    glGetUniformLocation = Uniform;
  };
  auto draw = [&] {
    uint8 *pixels = nullptr;
    int pitch = 0;
    renderer.BeginDraw(256, 224, &pixels, &pitch);
    Require(pixels && pitch == 1024, "frame buffer");
    std::fill_n(reinterpret_cast<uint32 *>(pixels), 256 * 224, flat ? 0xff1763d9 : 0);
    renderer.EndDraw();
    Require(glGetError() == GL_NO_ERROR, "GL error");
  };
  hook();
  // Optional fixture-only readback, outside the timed interval. The driver
  // compares complete RGBA frames and retains only hashes and counts.
  FILE *trace = nullptr;
  if (std::getenv("BENCH_PIXELS")) {
    trace = std::fopen("frames.rgba", "wbx");
    Require(trace, "cannot create disposable frame trace");
  }
  uint32 rgba[320 * 280];
  const double scale = 1000.0 / SDL_GetPerformanceFrequency();
  for (int i = -3; i < frames + restore; ++i) {
    terrain_uploads = terrain_patches = lookups = 0;
    terrain_bytes = 0;
    const bool replace = (recreate && i >= 0) || (restore && i == 1);
    if (tile && i >= 0 && !replace) ActivateTile(8 + (i - (restore && i > 1)) * 3);
    const auto start = SDL_GetPerformanceCounter();
    if (replace) {
      Require(OpenGLRenderer_RecreateContext(), "context reconstruction");
      hook();
    }
    if (measure) {
      Qual_BeginStep(kQualPlay);
      Qual_EndSimulation(kQualPlay);
      Qual_BeginRender();
    }
    draw();
    if (measure) Qual_EndStep();
    const auto done = SDL_GetPerformanceCounter();
    const char *phase = i < 0 ? "warmup" : replace ? "reconstruct" : tile ? "activation" : "steady";
    std::printf("{\"phase\":\"%s\",\"frame\":%d,\"wall_ms\":%.6f,"
                "\"terrain_uploads\":%u,\"terrain_patches\":%u,\"terrain_bytes\":%zu,\"uniform_lookups\":%u,"
                "\"ram_digest\":\"%016llx\"}\n", phase, i, (done - start) * scale,
                terrain_uploads, terrain_patches, terrain_bytes, lookups,
                static_cast<unsigned long long>(Digest(g_ram, 0x20000)));
    if (trace && i >= -1) {
      glReadPixels(0, 0, 320, 280, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
      Require(glGetError() == GL_NO_ERROR && std::fwrite(rgba, sizeof(rgba), 1, trace) == 1, "frame trace");
    }
  }
  if (trace) Require(std::fclose(trace) == 0, "closing frame trace");
  glReadPixels(0, 0, 320, 280, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  Require(glGetError() == GL_NO_ERROR, "framebuffer readback");
  const auto lit = std::count_if(std::begin(rgba), std::end(rgba),
                                  [](uint32 p) { return (p & 0xffffff) != 0; });
  std::printf("{\"framebuffer_digest\":\"%016llx\",\"nonblack\":%td}\n",
              static_cast<unsigned long long>(Digest(rgba, sizeof(rgba))), lit);
  if (measure) {
    char json[kQualJsonSize];
    Require(Qual_Poll(json, sizeof(json), true), "diagnostic snapshot");
    std::puts(json);
  }
  renderer.Destroy();
  SDL_DestroyWindow(window);
  SDL_Quit();
}
