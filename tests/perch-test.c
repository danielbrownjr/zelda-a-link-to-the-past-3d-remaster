// ROM-free desktop GL test. Give the real sprites a solid marker and count
// how much survives the scene's depth test. No game files or saves are used.
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include "third_party/gl_core/gl_core_3_1.h"
#include "src/util.h"
#include "hd2d/settings.h"
#include "hd2d/scene.c"  // capture actual OAM without loading a map

void OpenGLRenderer_Create(struct RendererFuncs *, bool);
static Hd2dScene scene;
static Hd2dStage stage;
static struct RendererFuncs renderer;
enum { W = 384, H = 288 };
const Hd2dScene *__wrap_Hd2dScene_Capture(void) { return &scene; }
const Hd2dStage *__wrap_Hd2dStage_Capture(void) { return &stage; }
int __wrap_Hd2dScene_Ahead(int *areas) { return 0; }

// Read the back buffer before a swap can discard it.
void __wrap_SDL_GL_SwapWindow(SDL_Window *window) {}

static void Require(bool ok, const char *what) {
  if (!ok) {
    fprintf(stderr, "perch test failed: %s\n", what);
    exit(1);
  }
}

enum { Plain, Tree, Cactus, Both };
static void Map(int model, int dx) {
  static uint16 blocks[4 * 4096];
  static int version;
  memset(&scene, 0, sizeof(scene));
  scene.w = scene.h = 64 + 2 * kHd2dMargin;
  scene.x0 = scene.y0 = -8 * kHd2dMargin;
  scene.view_x = scene.focus_x = 272;
  scene.view_y = scene.focus_y = 256;
  scene.iris = -1;
  scene.valid = true;
  scene.brightness = 1;
  scene.map_version = ++version;
  scene.vram = g_zenv.vram;
  scene.cgram = scene.full_colours = g_zenv.ppu->cgram;
  scene.bg_tile_addr = 0x2000;
  scene.blocks = blocks;
  for (int i = 0; i < scene.w * scene.h; i++) {
    int x = i % scene.w - kHd2dMargin, y = i / scene.w - kHd2dMargin;
    scene.from[i] = x < 0 || y < 0 ? -1 : y * 512 + x;
    scene.words[i] = 0x81;
  }
  // Tile signatures consumed by the production tree and prop builders.
  int t = (kHd2dMargin + 32) * scene.w + kHd2dMargin + 32 + dx / 8;
  if (model == Tree) {
    scene.words[t] = 0x2012;
    scene.words[t + 1] = 0x6012;
  } else if (model == Cactus || model == Both) {
    scene.attr[t] = 0x44;
    scene.words[t] = scene.words[t + 1] = 0x14f;
    scene.words[t + scene.w] = 0x15f;
    scene.words[t + 2 * scene.w] = 0x16d;
    if (model == Both) {  // a second, unrelated tree in front
      scene.words[t - scene.w + 2] = 0x2012;
      scene.words[t - scene.w + 3] = 0x6012;
    }
  }
}

static void Start(int bird, int y) {
  memset(g_ram, 0, sizeof(g_ram));
  main_module_index = 9;
  BG2HOFS_copy2 = BG2VOFS_copy2 = 144;
  sprite_type[0] = bird;
  SpritePrep_LoadProperties(0);
  sprite_state[0] = 9;
  Sprite_SetX(0, 256);
  Sprite_SetY(0, y);
  if (bird) SpritePrep_Vulture(0); else SpritePrep_Raven(0);
}

static void Tick(int dx) {
  link_x_coord = Sprite_GetX(0) + dx;
  link_y_coord = Sprite_GetY(0);
  frame_counter++;
  memset(bytewise_extended_oam, 0, 128);
  for (int i = 0; i < 128; i++) oam_buf[i].y = 0xf0;
  Oam_ResetRegionBases();
  Hd2d_BeginFrame();
  Sprite_ExecuteSingle(0);

}

// The control gives the very same OAM to a different owner during capture.
static int marker_row;
static int Visible(bool control) {
  int bird = sprite_type[0];
  if (control) sprite_type[0] = 0x41;
  scene.num_parts = scene.num_stones = scene.num_lights = 0;
  CaptureSprites(&scene, -1, 0);
  sprite_type[0] = bird;
  Require(scene.num_parts > 0, "sprite pieces");
  uint8 *frame;
  int pitch;
  Hd2d_SetEnabled(true, true);
  renderer.BeginDraw(256, 224, &frame, &pitch);
  Require(frame && pitch >= 1024, "frame buffer");
  memset(frame, 0, 224 * pitch);
  renderer.EndDraw();
  static uint8 pixels[W * H * 4];
  glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
  Require(Hd2d_IsOn(0) && glGetError() == GL_NO_ERROR, "HD-2D draw");
  int count = 0, rows = 0;
  for (int i = 0; i < W * H; i++) {
    const uint8 *c = pixels + i * 4;
    if (c[0] > c[1] + 60 && c[0] > c[2] + 60) count++, rows += i / W;
  }
  marker_row = count ? rows / count : -1;
  return count;
}

// Allow small variations in edge shading. An unchanged count alone could
// miss an actor moving up into empty sky.
static int failures;
static void Unchanged(int clear, const char *what) {
  int n = Visible(false);
  int row = marker_row;
  int ref = Visible(true);
  if (abs(n - ref) > clear / 50 || (ref >= clear / 50 && abs(row - marker_row) > 1)) {
    printf("changed control: %s\n", what);
    failures++;
  }
}

int __wrap_main(int argc, char **argv) {
  ZeldaInitialize();
  g_hd2d_prefs.season = g_hd2d_prefs.weather = 0;  // no snow over the marker
  SDL_setenv("FULL", "1", 1);  // replace whole synthetic maps, not incremental tile edits
  g_zenv.ppu->objTileAdr1 = 0x4000;
  g_zenv.ppu->objTileAdr2 = 0x5000;
  Require(SDL_Init(SDL_INIT_VIDEO) == 0, SDL_GetError());
  OpenGLRenderer_Create(&renderer, false);
  SDL_Window *win = SDL_CreateWindow("Perches", 0, 0, W, H, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
  Require(win && renderer.Initialize(win), SDL_GetError());
  printf("%s, %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  for (int i = 0; i < 16; i++) {
    g_zenv.ppu->cgram[16 * i + 1] = 21 << 5;
    g_zenv.ppu->cgram[16 * i + 2] = 31;
  }
  for (int t = 0x2000; t < 0x6000; t += 16)
    for (int j = 0; j < 8; j++) g_zenv.vram[t + j] = t < 0x4000 ? 0xff : 0xff00;

  for (int angle = 41; angle <= 55; angle += 14) {
    g_hd2d_prefs.out_angle = angle - kHd2dAngle_Usual;
    for (int bird = 0; bird <= 1; bird++) {
      int side = angle == 41 ? -1 : 1;
      Map(Plain, 0);
      Start(bird, 256);
      Tick(side * 90);
      Visible(false);  // warm up
      int clear = Visible(false);
      Require(clear > 0, "open ground");
      Unchanged(clear, "unobstructed bird");
      // The feet can meet the top edge of the cactus, or the side of
      // the crown. Also cover the next snapped spawn on the same side.
      for (int pos = 0; pos < (bird ? 2 : 3); pos++) {
        Map(bird ? Cactus : Tree, 0);
        const int rise = !pos ? 0 : (!bird && pos == 1) ? 24 : 16;
        Start(bird, 256 - rise);
        if (pos && !bird) Sprite_SetX(0, 272);
        Tick(side * 90);
        int hidden = Visible(true);
        if (!pos) Require(hidden * 10 < clear * 9, "foreground cover");
        int duration = bird ? 16 : 24;
        if (bird) sprite_subtype2[0] = 158;  // just before the natural 160-tick trigger
        for (int age = -1; age <= duration; age++) {
          Tick(side * (age < 0 ? 90 : 70));
          Require(sprite_state[0] == 9, "active bird");
          if (age < 0) Require(!sprite_ai_state[0], "waiting");
          else if (age < duration)
            Require(sprite_ai_state[0] == 1 && sprite_delay_main[0] == duration - age && sprite_z[0] == age, "takeoff");
          else Require(sprite_ai_state[0] == (bird ? 1 : 2) && sprite_z[0] == (bird ? 15 : 24), "flight");
          int cue = Visible(false);
          Require(scene.num_parts == bird + 1, "full body");
          printf("angle=%d bird=%d pos=%d age=%d clear=%d control=%d visible=%d\n", angle, bird, pos, age, clear, hidden, cue);
          if (age <= 4 && cue * 10 < clear * 9) failures++;
          if (age == duration) Unchanged(clear, "released in flight");
        }
      }
      for (int y = 208; y <= 288; y += 80) {
        Start(bird, y);
        Tick(90);
        Unchanged(clear, "off the supporting rows");
      }
      Start(bird, 256);
      Tick(90);
      Sprite_SetX(0, 288);  // the slot changed after drawing
      Unchanged(clear, "mismatched position");
      Sprite_SetX(0, 256);
      Sprite_SetY(0, 288);
      Unchanged(clear, "mismatched row");
      Sprite_SetY(0, 256);
      for (int i = 0; i < 128; i++)
        if (oam_buf[i].y != 0xf0 && oam_buf[i].charnum != 0x6c) oam_buf[i].charnum = 0x44;
      Unchanged(clear, "unrelated drawing");
      Start(bird, 256);
      Tick(90);
      sprite_state[0] = 0;
      Unchanged(clear, "released slot");
      for (int state = 11; state >= 6; state -= 5) {
        Start(bird, 256);
        sprite_state[0] = state;
        sprite_delay_main[0] = state == 11 ? 64 : 15;
        sprite_stunned[0] = 32;
        Tick(90);
        int n = Visible(false);
        printf("angle=%d bird=%d state=%d visible=%d\n", angle, bird, state, n);
        if (n * 10 < clear * 9) failures++;
      }
      Map(Plain, 0);
      Start(bird, 256);
      Tick(90);
      Unchanged(clear, "support removed");
      Map(bird ? Tree : Cactus, 0);
      Start(bird, 256);
      Tick(90);
      Unchanged(clear, "wrong support");
      Map(bird ? Cactus : Tree, bird ? 8 : 16);
      Unchanged(clear, "adjacent column");
      if (bird) {
        Map(Both, 0);
        int covered = Visible(false);
        printf("angle=%d second tree visible=%d\n", angle, covered);
        Require(covered * 10 < clear * 9, "separate foreground tree");
      }
    }
  }
  // A disappearing half must not change the projection of the other.
  g_hd2d_prefs.out_angle = 0;
  g_zenv.ppu->extraLeftRight = 0;
  Map(Cactus, 0);
  int last = -1;
  for (int x = 236; x <= 256; x += 2) {
    Start(1, 256);
    BG2HOFS_copy2 = 256 - x;
    scene.view_x = scene.focus_x = BG2HOFS_copy2 + 128;
    Tick(90);
    int n = Visible(false), row = marker_row;
    Require(scene.num_parts == (x < 248 ? 2 : 1), "wing culling");
    int ref = Visible(true);
    printf("edge=%d parts=%d visible=%d control=%d row=%d\n", x, scene.num_parts, n, ref, row);
    if (n < ref || row < 0 || (last >= 0 && abs(last - row) > 2)) failures++;
    last = row;
  }
  renderer.Destroy();
  SDL_DestroyWindow(win);
  SDL_Quit();
  printf("perch failures: %d\n", failures);
  return failures != 0;
}
