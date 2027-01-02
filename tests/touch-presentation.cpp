// The host uses the real presenter and a synthetic, ROM-free scene.
// The two GL readbacks bracket only the overlay. Neither is a game hook.
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include <SDL.h>

extern "C" {
#include "third_party/gl_core/gl_core_3_1.h"
#include "third_party/stb/stb_image.h"
#include "src/assets.h"
#include "src/config.h"
#include "src/glsl_shader.h"
#include "src/hud.h"
#include "src/opengl.h"
#include "src/quick_draw.h"
#include "src/touch_overlay.h"
#include "src/variables.h"
#include "src/zelda_rtl.h"
#include "hd2d/hd2d.h"
#include "hd2d/scene.h"
#include "hd2d/settings.h"
#include "hd2d/stage.h"
#include "hd2d/states.h"
}

using Bytes = std::vector<uint8_t>;
static RendererFuncs renderer;
static Hd2dScene scene;
static std::array<uint32_t, 480 * 270> painting;
static int width, height;
static unsigned swaps, previews;
static Bytes clean, presented;
static bool capture;

static void Check(bool ok, const char *message) {
  if (!ok) {
    std::fprintf(stderr, "FAIL %s\n", message);
    std::exit(1);
  }
}

// Only the scene and stage are stand-ins. The production HD-2D presentation
// consumes immutable 4 bpp tiles with one 15-colour palette per 32x8 strip.
extern "C" const Hd2dScene *__wrap_Hd2dScene_Capture() { return &scene; }
extern "C" const Hd2dStage *__wrap_Hd2dStage_Capture() { return nullptr; }

static int Distance(int a, int b) {
  int d = 0;
  for (int i : {0, 5, 10}) {
    int delta = ((a >> i) & 31) - ((b >> i) & 31);
    d += delta * delta;
  }
  return d;
}

static void SetPicture(const char *path, bool vault) {
  int w, h, n;
  uint8_t *source = stbi_load(path, &w, &h, &n, 3);
  Check(source && w == 480 && h == 270, "fixture painting");
  for (size_t i = 0; i < painting.size(); ++i) {
    const auto *p = source + i * 3;
    painting[i] = 0xff000000u | (p[0] << 16) | (p[1] << 8) | p[2];
  }
  stbi_image_free(source);
  if (!vault) return;  // the Classic scene needs only a flat framebuffer

  static uint16_t vram[32768], colors[256], blocks[16384], pillars[4096];
  static Hd2dLook looks[kHd2dMaxLooks];
  g_asset_ptrs[69] = reinterpret_cast<const uint8_t *>(pillars);
  std::memset(looks, 0, sizeof(looks));
  std::memset(&scene, 0, sizeof(scene));
  scene.valid = true;
  scene.vram = vram;
  scene.cgram = scene.full_colours = colors;
  scene.blocks = blocks;
  scene.looks = looks;
  scene.w = scene.h = 64 + 2 * kHd2dMargin;
  scene.x0 = 1024 - kHd2dMargin * 8;
  scene.y0 = 512 - kHd2dMargin * 8;
  scene.view_x = scene.focus_x = 1280;
  scene.view_y = scene.focus_y = 768;
  scene.brightness = 1;
  scene.iris = -1;
  scene.map_version = 1;
  scene.hud_on = scene.indoors = true;
  scene.num_rooms = 1;
  scene.rooms[0].x = scene.rooms[0].y = kHd2dMargin;
  scene.rooms[0].number = 1;
  scene.rooms[0].group2 = -1;
  for (int offset : {-65, 65})
    scene.lights[scene.num_lights++] = {1280.f + offset, 725, 24, 68, 1, .38f, .1f, false, false, 0};
  for (int strip = 0; strip < 15 * 34; ++strip) {
    auto &bank = looks[strip / 8];
    auto *pal = bank.colours + (strip % 8) * 16;
    std::array<int, 256> pixels{}, distances;
    distances.fill(4000);
    for (int i = 0; i < 256; ++i) {
      int x = strip % 15 * 32 + i % 32, y = std::min(strip / 15 * 8 + i / 32, 269);
      uint32_t rgb = painting[y * 480 + x];
      pixels[i] = ((rgb >> 19) & 31) | ((rgb >> 6) & 0x3e0) | ((rgb << 7) & 0x7c00);
    }
    for (int color = 1; color <= 15; ++color) {
      auto far = std::max_element(distances.begin(), distances.end()) - distances.begin();
      pal[color] = pixels[far];
      for (int i = 0; i < 256; ++i) distances[i] = std::min(distances[i], Distance(pixels[i], pal[color]));
    }
    for (int i = 0; i < 256; ++i) {
      int color = 1;
      while (color < 15 && Distance(pixels[i], pal[color]) != distances[i]) ++color;
      auto *tile = bank.chars + (0x300 + (strip % 8) * 4 + (i % 32) / 8) * 16;
      for (int b = 0; b < 4; ++b)
        if (color & (1 << b)) tile[i / 32 + 8 * (b / 2)] |= 1 << (7 - (i % 8) + 8 * (b % 2));
    }
  }
  for (int y = 0; y < scene.h; ++y)
    for (int x = 0; x < scene.w; ++x) {
      int u = std::clamp(x - kHd2dMargin - 2, 0, 59), v = std::clamp(y - kHd2dMargin - 15, 0, 33);
      int tile = v * 60 + u, i = y * scene.w + x;
      scene.words[i] = (0x300 + tile % 32) | ((tile / 4 % 8) << 10);
      scene.look[i] = 1 + tile / 32;
      scene.from[i] = -1;
    }
}

enum Path { Plain, Flat, Shader, Fallback, HD };
static Path used;
static bool fail_target;
static decltype(glCheckFramebufferStatus) original_status;
static GLenum GL_APIENTRY RejectTarget(GLenum) {
  glCheckFramebufferStatus = original_status;
  fail_target = false;
  return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
}

extern "C" bool __real_Hd2d_Draw(unsigned, int, int, unsigned, int, int);
extern "C" bool __wrap_Hd2d_Draw(unsigned tex, int w, int h, unsigned target, int dw, int dh) {
  bool ok = __real_Hd2d_Draw(tex, w, h, target, dw, dh);
  if (ok) used = HD;
  return ok;
}
extern "C" bool __real_Hd2d_DrawFlat(unsigned, int, unsigned, int, int, int, int, int, int);
extern "C" bool __wrap_Hd2d_DrawFlat(unsigned tex, int h, unsigned f, int w, int dh, int x, int y, int vw, int vh) {
  bool ok = __real_Hd2d_DrawFlat(tex, h, f, w, dh, x, y, vw, vh);
  if (ok) used = Flat;
  return ok;
}
extern "C" bool __real_GlslShader_Render(GlslShader *, GlTextureWithSize *, int, int, int, int);
extern "C" bool __wrap_GlslShader_Render(GlslShader *s, GlTextureWithSize *t, int x, int y, int w, int h) {
  if (fail_target) {
    original_status = glCheckFramebufferStatus;
    glCheckFramebufferStatus = RejectTarget;
  }
  bool ok = __real_GlslShader_Render(s, t, x, y, w, h);
  used = ok ? Shader : Fallback;
  return ok;
}

static Bytes Read() {
  Bytes pixels(size_t(width) * height * 4);
  glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
  Check(!glGetError(), "swap readback");
  return pixels;
}
extern "C" void __real_Hd2dStates_Frame(int, int, int, int, int, float, float, float, float);
extern "C" void __wrap_Hd2dStates_Frame(int wh, int x, int y, int w, int h, float mx, float my, float sx, float sy) {
  __real_Hd2dStates_Frame(wh, x, y, w, h, mx, my, sx, sy);
  clean = Read();
  ++previews;
}
extern "C" void SDLCALL __real_SDL_GL_SwapWindow(SDL_Window *);
extern "C" void SDLCALL __wrap_SDL_GL_SwapWindow(SDL_Window *window) {
  presented = Read();
  ++swaps;
  __real_SDL_GL_SwapWindow(window);
}

static void Save(const std::string &name) {
  if (!capture || name.empty()) return;
  std::ofstream out(name + ".ppm", std::ios::binary);
  out << "P6\n" << width << " " << height << "\n255\n";
  Bytes row(3 * width);
  for (int y = height - 1; y >= 0; --y) {
    for (int x = 0; x < width; ++x) std::memcpy(row.data() + 3 * x, presented.data() + 4 * (y * width + x), 3);
    out.write(reinterpret_cast<const char *>(row.data()), row.size());
  }
  out.close();
  Check(out.good(), "write frame");
}

// Count differences in a normalized rectangle, using top-left coordinates.
static int Changed(const Bytes &a, const Bytes &b, int x, int y, int w, int h) {
  int n = 0;
  for (int v = y * height / 375; v < (y + h) * height / 375; ++v)
    for (int u = x * width / 800; u < (x + w) * width / 800; ++u)
      n += std::memcmp(&a[4 * ((height - v - 1) * width + u)], &b[4 * ((height - v - 1) * width + u)], 3) != 0;
  return n;
}

static uint64_t Contrast(const Bytes &base, const Bytes &output) {
  uint64_t difference = 0;
  for (size_t i = 0; i < output.size(); i++)
    if (i % 4 != 3) difference += std::abs(int(base[i]) - int(output[i]));
  return difference;
}

static void Frame(Path path, bool visible, const std::string &name = {}) {
  uint8_t *pixels;
  int pitch;
  renderer.BeginDraw(480, 225, &pixels, &pitch);
  Check(pixels && pitch == 480 * 4, "PPU staging");
  std::memcpy(pixels, painting.data() + 480 * 22, size_t(pitch) * 225);
  const unsigned before = TouchOverlay_Submissions(), count = swaps;
  used = Plain;
  renderer.EndDraw();
  if (used != path) std::fprintf(stderr, "Expected presenter %d, observed %d\n", path, used);
  Check(used == path && !fail_target, "requested presenter reached");
  Check(swaps == count + 1 && previews == swaps, "one preview boundary and one swap");
  Check(TouchOverlay_Submissions() - before == unsigned(visible), "one visible overlay or zero hidden");
  Check(!glGetError() && !OpenGLRenderer_ContextLost(), "valid context after swap");
  if (visible)
    Check(Changed(clean, presented, 0, 0, 800, 375) > width * height / 100, "visible overlay has coverage");
  else
    Check(clean == presented, "disabled, invisible and diagnostic readback unchanged");
  Save(name);
}

static void Mode(int mode, int theme = 0, bool analog = false, float opacity = 0.88f) {
  Check(TouchOverlay_Configure(mode, theme, analog, opacity), "configure controller");
}

static void Hold() {
  auto *input = TouchOverlay_TestInput();
  Check(input && input->layout.count, "active input plane");
  TouchPacket packet{};
  packet.width = input->layout.width;
  packet.height = input->layout.height;
  packet.device = 8;
  for (int control : {int(kTouchMovement), 7}) {
    const auto *t = std::find_if(input->layout.targets, input->layout.targets + input->layout.count,
                                 [control](const TouchTarget &a) { return a.control == control; });
    Check(t != input->layout.targets + input->layout.count, "movement and B targets");
    packet.action = packet.count ? kTouchPointerDown : kTouchDown;
    packet.changed = packet.count ? 2 : 9;
    packet.points[packet.count++] = {packet.changed, t->x + (control < 0 ? .3f * t->width : 0),
                                     t->y - (control < 0 ? .3f * t->height : 0)};
    Check(TouchInput_Event(input, &packet), "independent action contact");
  }
  Check(TouchInput_Peek(input) == 0x91, "up-right and B sampled together");
}

static Bytes Thumbnail() {
  std::ifstream file("saves/save0.ppm", std::ios::binary);
  Bytes image(std::istreambuf_iterator<char>(file), {});
  Check(image.size() > 480 * 200 * 3, "saved slot PPM written");
  return image;
}

static void Series(Path path, const std::string &prefix) {
  static const char *theme_names[] = {"royal", "woodland", "moonlit", "clear"};
  Hd2d_SetEnabled(path == HD, true);
  Mode(kTouchDisabled);
  Check(!TouchOverlay_TestInput()->layout.count && !TouchInput_Peek(TouchOverlay_TestInput()), "no disabled input");
  Frame(path, false);  // terrain and camera warmup
  Hd2dStates_Saved(0);
  Frame(path, false, prefix + "-disabled");
  Bytes baseline = presented;
  Bytes preview = Thumbnail();
  for (int theme = 0; theme < kTouchThemeCount; ++theme) {
    const std::string base = theme_names[theme] + ("-" + prefix);
    Mode(kTouchInvisible, theme);
    Hold();
    Frame(path, false, theme ? "" : prefix + "-invisible");
    Check(TouchInput_Peek(TouchOverlay_TestInput()) == 0x91, "invisible ownership retained");
    Check(presented == baseline, "identical game state in Invisible and Disabled");
    Mode(kTouchVisible, theme);
    Check(!TouchInput_Peek(TouchOverlay_TestInput()), "new mode retires previous ownership");
    Frame(path, true, base + "-idle");
    Bytes idle = presented;
    Hold();
    SDL_Delay(50);  // sample after the 45 ms press transition
    Hd2dStates_Saved(0);
    Frame(path, true, base + "-pressed");
    Check(clean == baseline && Thumbnail() == preview, "clean preview under pressed controls");
    Check(Changed(idle, presented, 25, 154, 190, 210) > 25 &&
          Changed(idle, presented, 655, 280, 56, 56) > 20, "movement and B both respond to ownership");
    Check(Changed(idle, presented, 250, 0, 300, 270) == 0, "press keeps central view intact");
    Mode(kTouchVisible, theme, true);
    auto *input = TouchOverlay_TestInput();
    TouchInput_Cancel(input);
    SDL_Delay(80);  // sample after the 75 ms release transition
    Frame(path, true);
    Bytes stick = presented;
    Hold();
    SDL_Delay(50);
    Frame(path, true, base + "-stick");
    Check(Changed(stick, presented, 25, 154, 190, 210) > 25, "stick cap moves");
    TouchInput_Cancel(input);
    SDL_Delay(80);
    Mode(kTouchVisible, theme, false, .34f);
    Frame(path, true, base + "-reduced");
    Check(Contrast(baseline, presented) < Contrast(baseline, idle), "lower opacity reduces overlay contrast");
    {
      Mode(kTouchVisible, theme);
      TouchOverlay_TestWheel(1);
      Frame(path, true, path == Plain ? base + "-wheel" : "");
      Check(!QuickDraw_View() && Changed(clean, presented, 275, 64, 250, 240) > 400,
            "art-only wheel is independent of gameplay");
      TouchOverlay_TestWheel(-1);
    }
    std::printf("PASS %s movement+B, stick, opacity, preview, invisible parity\n", base.c_str());
    std::fflush(stdout);
  }
  TouchOverlay_TestDiagnostic(true);
  Frame(path, false);
  Check(presented == baseline, "diagnostic path excludes the controller");
  TouchOverlay_TestDiagnostic(false);
  Mode(kTouchDisabled);
}

// Measure the actual footprint, including the wheel's bottom items, instead
// of assuming a safe rectangle around its centre.
static void CheckNotice(const Bytes &bare, const Bytes &stock) {
  Check(clean == stock, "stock notice reaches the clean preview unchanged");
  unsigned count = 0;
  for (size_t i = 0; i < stock.size(); i += 4) {
    if (!std::memcmp(&bare[i], &stock[i], 3)) continue;
    ++count;
    Check(!std::memcmp(&stock[i], &presented[i], 3), "controller occludes stock notice or wheel");
  }
  Check(count > 500, "non-empty notice");
  Check(Changed(stock, presented, 260, 72, 280, 200) == 0, "no second wheel in the centre");
}

static void StockControls(Path path) {
  Frame(path, false);
  Bytes bare = presented;
  Hd2d_ShowText("COLLECTED OBJECT");
  Frame(path, false);
  Bytes stock = presented;
  for (int theme = 0; theme < kTouchThemeCount; ++theme) {
    Mode(kTouchVisible, theme);
    Hd2d_ShowText("COLLECTED OBJECT");
    Frame(path, true);
    CheckNotice(bare, stock);
  }
  Hd2d_NoNotice();

  main_module_index = 9;
  link_item_bow = link_item_boomerang = link_item_bombs = link_item_mushroom = 1;
  link_item_hammer = link_item_ice_rod = link_item_fire_rod = link_item_hookshot = 1;
  hud_cur_item = 1;
  Hud_UpdateEquippedItem();
  QuickDraw_Step(0, [](uint8_t *, int) { Check(false, "fixture never equips"); });
  int binding = QuickDraw_Binding();
  Check(binding >= 0 && QuickDraw_Button(7, binding, true, 100, true), "physical binding");
  QuickDraw_Tick(350);
  Check(QuickDraw_View() && QuickDraw_View()->count == 8, "full stock wheel opened");
  Mode(kTouchDisabled);
  Frame(path, false);
  stock = presented;
  for (int theme = 0; theme < kTouchThemeCount; ++theme) {
    Mode(kTouchVisible, theme);
    Frame(path, true);
    CheckNotice(bare, stock);
  }
  QuickDraw_Disconnect(7);
  Frame(path, true);
  Check(clean == bare, "stock wheel retired");
  std::puts("PASS stock text and all eight physical wheel items preserved, one wheel only");
}

// A fallback consumes its shader. Run it last on each fresh context.
static void AdditionalModes(Path path, int theme) {
  Mode(kTouchDisabled, theme);
  Frame(path, false);
  Bytes baseline = presented;
  Mode(kTouchInvisible, theme);
  Hold();
  Frame(path, false);
  Check(presented == baseline, "filtered hidden output unchanged");
  Mode(kTouchVisible, theme);
  Frame(path, true);
  Hold();
  Frame(path, true);
  Mode(kTouchVisible, theme, true);
  Frame(path, true);
  Mode(kTouchVisible, theme, false, .34f);
  Frame(path, true);
}

static void OtherPaths(SDL_Window *window) {
  Hd2d_SetEnabled(false, true);
  g_hd2d_prefs.refine = 2;
  for (int theme = 0; theme < kTouchThemeCount; ++theme) {
    AdditionalModes(Flat, theme);
  }
  g_hd2d_prefs.refine = 0;
  g_config.linear_filtering = true;
  g_config.ignore_aspect_ratio = false;
  SDL_SetWindowSize(window, 400, 240);
  SDL_GL_GetDrawableSize(window, &width, &height);
  Check(width == 400 && height == 240, "fixture surface resized");
  Frame(Plain, true);
  GLint vp[4]{};
  glGetIntegerv(GL_VIEWPORT, vp);
  Check(vp[0] == 0 && vp[1] == 26 && vp[2] == 400 && vp[3] == 187, "letterbox viewport restored");
  g_config.shader = "fixture.glslp";
  for (int theme = 0; theme < kTouchThemeCount; ++theme) {
    Check(OpenGLRenderer_RecreateContext(), "recreate with two-pass shader");
    AdditionalModes(Shader, theme);
    for (int mode : {kTouchVisible, kTouchInvisible, kTouchDisabled}) {
      if (mode != kTouchVisible) Check(OpenGLRenderer_RecreateContext(), "restart shader after failure");
      Mode(mode, theme);
      if (mode == kTouchInvisible) Hold();
      fail_target = true;
      Frame(Fallback, mode == kTouchVisible);
      Frame(Plain, mode == kTouchVisible);
    }
  }
  g_config.shader = nullptr;
  Check(SDL_GL_CreateContext(window) != nullptr, "replacement context");
  GLuint sentinels[12];
  glGenTextures(12, sentinels);
  for (GLuint t : sentinels) glBindTexture(GL_TEXTURE_2D, t);
  Check(OpenGLRenderer_RecoverLostContext(window, true), "replacement context adopted");
  Mode(kTouchVisible);
  Frame(Plain, true);
  for (GLuint t : sentinels) Check(glIsTexture(t), "replacement texture ownership unaffected");
  glDeleteTextures(12, sentinels);
  std::puts("PASS flat filter, linear letterbox, custom GLSL, failed target fallback and context replacement");
}

int main(int argc, char **argv) {
  Check(argc == 5, "expected gl|gles, field.png, vault.png, scale");
  Check(std::filesystem::create_directory("saves"), "fresh scratch directory required");
  const bool es = std::strcmp(argv[1], "gles") == 0;
  capture = std::strcmp(argv[4], "3") == 0;
  int scale = capture ? 3 : 1;
  Check(SDL_Init(SDL_INIT_VIDEO) == 0, SDL_GetError());
  ZeldaInitialize();
  ParseConfigFile("/dev/null");
  g_config.ignore_aspect_ratio = true;
  g_hd2d_dev_tick = 90;  // identical camera and light phase for pixel comparisons
  g_hd2d_prefs.refine = 0;
  OpenGLRenderer_Create(&renderer, es);
  SDL_Window *window = SDL_CreateWindow("Touch presentation", 0, 0, 480 * scale, 225 * scale,
                                         SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
  Check(window && renderer.Initialize(window), SDL_GetError());
  SDL_GL_GetDrawableSize(window, &width, &height);
  Check(width == 480 * scale && height == 225 * scale, "requested drawable extent");
  const auto *version = reinterpret_cast<const char *>(glGetString(GL_VERSION));
  Check((std::strncmp(version, "OpenGL ES ", 10) == 0) == es, "requested GL profile");
  std::printf("Presentation %s %dx%d | %s\n", version, width, height, glGetString(GL_RENDERER));
  SetPicture(argv[2], false);
  Series(Plain, "classic-field");
  StockControls(Plain);
  SetPicture(argv[3], true);
  Series(HD, "hd-vault");
  StockControls(HD);
  OtherPaths(window);
  renderer.Destroy();
  Check(!SDL_GL_GetCurrentContext(), "renderer released");
  SDL_DestroyWindow(window);
  SDL_Quit();
  std::printf("PASS %s %u real swaps, one presentation boundary per frame\n", argv[1], swaps);
}
