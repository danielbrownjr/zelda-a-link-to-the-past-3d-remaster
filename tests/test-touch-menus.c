// ROM-free menu routes. Feed contact packets through the ordinary sampled
// controller bits and the game's joypad edge detector. Do not load a profile.
#include "touch_input.h"
#include "src/input_state.h"
#include "src/zelda_rtl.h"
#include "src/variables.h"
#include "src/dungeon.h"
#include "src/hud.h"
#include "src/messaging.h"
#include "src/nmi.h"
#include "src/overworld.h"
#include "snes/ppu.h"
#include "snes/snes_regs.h"
#include <stdlib.h>

enum { Up, Down, Left, Right, Select, Start, A, B, X, Y, L, R };
static TouchInput input;

static void Press(int control, int chord) {
  const TouchTarget *target = &input.layout.targets[control < 4 ? 0 : control - 3];
  TouchPacket p = {.device = 1, .width = input.layout.width, .height = input.layout.height,
                   .count = 1, .action = kTouchDown, .changed = 9,
                   .points = {{9, target->x, target->y}}};
  if (control == Up) p.points[0].y -= 64;
  if (control == Down) p.points[0].y += 64;
  if (control == Left) p.points[0].x -= 64;
  if (control == Right) p.points[0].x += 64;
  assert(TouchInput_Event(&input, &p));
  if (chord) {
    target = &input.layout.targets[chord - 3];
    p.points[1] = (TouchPoint){3, target->x, target->y};
    p.action = kTouchPointerDown;
    p.changed = 3;
    p.count = 2;
    assert(TouchInput_Event(&input, &p));
  }
  int bits = TouchInput_Sample(&input, 0);
  assert(bits == (InputControlMask(control) | (chord ? InputControlMask(chord) : 0)));
  NMI_ReadJoypads(bits);
  if (chord) {
    p.action = kTouchPointerUp;
    assert(TouchInput_Event(&input, &p));
  }
  p.count = 1;
  p.changed = 9;
  p.action = kTouchUp;
  assert(TouchInput_Event(&input, &p));
}

static void Release(void) {
  int bits = TouchInput_Sample(&input, 0);
  assert(bits == 0);
  NMI_ReadJoypads(bits);
}

static void InventoryKey(int key, int chord) {
  Press(key, chord);
  Hud_Module_Run();
  Release();
  Hud_Module_Run();
}

static void WaitFor(int state) {
  for (int i = 0; i < 90 && overworld_map_state != state; ++i) Hud_Module_Run();
  assert(overworld_map_state == state);
}

static void OpenInventory(void) {
  Press(Start, 0);
  Module09_00_PlayerControl();
  Release();
  assert(main_module_index == 14 && submodule_index == 1 && saved_module_for_menu == 9);
  WaitFor(4);
}

static void CloseInventory(void) {
  InventoryKey(Start, 0);
  WaitFor(0);
  assert(main_module_index == 9 && !submodule_index);
}

// Draw the actual HUD tile map through the game PPU, using synthetic BG3
// glyphs and geometry in place of asset tiles. No adventure data or sprites.
static void InventoryPicture(const char *name, int x0, int y0) {
  Ppu *p = g_zenv.ppu;
  ppu_reset(p);
  p->extraLeftRight = 0;
  zelda_ppu_write(BGMODE, 9);
  zelda_ppu_write(BG3SC, 0x40);
  zelda_ppu_write(BG34NBA, 0);
  zelda_ppu_write(TM, 4);
  zelda_ppu_write(INIDISP, 15);
  zelda_ppu_write(BG3VOFS, (uint8)BG3VOFS_copy2);
  zelda_ppu_write(BG3VOFS, BG3VOFS_copy2 >> 8);
  memcpy(p->vram + 0x4000, &uvram_screen, 2048);
  p->cgram[0] = 0x1081;
  static const uint16 color[8] = {0x23de, 0x7bd4, 0x3b5f, 0x7e3f, 0x65b9, 0x62e7, 0x3607, 0x36bd};
  for (int i = 0; i < 8; ++i) {
    p->cgram[i * 4 + 1] = color[i];
    p->cgram[i * 4 + 2] = 0x2502;
    p->cgram[i * 4 + 3] = 0x4bff;
  }
  // Original 3 x 5 block alphabet. Each octal digit encodes a glyph row.
  static const uint16 letters[26] = {
    025755, 065656, 034443, 065556, 074647, 074644, 034553, 055755, 072227,
    011152, 055655, 044447, 057755, 057775, 025552, 065644, 025573, 065655,
    034216, 072222, 055557, 055552, 055775, 055255, 055222, 071247,
  };
  for (int tile = 0; tile < 512; ++tile) {
    for (int y = 0; y < 8; ++y) {
      int row = 0;
      if (tile >= 0x150 && tile < 0x16a && y >= 1 && y <= 5) {
        int bits = letters[tile - 0x150] >> ((5 - y) * 3) & 7;
        for (int x = 0; x < 3; ++x)
          if (bits & (1 << x)) row |= 6 << (2 * x);
      } else if ((tile == 0x16b || tile == 0x16c) && y >= 1 && y <= 5) {
        static const uint16 bow[5] = {0x6251, 0x5551, 0x6551, 0x5555, 0x622a};
        row = tile == 0x16b ? bow[y - 1] >> 8 : bow[y - 1] & 255;
      } else if (tile == 0xfb || tile == 0x60) row = y < 3 ? 0 : y == 3 ? 0x1f : 0x10;
      else if (tile == 0xfc || tile == 0x70) row = 0x10;
      else if (tile == 0xf9 || tile == 0x61) row = y == 3 ? 255 : 0;
      else if (tile != 0xf5 && tile != 0x7f && tile < 0x150)
        row = y == 1 || y == 6 ? 0x3c : y > 1 && y < 6 ? 0x42 : 0;
      bool marker = tile == 0x60 || tile == 0x70 || tile == 0x61;
      int plane = tile == 0xf5 ? 255 : marker ? row : 0;
      p->vram[tile * 8 + y] = row | (plane << 8);
    }
  }
  static uint32 pixels[224][256];
  for (int legacy = 1; legacy >= 0; --legacy) {
    ZeldaDrawPpuFrame((uint8 *)pixels, sizeof(pixels[0]), legacy ? 0 : kPpuRenderFlags_NewRenderer);
    // The top left of the selected slot moves with the in-game cursor.
    assert((pixels[y0][x0] & 0xffffff) == 0xffff94);
  }
  const char *dir = getenv("TOUCH_NAV_CAPTURES");
  if (!dir) return;
  char path[1024];
  assert((size_t)snprintf(path, sizeof(path), "%s/%s.ppm", dir, name) < sizeof(path));
  FILE *out = fopen(path, "wb");
  assert(out);
  fprintf(out, "P6\n256 224\n255\n");
  for (int y = 0; y < 224; ++y)
    for (int x = 0; x < 256; ++x)
      for (int shift = 16; shift >= 0; shift -= 8) fputc(pixels[y][x] >> shift, out);
  assert(!fclose(out));
}

static void Inventory(void) {
  main_module_index = 9;
  enhanced_features0 = kFeatures0_SwitchLR;
  hud_cur_item = link_item_bow = link_item_bombs = link_item_hammer = 1;
  link_sword_type = link_shield_type = link_armor = 1;
  link_item_bottle_index = 1;
  link_bottle_info[0] = 2;
  link_bottle_info[2] = 5;
  OpenInventory();
  assert(hud_cur_item == 1);
  assert(uvram_screen.row[23].col[22] == 0x2c64); // level 1 sword
  assert(uvram_screen.row[23].col[25] == 0x2cfd); // level 1 shield
  InventoryPicture("inventory-open", 27, 26);
  InventoryKey(Right, 0);
  assert(hud_cur_item == kHudItem_Bombs);
  InventoryPicture("inventory-right", 99, 26);
  InventoryKey(Right, Y);
  assert(hud_inventory_order[4] == kHudItem_Bombs && hud_cur_item == kHudItem_Bombs);
  InventoryKey(Left, Y);
  assert(hud_inventory_order[3] == kHudItem_Bombs);
  InventoryKey(Right, L);
  assert(hud_cur_item_l == 1 && hud_cur_item == kHudItem_Bombs);
  InventoryKey(Right, R);
  InventoryKey(Right, X);
  assert(hud_cur_item_r == 1 && hud_cur_item_x == 1 && hud_cur_item == kHudItem_Bombs);
  InventoryKey(Left, X);
  assert(!hud_cur_item_x);
  CloseInventory();
  assert(current_item_y == Hud_LookupInventoryItem(kHudItem_Bombs));
  OpenInventory();
  InventoryKey(Right, 0);
  assert(hud_cur_item == kHudItem_Hammer);
  InventoryKey(Right, 0);
  WaitFor(10);
  assert(hud_cur_item == kHudItem_BottleOld && link_item_bottle_index == 1);
  InventoryKey(Down, 0);
  assert(link_item_bottle_index == 3);
  InventoryPicture("inventory-bottle", 27, 98);
  InventoryKey(Up, 0);
  assert(link_item_bottle_index == 1);
  CloseInventory();
  assert(current_item_y == Hud_LookupInventoryItem(kHudItem_BottleOld));
  puts("PASS touch Start, both PPU cursors, equipment, Y+direction, L/R/X assignment, bottle and equip");
}

static void Maps(void) {
  // Skip map asset loads, entering the interactive states directly after
  // proving the real open transition in the overworld and dungeon.
  for (int assigned = 0; assigned < 2; ++assigned) {
    hud_cur_item_x = assigned;
    int key = assigned ? Select : X;
    Press(key, 0);
    Module09_00_PlayerControl();
    Release();
    assert(main_module_index == 14 && submodule_index == 7 && saved_module_for_menu == 9);
    overworld_map_state = 5;
    Press(R, 0);
    WorldMap_PlayerControl();
    Release();
    assert(overworld_map_flags & 1);
    uint16 previous = BG1HOFS_copy2;
    Press(Right, 0);
    WorldMap_PlayerControl();
    Release();
    assert(BG1HOFS_copy2 != previous);
    for (int i = 0; i < 8; ++i) WorldMap_PlayerControl();
    Press(L, 0);
    WorldMap_PlayerControl();
    Release();
    assert(!(overworld_map_flags & 1));
    for (int i = 0; i < 8; ++i) WorldMap_PlayerControl();
    Press(key, 0);
    WorldMap_PlayerControl();
    Release();
    assert(overworld_map_state == 6);

    main_module_index = 7;
    submodule_index = 0;
    player_is_indoors = 1;
    dungeon_room_index = 1;
    cur_palace_index_x2 = 2;
    Press(key, 0);
    Module07_00_PlayerControl();
    Release();
    assert(main_module_index == 14 && submodule_index == 3 && saved_module_for_menu == 7);
    overworld_map_state = 3;
    Press(key, 0);
    DungeonMap_HandleInput();
    Release();
    assert(overworld_map_state == 5);
    main_module_index = 9;
    player_is_indoors = submodule_index = overworld_map_state = 0;
  }
  puts("PASS world zoom/pan and dungeon map routes for X and contextual Select");
}

static void Choice(int key) {
  Press(key, 0);
  messaging_text_buffer[0] = 0x72; // synthetic US Choose2 command
  Module0E_0B_SaveMenu();
  Release();
}

static void Confirmation(void) {
  hud_cur_item_x = 0;
  sram_progress_indicator = 2;
  Press(Select, 0);
  Module09_00_PlayerControl();
  Release();
  assert(main_module_index == 14 && submodule_index == 11 && dialogue_message_index == 0x186);
  // Synthetic choice state, bypassing the story graphics and dialogue data.
  messaging_module = 1;
  text_render_state = 3;
  Choice(Down);
  assert(choice_in_multiselect_box == 1);
  Choice(Up);
  assert(choice_in_multiselect_box == 0);
  Choice(A);
  assert(text_render_state == 4);
  Module0E_0B_SaveMenu();
  assert(main_module_index == 9 && submodule_index == 0);
  puts("PASS Select pause, down/up, Confirm on Continue, return without save");
}

int main(void) {
  ZeldaInitialize();
  assert(TouchInput_Configure(&input, &kTouchTestLayout));
  Inventory();
  Maps();
  Confirmation();
}
