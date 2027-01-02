// ROM-free main-screen moving wall. Use the room loader, player collision,
// native PPU and real HD room capture without opening a graphics context.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/assets.h"
#include "src/zelda_rtl.h"
#include "src/variables.h"
#include "src/dungeon.h"
#include "src/load_gfx.h"
#include "src/player.h"
#include "snes/ppu.h"
#include "snes/snes_regs.h"
#include "hd2d/scene.h"

enum { Floor = 0xe0, Wall = 0x2102, X = 128, Bottom = 192, Probe = 23 * 64 + 16 };
enum { Visible, NoTag, Masked, Solved, Translucent };
static uint16 tiles[0x4000];
static uint32 pixels[224][256];
static int frames, missing;

static void Require(int ok, const char *why) {
  if (!ok) { fprintf(stderr, "Invalid wall control: %s\n", why); exit(2); }
}

static void Room(int west, int collision, int test) {
  // List 2 goes to BG1. Use a blank BG1 base over a nonblank floor on BG2.
  static uint16 zero[320], doors[320];
  static uint8 data[32], header[14], empty[] = {255, 255};
  memset(data, 255, sizeof(data));
  data[0] = 1;
  data[1] = 0;
  data[4] = (west ? 12 : 20) << 2;
  data[5] = 8 << 2;
  data[6] = west ? 0xce : 0xcd;
  header[0] = ((test == Translucent ? 4 : 3) << 5) | (collision << 2);
  header[5] = test == NoTag ? 0 : west ? 0x1d : 0x1c;
  for (int i = 0; i < 320; i++) doors[i] = 24;
#define ASSET(id, a) g_asset_ptrs[id] = (const uint8 *)(a); g_asset_sizes[id] = sizeof(a)
  ASSET(3, data); ASSET(4, zero); ASSET(5, doors);
  ASSET(6, header); ASSET(7, zero); ASSET(46, empty); ASSET(47, zero); ASSET(69, tiles);
#undef ASSET
  memset(g_ram, 0, sizeof(g_ram));
  ppu_reset(g_zenv.ppu);
  main_module_index = 7;
  player_is_indoors = 1;
  cur_palace_index_x2 = 255;
  tilemap_location_calc_mask = 511;
  link_x_coord = X;
  link_y_coord = Bottom - 8;
  attributes_for_tile[Wall & 0x3ff] = 1;
  for (int i = 0; i < 128; i++) oam_buf[i].y = 240;
  memset(movable_block_datas, 255, 0x18c);
  memset(dung_torch_data, 255, 0x120);
  if (test == Solved) save_dung_info[0] = 0x100;
  Dungeon_LoadRoom();
  Dungeon_LoadAttributeTable();
  Dungeon_ResetTorchBackgroundAndPlayer();
  Dungeon_HandleRoomTags();
  Require(!flag_is_link_immobilized && !dung_floor_move_flags, "resting tag");
  Require(dung_bg1_attr_table[Probe] == (test != Solved) && !dung_bg2_attr_table[Probe], "layer attributes");
  link_x_coord_safe_return_lo = link_x_coord;
  link_y_coord_safe_return_lo = link_y_coord;
  link_direction = 8;
  link_y_coord--;
  link_y_vel = (uint8)-1;
  Link_HandleCardinalCollision();
  Require(link_y_coord == Bottom - 8 - (test == Solved), "one-pixel north step");

  Ppu *p = g_zenv.ppu;
  p->extraLeftRight = 0;
  zelda_ppu_write(BGMODE, 9);
  zelda_ppu_write(BG1SC, 0x13);
  zelda_ppu_write(BG2SC, 3);
  zelda_ppu_write(BG12NBA, 0x22);
  zelda_ppu_write(TM, test == Masked ? TM_copy & ~1 : TM_copy);
  zelda_ppu_write(TS, TS_copy);
  zelda_ppu_write(CGWSEL, 2);
  zelda_ppu_write(CGADSUB, test == Translucent ? 0x62 : 0x20);
  zelda_ppu_write(INIDISP, 15);
  for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) {
    p->vram[y * 32 + x] = dung_bg2[y * 64 + x];
    p->vram[0x1000 + y * 32 + x] = dung_bg1[y * 64 + x];
  }
  for (int i = 0; i < 8; i++) {
    p->vram[0x2000 + Floor * 16 + i] = 0xff;
    p->vram[0x2000 + (Wall & 0x3ff) * 16 + i] = 0xff00;
  }
  p->cgram[1] = 31;
  p->cgram[2] = 31 << 5;
}

static unsigned Check(int west, int collision, int test, int dx) {
  zelda_ppu_write(BG1HOFS, (uint8)BG1HOFS_copy2);
  zelda_ppu_write(BG1HOFS, BG1HOFS_copy2 >> 8);
  ZeldaDrawPpuFrame((uint8 *)pixels, sizeof(pixels[0]), kPpuRenderFlags_NewRenderer);
  int edge = 96 - dx;
  int marker = test == Translucent ? 0x7b7b00 : test == Masked || test == Solved ? 0xff0000 : 0x00ff00;
  Require((pixels[Bottom - 2][edge - 1] & 0xffffff) == 0xff0000 &&
          (pixels[Bottom - 2][edge] & 0xffffff) == marker, "native edge");
  const Hd2dScene *s = Hd2dScene_Capture();
  Require(s->valid && s->indoors && s->num_rooms == 1, "capture");
  int at = (s->rooms[0].y + Probe / 64) * s->w + s->rooms[0].x + Probe % 64;
  Require(s->words[at] == Floor && s->attr[at] == 0, "retain the floor below the wall");
  int expected = test == Visible || test == Translucent;
  int ok = s->cover_wall == (test == Visible) && s->cover_on == expected && !s->cover_behind &&
           (!expected || (s->cover_map_addr == 0x1000 && ((s->cover_x - dx) & 511) == 0));
  printf("wall=%02x collision=%d case=%d dx=%d cover=%d behind=%d %s\n",
         west ? 0xce : 0xcd, collision, test, dx, s->cover_on, s->cover_behind, ok ? "PASS" : "FAIL");
  missing += !ok;
  frames++;
  return s->map_version;
}

static void OpeningIris(void) {
  main_module_index = 7;
  submodule_index = 15;
  subsubmodule_index = 0;
  Module07_0F_00_InitSpotlight();
  spotlight_var1 = 80;
  IrisSpotlight_ConfigureTable();
  zelda_ppu_write(W12SEL, W12SEL_copy);
  zelda_ppu_write(TMW, TMW_copy);
}

static void NativeMarker(unsigned color) {
  for (int i = 0; i < 2; i++) {
    ZeldaDrawPpuFrame((uint8 *)pixels, sizeof(pixels[0]), i ? kPpuRenderFlags_NewRenderer : 0);
    unsigned pixel = pixels[Bottom - 2][100] & 0xffffff;
    if (pixel != color)
      fprintf(stderr, "state=%d/%d ppu=%d marker=%06x expected=%06x\n",
              main_module_index, submodule_index, i, pixel, color);
    Require(pixel == color, "resident native wall");
  }
}

// Keep the same loaded wall and compare its native marker across both PPUs.
// A marker alone is insufficient when the header or mask no longer applies.
static void State(int mod, int sub, int step, int expected) {
  main_module_index = mod;
  submodule_index = sub;
  subsubmodule_index = step;
  NativeMarker(0x00ff00);
  const Hd2dScene *s = Hd2dScene_Capture();
  Require(s->valid && s->indoors && s->num_rooms, "resident scene");
  int ok = s->cover_wall == expected && s->cover_on == expected;
  printf("state=%d/%d step=%d room=%d saved=%d window=%d native=wall cover=%d expected=%d %s\n",
         mod, sub, step, s->rooms[0].number, saved_module_for_menu, g_zenv.ppu->screenWindowed[0],
         s->cover_wall, expected, ok ? "PASS" : "FAIL");
  missing += !ok;
  frames++;
}

static void ResidentRoom(void) {
  Room(0, 1, Visible);
  saved_module_for_menu = 7;
  State(7, 0, 0, 1);
  State(14, 2, 0, 1);  // message
  State(7, 0, 0, 1);
  State(14, 1, 0, 1);  // items
  State(14, 3, 0, 1);  // map, while room still shown
  zelda_ppu_write(TM, 0x16);  // map graphics take over
  zelda_ppu_write(TS, 1);
  NativeMarker(0xff0000);
  Require(!Hd2dScene_Capture()->cover_wall, "map layers");
  zelda_ppu_write(TM, TM_copy);
  zelda_ppu_write(TS, TS_copy);
  State(7, 4, 0, 1);   // unlock
  State(7, 5, 0, 1);   // shutters
  State(7, 1, 0, 1);   // scroll within room
  State(18, 2, 0, 1);  // swoon
  State(18, 5, 0, 0);
  saved_module_for_menu = 18;
  State(14, 2, 0, 0);
  saved_module_for_menu = 7;

  // The opening iris clips both backgrounds together. A BG1-only window
  // must not be promoted to a full wall even if this pixel stays visible.
  OpeningIris();
  State(7, 15, 1, 1);
  zelda_ppu_write(TMW, 1);
  State(7, 15, 1, 0);
  HDMAEN_copy = 0;
  zelda_ppu_write(TMW, 0);
  zelda_ppu_write(W12SEL, 0);

  // The destination is named before LoadNextRoom replaces the header.
  // Use two tagged rooms so testing only the tag would admit stale pixels.
  State(7, 0, 0, 1);
  dungeon_room_index = 1;
  State(7, 2, 0, 1);
  Module07_02_00_InitializeTransition();
  Require(subsubmodule_index == 1, "transition initialization");
  State(7, 2, 1, 1);
  Dungeon_LoadHeader();
  dungeon_room_index2 = dungeon_room_index;
  State(7, 2, 2, 0);
  overworld_map_state = 5;
  State(7, 2, 13, 0);  // captured room still old
  dung_bg2[12 * 64 + 12]++;  // make the second room distinct
  State(7, 2, 8, 0);
  State(7, 2, 8, 0);   // scene has settled, layers still in transit
  State(7, 2, 13, 1);
  State(7, 0, 0, 1);
  Room(0, 1, Solved);
  Check(0, 1, Solved, 0);
  Room(0, 1, Visible);
  State(7, 0, 0, 1);
}

int __wrap_main(void) {
  ZeldaInitialize();
  for (int i = 0; i < 8; i++) tiles[8 + i] = Floor;
  for (int i = 0; i < 3; i++) tiles[0x3d8 / 2 + i] = Wall;
  for (int i = 0; i < 24; i++) tiles[0x72a / 2 + i] = tiles[0x75a / 2 + i] = Wall;
  for (int west = 0; west <= 1; west++) for (int collision = 1; collision <= 2; collision++) {
    Room(west, collision, Visible);
    unsigned version = Check(west, collision, Visible, 0);
    dung_flag_statechange_waterpuzzle = 1;
    int dx = west ? 3 : -3;
    for (int i = 0; i < 40 && (int16)dung_floor_x_offs != dx; i++) Dungeon_HandleRoomTags();
    Require(flag_is_link_immobilized && (int16)dung_floor_x_offs == dx, "scripted wall motion");
    Require(Check(west, collision, Visible, dx) == version, "scroll should preserve room geometry");
  }
  for (int test = NoTag; test <= Translucent; test++) {
    Room(0, 1, test);
    Check(0, 1, test, 0);
  }
  ResidentRoom();
  printf("Moving wall: %d frames, %d failures\n", frames, missing);
  return missing ? 1 : 0;
}
