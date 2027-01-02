// Offscreen GLES. Reuse the 01B GL resource, upload and allocation probes.
// Send real bridge packets through the shared Quick Draw and HUD code.
#define main OriginalOverlayProbe
#include "touch-overlay.c"
#undef main
#include "src/config.h"
#include "src/quick_draw.h"
#include "src/hud.h"
#include "src/variables.h"

// Snapshots of TouchGeometry.solve with default presets at mdpi, zero
// insets and a 64x48 Menu centered just below the HUD. Mirror for lefties.
static const TouchLayout layouts[] = {
  {568, 320, 10, {
    {kTouchMovement,104,223,168,168}, {4,157,110,96,48}, {5,411,110,96,48},
    {6,530,228,56,56}, {7,469,289,56,56}, {8,469,167,56,56}, {9,408,228,56,56},
    {10,66,110,76,48}, {11,502,110,76,48}, {kTouchQD,408,167,56,56}}},
  {800, 375, 10, {
    {kTouchMovement,119,254,168,168}, {4,210,137,96,48}, {5,590,137,96,48},
    {6,742,255,56,56}, {7,681,316,56,56}, {8,681,194,56,56}, {9,620,255,56,56},
    {10,119,137,76,48}, {11,681,137,76,48}, {kTouchQD,620,194,56,56}}},
  {1280, 800, 10, {
    {kTouchMovement,143,645,210,210}, {4,255.5,496,120,60}, {5,1024.5,491,120,60},
    {6,1212,645,70,70}, {7,1137,720,70,70}, {8,1137,570,70,70}, {9,1062,645,70,70},
    {10,143,496,95,60}, {11,1137,491,95,60}, {kTouchQD,1062,570,70,70}}}
};
static const float wheels[][4] = {{438.25,167,48,-1}, {620,194,54,-1}, {1062,570,60,-1}};

static TouchSnapshot config;
static const char *out, *scenes;
static uint64_t token;
static int ms, w, h;
static bool moving;

static void Patch(uint8 *p, int n) {
  assert(p >= g_ram && n > 0 && p + n <= g_ram + sizeof(g_ram));
}

static void Install(int kind, bool left, int mode, int theme, bool tap) {
  TouchLayout layout = layouts[kind];
  config = (TouchSnapshot){.mode = mode, .theme = theme, .analog = tap, .tap_select = tap,
                           .opacity = .88f, .groups = {1,1,1,1}, .density = 1};
  memcpy(config.wheel, wheels[kind], sizeof(config.wheel));
  if (left) {
    for (int i = 0; i < layout.count; ++i) layout.targets[i].x = layout.width - layout.targets[i].x;
    config.wheel[0] = layout.width - config.wheel[0];
    config.wheel[3] = 1;
  }
  config.layout = layout;
  w = layout.width;
  h = layout.height;
  TouchSession_Publish(&config);
  TouchSession_Frame(true);
  assert(!TouchQuick_Held() && view.mode == mode);
  assert(!TouchOverlay_Present(es, w, h, false));
  ms = 5000;
  moving = false;
  token = TouchBridge_Begin(w, h, ms);
  assert(!!token == (mode != kTouchDisabled));
}

static void Post(int action, int id, float x, float y) {
  const TouchTarget *pad = config.layout.targets;
  TouchPacket p = {.device = 5, .action = action, .changed = id, .count = 1,
                   .points = {{id, x, y}, {3, pad->x + 44, pad->y - 44}}};
  if (moving) {
    p.count = 2;
    if (action == kTouchDown) p.action = kTouchPointerDown;
    if (action == kTouchUp) p.action = kTouchPointerUp;
  }
  ms += 12;
  assert(TouchBridge_Post(token, ms, &p));
  SDL_Event event;
  assert(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_USEREVENT, SDL_LASTEVENT) == 1);
  assert(TouchBridge_Event(&event));
  if (id == 3) moving = true;
  if (moving) assert(TouchBridge_View()->stream.movement && !(TouchBridge_Peek() & ~0xf0));
}

static void Open(bool move) {
  const TouchTarget *t = config.layout.targets;
  if (move && !moving) Post(kTouchDown, 3, t->x + 44, t->y - 44);
  Post(kTouchDown, 5, t[9].x, t[9].y);
  assert(TouchQuick_Held() && !TouchQuick_Modal());
  if (!config.tap_select) ms += kQuickHoldMs;
  Post(config.tap_select ? kTouchUp : kTouchMove, 5, t[9].x, t[9].y);
  const TouchQuickView *q = TouchQuick_View();
  assert(q && q->latched == config.tap_select && q->hot == -1 && !QuickDraw_View());
}

static void Cell(int action, float col, float row) {
  float *a = config.wheel;
  Post(action, 5, a[0] + col * a[2], a[1] + row * a[2]);
}

static void Backdrop(int width, int height) {
  int x, y, components;
  char path[2048];
  int n = snprintf(path, sizeof(path), "%s/%s.png", scenes, config.tap_select ? "vault" : "field");
  assert(n > 0 && (size_t)n < sizeof(path));
  unsigned char *p = stbi_load(path, &x, &y, &components, 4);
  assert(p && x == 480 && y == 270);
  GLuint tex, fb;
  real_textures(1, &tex);
  glBindTexture(GL_TEXTURE_2D, tex);
  real_image(GL_TEXTURE_2D, 0, GL_RGBA8, x, y, 0, GL_RGBA, GL_UNSIGNED_BYTE, p);
  stbi_image_free(p);
  glGenFramebuffers(1, &fb);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, fb);
  glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
  assert(glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
  int dx = (int)fmaxf(0, (x - y * (float)width / height) / 2);
  int dy = (int)fmaxf(0, (y - x * (float)height / width) / 2);
  glBlitFramebuffer(dx, dy, x - dx, y - dy, 0, height, width, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
  glDeleteFramebuffers(1, &fb);
  real_delete(1, &tex);
  assert(!glGetError());
}

// Read back the actual final pass, before swap. No edits or overlays on the CPU.
static unsigned Capture(const char *name) {
  int width = w * 2, height = h * 2;
  Backdrop(width, height);
  unsigned before = draws;
  bool visible = config.mode == kTouchVisible || TouchQuick_Modal();
  State pre = {0}, post = {0};
  Save(&pre);
  Restore(&pre, false);
  assert(!TouchOverlay_Present(es, width, height, false));
  Save(&post);
  Restore(&post, false);
  assert(!memcmp(&pre, &post, sizeof(pre)));
  assert(draws == before + visible && batch.count < kQuads);
  size_t bytes = (size_t)width * height * 4;
  unsigned char *pixels = malloc(bytes);
  assert(pixels);
  glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
  assert(!glGetError());
  unsigned hash = Check(pixels, bytes);
  printf("READBACK %s-%s %dx%d rgba_fnv=%08x draws=%u quads=%u\n",
         kTouchAtlasNames[config.theme], name, width, height, hash, draws - before, visible ? batch.count : 0);
  if (*out) {
    char path[2048];
    int n = snprintf(path, sizeof(path), "%s/%s-%s.ppm", out, kTouchAtlasNames[config.theme], name);
    assert(n > 0 && (size_t)n < sizeof(path));
    FILE *file = fopen(path, "wbx");
    assert(file && fprintf(file, "P6\n%d %d\n255\n", width, height) > 0);
    for (int y = height - 1; y >= 0; y--) {
      unsigned char *row = pixels + 4 * y * width;
      for (int x = 0; x < width; x++) for (int i = 0; i < 3; i++) row[3*x+i] = row[4*x+i];
      assert(fwrite(row, 3, width, file) == (size_t)width);
    }
    assert(!fclose(file));
  }
  free(pixels);
  return hash;
}

static void TimePass(const char *label, int n, unsigned expected) {
  static uint64_t samples[10000];
  for (int i = 0; i < 40; ++i) assert(!TouchOverlay_Present(es, w, h, false));
  glFinish();
  uploads = allocations = draws = 0;
  measure = true;
  for (int i = 0; i < n; ++i) {
    uint64_t start = Ns();
    assert(!TouchOverlay_Present(es, w, h, false));
    samples[i] = Ns() - start;
  }
  measure = false;
  glFinish();
  assert(!glGetError() && !uploads && !allocations && draws == n * expected);
  qsort(samples, n, sizeof(*samples), Compare);
  printf("BUDGET gles %s samples=%d thread_p50_ns=%llu thread_p95_ns=%llu allocations=%u "
         "uploads=%u draws=%u geometry_bytes=%zu gpu_bytes=%zu\n",
         label, n, (unsigned long long)samples[n/2], (unsigned long long)samples[n*95/100-1],
         allocations, uploads, draws, 2 * sizeof(Batch) + 2 * kIndexBytes,
         (size_t)kPage*kPage*4 + kVertexBytes + kIndexBytes);
}

static void Scenarios(int samples) {
  memset(g_ram, 0, sizeof(g_ram));
  main_module_index = 9;
  memset(&link_item_bow, 1, 20);
  memcpy(link_bottle_info, (uint8[]){3,4,6,8}, 4);
  hud_cur_item = 1;
  QuickDraw_Step(0, Patch);
  hud_cur_item = 2;
  QuickDraw_Step(0, Patch);
  assert(TouchQuick_Available());

  unsigned last = 0;
  for (int theme = 0; theme < 4; ++theme) {
    Install(1, false, kTouchVisible, theme, false);
    unsigned normal = Capture("qd");
    assert(normal != last);
    last = normal;
    if (!theme) {
      const TouchTarget *pad = config.layout.targets;
      Post(kTouchDown, 3, pad->x + 44, pad->y - 44);
      TimePass("movement-normal", samples, 1);
    }
    Open(true);
    unsigned neutral = Capture("movement-hold");
    Cell(kTouchMove, 1, 0);
    assert(TouchQuick_View()->hot == 2);
    unsigned chosen = Capture("gesture");
    assert(chosen != neutral && chosen != normal);
    Cell(kTouchMove, .35f, 0);
    assert(TouchQuick_View()->hot == 2);
    assert(Capture("sticky") == chosen);
    if (!theme) TimePass("movement-wheel", samples, 1);
    Cell(kTouchUp, .35f, 0);
    QuickDraw_Step(TouchBridge_Sample(0), Patch);
    assert(!TouchQuick_Modal() && Hud_QuickItem() == 3);

    Install(1, true, kTouchVisible, theme, true);
    Open(false);
    unsigned first = Capture("left-tap");
    for (int i = 1; i <= 2; ++i) {
      Cell(kTouchDown, 2, 1);
      assert(TouchQuick_View()->pressed == kWheelNext);
      Cell(kTouchUp, 2, 1);
      assert(TouchQuick_View()->page == i && TouchQuick_View()->hot == -1);
      assert(Capture(i == 1 ? "left-page-2" : "left-page-3") != first);
    }
    Cell(kTouchDown, 0, 1);
    assert(TouchQuick_View()->hot == 4 && !strcmp(TouchQuick_View()->labels[4], "2 GREEN"));
    Capture("left-bottle");
    Cell(kTouchUp, 0, 1);
    QuickDraw_Step(0, Patch);
    assert(!TouchQuick_Modal() && Hud_QuickItem() == kHudItem_Bottle2);
  }

  Install(0, false, kTouchVisible, kTouchMoonlit, true);
  Open(false);
  Cell(kTouchDown, 0, -1);
  assert(TouchQuick_View()->hot == 0);
  Capture("compact-tap");
  Install(0, true, kTouchVisible, kTouchClear, false);
  Open(false);
  Cell(kTouchMove, -1, 0);
  assert(TouchQuick_View()->hot == 6);
  Capture("compact-left-slide");
  Cell(kTouchMove, 2, 1);
  assert(TouchQuick_View()->pressed == kWheelNext && TouchQuick_View()->hot == -1);
  Capture("compact-left-page-press");
  Cell(kTouchUp, 2, 1);
  assert(TouchQuick_View()->latched && TouchQuick_View()->page == 1);
  Capture("compact-left-page-release");
  Cell(kTouchDown, 0, 0);
  assert(TouchQuick_View()->pressed == kWheelCancel);
  Capture("compact-left-cancel");
  Cell(kTouchUp, 0, 0);
  assert(!TouchQuick_Modal());

  Install(2, true, kTouchVisible, kTouchWoodland, false);
  Open(true);
  Cell(kTouchMove, -1, -1);
  assert(TouchQuick_View()->hot == 7);
  Capture("tablet-left-slide");

  Install(1, false, kTouchDisabled, kTouchRoyal, true);
  unsigned off = Capture("disabled");
  TimePass("disabled", samples, 0);
  Install(1, false, kTouchInvisible, kTouchRoyal, true);
  assert(Capture("invisible") == off);
  TimePass("invisible", samples, 0);
  Open(true);
  Cell(kTouchDown, 0, -1);
  unsigned transient = Capture("invisible-choice");
  assert(transient != off && page.theme == kTouchClear);
  Cell(kTouchUp, 0, -1);
  QuickDraw_Step(TouchBridge_Sample(0), Patch);
  assert(Hud_QuickItem() == 1 && Capture("invisible-closed") == off);
  unsigned before = uploads;
  Install(1, false, kTouchInvisible, kTouchRoyal, true);
  Open(false);
  Cell(kTouchDown, 0, -1);
  assert(Capture("invisible-no-movement") == transient && uploads == before);
  Install(1, false, kTouchVisible, kTouchMoonlit, true);
  memset(&link_item_bow, 0, 20);
  memset(link_bottle_info, 0, 4);
  QuickDraw_Step(0, Patch);
  Open(false);
  assert(!TouchQuick_View()->count && !TouchQuick_View()->swap);
  Capture("empty");
  puts("PASS real contacts, all themes, movement, sticky aim, tap, pages, bottles, mirrored, Invisible and Disabled");
}

int main(int argc, char **argv) {
  assert(argc == 4);
  scenes = argv[1];
  out = argv[3];
  int samples = atoi(argv[2]);
  assert(samples >= 100 && samples <= 10000);
  setbuf(stdout, NULL);
  es = true;
  assert(!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS));
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
  SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
  window = SDL_CreateWindow("wheel", 0, 0, 2560, 1600, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
  assert(window);
  SDL_GLContext context = Context();
  printf("Profile %s · %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
  ParseConfigFile("/dev/null");
  Scenarios(samples);

  SDL_GLContext replacement = Context();
  TouchOverlay_Release(false);
  assert(!page.texture && !page.vao && !TouchQuick_Held() && !TouchBridge_View());
  SDL_GL_DeleteContext(context);
  created = deleted = 0;
  Install(1, false, kTouchVisible, kTouchRoyal, true);
  Open(false);
  Capture("restored");
  assert(created == 1);
  fail_buffer = true;
  assert(TouchOverlay_Configure(kTouchVisible, kTouchClear, true, 1));
  Present(0);
  assert(view.mode == kTouchDisabled && !TouchQuick_Held() && !TouchBridge_View() && created == deleted);
  TouchOverlay_Release(true);
  SDL_GL_DeleteContext(replacement);
  SDL_DestroyWindow(window);
  SDL_Quit();
  puts("PASS context replacement, ownership retirement and failed GL allocation");
}
