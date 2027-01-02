// ROM-free Classic overworld test. Adjacent areas share a tile index but can
// require different graphics or colours. Exercise both real PPU renderers.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/assets.h"
#include "src/zelda_rtl.h"
#include "src/variables.h"
#include "src/features.h"
#include "src/overworld.h"
#include "src/load_gfx.h"
#include "src/messaging.h"
#include "hd2d/scene.h"
#include "snes/ppu.h"
#include "snes/snes_regs.h"

enum { West = 0x30, East = 0x32, North = 0x28, Tile = 0xc0 };
enum { Shared, Sheet, Palette, Animated };
enum { Native, Local, Horizontal, Vertical, Unaligned, Overlay, Math, Mosaic, Winter, Mirror, Fade,
       MountainY, MountainX, Pyramid, Filters };
static const char *const cases[] = {
  "native", "local", "east-west", "north-south", "unaligned", "overlay", "math", "mosaic", "winter", "mirror", "fade",
  "03/13", "02/03", "5a/5b", "30/32"
};
static uint8 sizes[128], themes[128], colours[128], ram[sizeof(g_ram)];
static uint16 words[8], vram[0x8000];
static uint32 pixels[224][256];
static int left, top, tile, variant, bad_words, frames, failures;

static void Require(int ok, const char *why) {
  if (!ok) { fprintf(stderr, "FAIL %s\n", why); exit(2); }
}

// Synthetic asset loaders. Mirrored words distinguish the map owners even
// when the solid backgrounds use identical graphics.
static int Mirrored(int area) {
  return area != West && area != 3 && area != 0x5a;
}
static void Map(uint16 *dst, int area) {
  Require(area == West || area == East || area == North || area == 2 || area == 3 ||
          area == 0x13 || area == 0x5a || area == 0x5b, "unexpected area");
  for (int i = 0; i < 64 * 64; i++) dst[i] = Mirrored(area);
}
void __wrap_Overworld_DecompressAndDrawAllQuadrants(void) { Map(dung_bg2, overworld_screen_index); }
void __wrap_Overworld_DecompressAndDrawOneQuadrant(uint16 *dst, int area) { Map(dst, area); }
void __wrap_Overworld_HandleOverlaysAndBombDoors(void) {}
void __wrap_OverworldLoadScreensPaletteSet(void) {
  aux_palette_buffer[35] = overworld_screen_index == 3 ? 31 << 10 : 31;
}
void __wrap_Palette_SetOwBgColor(void) { aux_palette_buffer[0] = Palette_GetOwBgColor(); }
void __wrap_Overworld_LoadPalettes(uint8 bg, uint8 spr) {
  (void)spr;
  aux_palette_buffer[1] = bg ? 31 << 5 : 31;
  aux_palette_buffer[2] = 31 << 5;
  aux_palette_buffer[33] = bg ? 31 << 5 : 31;
}
void __wrap_InitializeTilesets(void) {
  for (int i = 0; i < 8; i++) {
    uint16 *v = &g_zenv.vram[0x2000 + Tile * 16 + i];
    v[0] = aux_tile_theme_index ? 0xff00 : 0x00ff;
    v[16] = 0x0f0f;  // four transparent pixels, then four using main colour 3
    v[32] = 0x000f;  // likewise with auxiliary colour 1
  }
}
void __wrap_DecompressAnimatedOverworldTiles(uint8 a) {
  (void)a;
  // Deliberately different from the current animation frame in VRAM.
  memset(&g_ram[0x9000 + 0x1680], 0, kHd2dMovingTiles * 32);
}

static int Other(int x, int y) {
  if (variant == MountainY) return y >= 1024;
  if (variant == MountainX) return x < 1536;
  if (variant == Pyramid) return x >= 1536;
  return variant == Vertical ? y < 3072 : x >= 1024;
}

// Observe the scratch tilemap before the real PPU consumes it.
void __real_PpuBeginDrawing(Ppu *, uint8 *, size_t, uint32);
void __wrap_PpuBeginDrawing(Ppu *p, uint8 *dst, size_t pitch, uint32 flags) {
  for (int y = (top + 1) & ~7; y <= top + 224; y += 8)
    for (int x = left & ~7; x < left + 256; x += 8) {
      int quadrant = (x >> 8 & 1) + 2 * (y >> 8 & 1);
      int pos = quadrant * 1024 + (y >> 3 & 31) * 32 + (x >> 3 & 31);
      bad_words += p->vram[pos] != (tile | (Other(x, y) ? 0x4000 : 0));
    }
  __real_PpuBeginDrawing(p, dst, pitch, flags);
}

static void SetView(int owner) {
  for (int i = 0; i < 8; i++) words[i] = tile | (i >= 4 ? 0x4000 : 0);
  memset(g_ram, 0, sizeof(g_ram));
  Ppu *p = g_zenv.ppu;
  ppu_reset(p);
  p->extraLeftRight = 0;
  main_module_index = 9;
  overworld_screen_index = overworld_area_index = owner;
  savegame_is_darkworld = owner & 0x40;
  enhanced_features0 = variant == Native ? 0 : kFeatures0_SeamlessWorld;
  if (variant == Winter) enhanced_features0 |= kFeatures0_Winter;
  Overworld_LoadGFXAndScreenSize();
  Require(aux_tile_theme_index == themes[owner], "resident theme");
  Map(dung_bg2, owner);
  BG2HOFS_copy2 = BG2HOFS_copy = left;
  BG2VOFS_copy2 = BG2VOFS_copy = top;
  zelda_ppu_write(BGMODE, 9);
  zelda_ppu_write(BG2SC, 3);
  zelda_ppu_write(BG12NBA, 0x20);
  zelda_ppu_write(TM, 2);
  zelda_ppu_write(INIDISP, 15);
  zelda_ppu_write(BG2HOFS, (uint8)left);
  zelda_ppu_write(BG2HOFS, left >> 8);
  zelda_ppu_write(BG2VOFS, (uint8)top);
  zelda_ppu_write(BG2VOFS, top >> 8);
  __wrap_InitializeTilesets();
  __wrap_OverworldLoadScreensPaletteSet();
  __wrap_Overworld_LoadPalettes(colours[owner], 0);
  memcpy(p->cgram, aux_palette_buffer, 128 * sizeof(uint16));
  for (int i = 0; i < 8; i++) p->vram[0x2000 + kHd2dMovingTile * 16 + i] = 0xff00;
}

static void Draw(int renderer) {
  Ppu *p = g_zenv.ppu;
  memcpy(ram, g_ram, sizeof(ram));
  memcpy(vram, p->vram, sizeof(vram));
  memset(pixels, 0, sizeof(pixels));
  bad_words = 0;
  ZeldaDrawPpuFrame((uint8 *)pixels, sizeof(pixels[0]), renderer ? kPpuRenderFlags_NewRenderer : 0);
  Require(!memcmp(ram, g_ram, sizeof(ram)), "RAM changed");
  Require(!memcmp(vram, p->vram, sizeof(vram)), "live VRAM changed");
  frames++;
}

static void Frame(int owner, int kind, int renderer) {
  left = variant <= Local ? (owner == West ? 768 : 1024) : 896;
  if (variant == Unaligned) left = owner == West ? 814 : 921;
  if (variant == Vertical) left = 128;
  top = variant == Vertical ? 2959 : 3200;
  tile = kind == Animated ? kHd2dMovingTile : Tile;
  themes[East] = themes[North] = kind == Sheet || kind == Animated;
  colours[East] = colours[North] = kind == Palette;
  SetView(owner);
  Ppu *p = g_zenv.ppu;
  if (variant == Native)
    for (int i = 0; i < 4096; i++) p->vram[i] = tile | (owner == East ? 0x4000 : 0);
  if (variant == Overlay) {  // BG1 covers alternate tiles using resident colour 1.
    zelda_ppu_write(BG1SC, 0x10);
    zelda_ppu_write(BG12NBA, 0x24);
    zelda_ppu_write(TM, 3);
    for (int i = 0; i < 8; i++) p->vram[0x4010 + i] = 0x00ff;
    for (int i = 0; i < 1024; i++) p->vram[0x1000 + i] = 0x2000 | (i & 1);
  }
  if (variant == Math) {  // Add BG2 to a black backdrop via the subscreen.
    zelda_ppu_write(TM, 0);
    zelda_ppu_write(TS, 2);
    zelda_ppu_write(CGWSEL, 2);
    zelda_ppu_write(CGADSUB, 0x20);
  }
  if (variant == Mosaic) zelda_ppu_write(MOSAIC, 0x32);
  if (variant == Mirror || variant == Fade) {
    // The palette filter owns all visible colours. In a mirror the world
    // bit has flipped, but the tilemap still belongs to the outgoing world.
    submodule_index = variant == Mirror ? 35 : 23;
    subsubmodule_index = 2;
    if (variant == Mirror) {
      overworld_screen_index |= 0x40;
      themes[overworld_screen_index] = themes[owner == West ? East : West];
    }
    for (int i = 0; i < 128; i++) p->cgram[i] = variant == Mirror ? 0x7fff : 0;
    p->cgram[0] = variant == Mirror ? 0 : 0x7fff;
  }

  Draw(renderer);
  int local = 0, foreign = 0;
  for (int y = 0; y < 224; y++) for (int x = 0; x < 256; x++) {
    int other = Other(left + x, top + y + 1), covered = variant == Overlay && (x & 8);
    int green = covered ? colours[owner] : kind == Animated || (other && kind != Shared);
    int expected = green ? 0x00ff00 : 0xff0000;
    if (variant == Mirror || variant == Fade) expected = variant == Mirror ? 0xffffff : 0;
    if ((pixels[y][x] & 0xffffff) != expected) {
      if (covered || other == (owner != West)) local++;
      else foreign++;
    }
  }
  if (local || foreign || bad_words) {
    fprintf(stderr, "%s ppu=%s area=%02x kind=%d wrong words=%d local=%d foreign=%d\n",
            cases[variant], renderer ? "new" : "legacy", owner, kind, bad_words, local, foreign);
    failures++;
  }
}

enum { Normal, Window, Tint, Outgoing, Death, Prayer, Whirlpool, Isolate, Warp, Resumed };
static const char *const effects[] = {
  "normal", "window", "tint", "outgoing", "death", "prayer", "whirlpool", "isolate", "warp", "resumed"
};

// Drive the actual palette phases. Hold the camera at the boundary independently
// of the script, with the filtered CGRAM the PPU would receive from the NMI.
static void Filter(int effect, int end) {
  int steps = end ? 31 : 16;
  int source = main_palette_buffer[33];
  int target = 0;
  if (effect == Death) {
    main_module_index = 18, submodule_index = 3;
    memset(aux_palette_buffer + 32, 0, 96 * sizeof(uint16));
    for (int i = 0; i < steps + end; i++) PaletteFilter_RestoreBGSubstractiveStrict();
    main_palette_buffer[0] = main_palette_buffer[32];
  } else if (effect == Prayer) {
    main_module_index = 14, saved_module_for_menu = 9, submodule_index = 5;
    Module0E_05_DesertPrayer();  // initialize
    for (int i = 0; i < steps; i++) Module0E_05_DesertPrayer();
  } else if (effect == Warp) {
    main_module_index = 21, submodule_index = 2, overworld_map_state = 8;
    PaletteFilter_InitializeWhiteFilter();
    main_palette_buffer[0] = main_palette_buffer[32] = target = 0x7fff;
    for (int i = 0; i < steps; i++) PaletteFilter_BlindingWhite();
    HDMAEN_copy = 0;  // test colour ownership independently of wave displacement
  } else {
    submodule_index = 46, frame_counter = 1;
    Module09_2E_Whirlpool();  // initialize
    int count = steps + (effect == Isolate ? 31 : 0);
    for (int i = 0; i < count; i++) Module09_2E_Whirlpool();
    target = effect == Isolate ? 0x7c00 : (source | 0x7c00);
    if (effect == Resumed) submodule_index = subsubmodule_index = 0;  // live colours outlast the state
  }
  Require(main_palette_buffer[33] != source, "filter did not run");
  Require((main_palette_buffer[33] == target) == end, "filter endpoint");
}

static int RGB(int c) {
  int r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
  return ((r * 8 + r / 4) << 16) | ((g * 8 + g / 4) << 8) | (b * 8 + b / 4);
}

static void Boundary(int owner, int effect, int end, int renderer) {
  // The mountain pair shares both auxiliary indices. The pyramid pair even
  // shares the main palette, differing only in backdrop.
  left = variant == MountainY ? 1603 : variant == Filters ? 893 : 1397;
  top = variant == MountainY ? 911 : variant == MountainX ? 130 : variant == Pyramid ? 1600 : 3200;
  tile = (Tile + (variant == Filters ? 2 : 1)) | (2 << 10);
  SetView(owner);
  Overworld_SetFixedColAndScroll();
  memcpy(main_palette_buffer, aux_palette_buffer, 512);
  if (effect == Window) {
    zelda_ppu_write(W12SEL, 0x20);
    zelda_ppu_write(WH0, 47);
    zelda_ppu_write(WH1, 185);
    zelda_ppu_write(TMW, 2);
  } else if (effect == Outgoing) {
    submodule_index = 35, subsubmodule_index = 2;
    overworld_screen_index ^= 0x40;
  } else if (effect >= Death) {
    Filter(effect, end);
  }
  if (effect == Tint || effect == Resumed) {
    zelda_ppu_write(COLDATA, 0x82);
    zelda_ppu_write(CGADSUB, 0x22);  // add two blue levels to BG2 and backdrop
  }
  memcpy(g_zenv.ppu->cgram, main_palette_buffer, 512);
  Draw(renderer);
  int wrong[2] = {0};
  for (int y = 0; y < 224; y++) for (int x = 0; x < 256; x++) {
    int other = Other(left + x, top + y + 1);
    bool opaque = !!((left + x) & 4) != other;
    bool masked = effect == Window && x >= 47 && x <= 185;
    int c = main_palette_buffer[!opaque || masked ? 0 : variant == Filters ? 33 : 35];
    if (!masked && effect < Outgoing) {
      if (variant == Pyramid) c = opaque ? 31 : other ? 0 : 0x2a32;
      else c = other ? (opaque ? 31 : 0x2669) : (opaque ? 31 << 10 : 0);
    }
    if (effect == Tint || effect == Resumed) c = (c & 1023) | (IntMin((c >> 10) + 2, 31) << 10);
    wrong[other != Mirrored(owner)] += (pixels[y][x] & 0xffffff) != RGB(c);
  }
  if (wrong[0] || wrong[1] || bad_words) {
    fprintf(stderr, "%s ppu=%s area=%02x effect=%s end=%d wrong words=%d local=%d foreign=%d\n",
            cases[variant], renderer ? "new" : "legacy", owner, effects[effect], end, bad_words, wrong[0], wrong[1]);
    failures++;
  }
}

int main(void) {
  ZeldaInitialize();
  sizes[East] = sizes[North] = sizes[2] = sizes[0x13] = sizes[0x1a] = 1;
  g_asset_ptrs[70] = (uint8 *)words;
  g_asset_sizes[70] = sizeof(words);
  g_asset_ptrs[107] = sizes;
  g_asset_ptrs[108] = themes;
  g_asset_ptrs[109] = colours;
  g_asset_sizes[107] = g_asset_sizes[108] = g_asset_sizes[109] = sizeof(themes);
  for (int renderer = 0; renderer <= 1; renderer++)
    for (int kind = Shared; kind <= Animated; kind++)
      for (variant = Native; variant <= Fade; variant++) {
        Frame(West, kind, renderer);
        Frame(variant == Vertical ? North : East, kind, renderer);
      }
  themes[East] = 0;
  colours[East] = 1;
  for (int renderer = 0; renderer <= 1; renderer++) {
    for (variant = MountainY; variant <= Pyramid; variant++)
      for (int effect = Normal; effect <= Outgoing; effect++) {
        Boundary(variant == Pyramid ? 0x5a : 3, effect, 0, renderer);
        Boundary(variant == Pyramid ? 0x5b : variant == MountainY ? 0x13 : 2, effect, 0, renderer);
      }
    variant = Filters;
    for (int effect = Death; effect <= Resumed; effect++)
      for (int end = 0; end <= 1; end++) {
        Boundary(West, effect, end, renderer);
        Boundary(East, effect, end, renderer);
      }
  }
  printf("Classic BG2: %d frames, %d failures\n", frames, failures);
  return failures ? 1 : 0;
}
