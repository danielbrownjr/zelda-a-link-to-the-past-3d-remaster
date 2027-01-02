#include <errno.h>
#include <limits.h>
#include "hd2d/seamless.h"
#include "hd2d/gameplay_state.h"
#include "hd2d/scene.h"
#include "hd2d/hd2d.h"
#include "zelda_rtl.h"
#include "variables.h"
#include "quick_draw.h"
#include "misc.h"
#include "nmi.h"
#include "overworld.h"
#include "poly.h"
#include "attract.h"
#include "snes/ppu.h"
#include "snes/snes_regs.h"
#include "snes/dma.h"
#include "spc_player.h"
#include "util.h"
#include "audio.h"
#include "assets.h"
#include "hd2d/figures.h"
#include "hd2d/states.h"
ZeldaEnv g_zenv;
uint8 g_ram[131072];

uint32 g_wanted_zelda_features;

static void Startup_InitializeMemory();

typedef struct SimpleHdma {
  const uint8 *table;
  const uint8 *indir_ptr;
  uint8 rep_count;
  uint8 mode;
  uint8 ppu_addr;
  uint8 indir_bank;
} SimpleHdma;
static void SimpleHdma_Init(SimpleHdma *c, DmaChannel *dc);
static void SimpleHdma_DoLine(SimpleHdma *c);

static const uint8 bAdrOffsets[8][4] = {
  {0, 0, 0, 0},
  {0, 1, 0, 1},
  {0, 0, 0, 0},
  {0, 0, 1, 1},
  {0, 1, 2, 3},
  {0, 1, 0, 1},
  {0, 0, 0, 0},
  {0, 0, 1, 1}
};
static const uint8 transferLength[8] = {
  1, 2, 2, 4, 4, 4, 2, 4
};
const uint16 kUpperBitmasks[] = { 0x8000, 0x4000, 0x2000, 0x1000, 0x800, 0x400, 0x200, 0x100, 0x80, 0x40, 0x20, 0x10, 8, 4, 2, 1 };
const uint8 kLitTorchesColorPlus[] = {31, 8, 4, 0};
const uint8 kDungeonCrystalPendantBit[13] = {0, 0, 4, 2, 0, 16, 2, 1, 64, 4, 1, 32, 8};
const int8 kGetBestActionToPerformOnTile_x[4] = { 7, 7, -3, 16 };
const int8 kGetBestActionToPerformOnTile_y[4] = { 6, 24, 12, 12 };
#define AT_WORD(x) (uint8)(x), (x)>>8
// direct
static const uint8 kAttractDmaTable0[13] = {0x20, AT_WORD(0x00ff), 0x50, AT_WORD(0xe018), 0x50, AT_WORD(0xe018), 1, AT_WORD(0x00ff), 0};
static const uint8 kAttractDmaTable1[10] = {0x48, AT_WORD(0x00ff), 0x30, AT_WORD(0xd830), 1, AT_WORD(0x00ff), 0};
static const uint8 kHdmaTableForEnding[19] = {
  0x52, AT_WORD(0x600), 8, AT_WORD(0xe2), 8, AT_WORD(0x602), 5, AT_WORD(0x604), 0x10, AT_WORD(0x606), 0x81, AT_WORD(0xe2), 0,
};
static const uint8 kSpotlightIndirectHdma[7] = {0xf8, AT_WORD(0x1b00), 0xf8, AT_WORD(0x1bf0), 0};
static const uint8 kMapModeHdma0[7] = {0xf0, AT_WORD(0xdd27), 0xf0, AT_WORD(0xde07), 0};
static const uint8 kMapModeHdma1[7] = {0xf0, AT_WORD(0xdee7), 0xf0, AT_WORD(0xdfc7), 0};
static const uint8 kAttractIndirectHdmaTab[7] = {0xf0, AT_WORD(0x1b00), 0xf0, AT_WORD(0x1be0), 0};
static const uint8 kHdmaTableForPrayingScene[7] = {0xf8, AT_WORD(0x1b00), 0xf8, AT_WORD(0x1bf0), 0};

void zelda_ppu_write(uint32_t adr, uint8_t val) {
  assert(adr >= INIDISP && adr <= STAT78);
  ppu_write(g_zenv.ppu, (uint8)adr, val);
}

void zelda_ppu_write_word(uint32_t adr, uint16_t val) {
  zelda_ppu_write(adr, val);
  zelda_ppu_write(adr + 1, val >> 8);
}

static const uint8 *SimpleHdma_GetPtr(uint32 p) {
  switch (p) {

  case 0xCFA87: return kAttractDmaTable0;
  case 0xCFA94: return kAttractDmaTable1;
  case 0xebd53: return kHdmaTableForEnding;
  case 0x0F2FB: return kSpotlightIndirectHdma;
  case 0xabdcf: return kMapModeHdma0;             // mode7
  case 0xabdd6: return kMapModeHdma1;             // mode7
  case 0xABDDD: return kAttractIndirectHdmaTab;   // mode7
  case 0x2c80c: return kHdmaTableForPrayingScene;

  case 0x1b00: return (uint8 *)hdma_table_dynamic;
  case 0x1be0: return (uint8 *)hdma_table_dynamic + 0xe0;
  case 0x1bf0: return (uint8 *)hdma_table_dynamic + 0xf0;
  case 0xadd27: return (uint8*)kMapMode_Zooms1;
  case 0xade07: return (uint8*)kMapMode_Zooms1 + 0xe0;
  case 0xadee7: return (uint8*)kMapMode_Zooms2;
  case 0xadfc7: return (uint8*)kMapMode_Zooms2 + 0xe0;
  case 0x600: return &g_ram[0x600];
  case 0x602: return &g_ram[0x602];
  case 0x604: return &g_ram[0x604];
  case 0x606: return &g_ram[0x606];
  case 0xe2: return &g_ram[0xe2];
  default:
    assert(0);
    return NULL;
  }
}

static void SimpleHdma_Init(SimpleHdma *c, DmaChannel *dc) {
  if (!dc->hdmaActive) {
    c->table = 0;
    return;
  }
  c->table = SimpleHdma_GetPtr(dc->aAdr | dc->aBank << 16);
  c->rep_count = 0;
  c->mode = dc->mode | dc->indirect << 6;
  c->ppu_addr = dc->bAdr;
  c->indir_bank = dc->indBank;
}

static void SimpleHdma_DoLine(SimpleHdma *c) {
  if (c->table == NULL)
    return;
  bool do_transfer = false;
  if ((c->rep_count & 0x7f) == 0) {
    c->rep_count = *c->table++;
    if (c->rep_count == 0) {
      c->table = NULL;
      return;
    }
    if(c->mode & 0x40) {
      c->indir_ptr = SimpleHdma_GetPtr(c->indir_bank << 16 | c->table[0] | c->table[1] * 256);
      c->table += 2;
    }
    do_transfer = true;
  }
  if(do_transfer || c->rep_count & 0x80) {
    for(int j = 0, j_end = transferLength[c->mode & 7]; j < j_end; j++) {
      uint8 v = c->mode & 0x40 ? *c->indir_ptr++ : *c->table++;
      zelda_ppu_write(0x2100 + c->ppu_addr + bAdrOffsets[c->mode & 7][j], v);
    }
  }
  c->rep_count--;
}

typedef enum BackgroundSource {
  kBackgroundNative,
  kBackgroundTerrain,
  kBackgroundOutgoingMirror,
} BackgroundSource;

// Classify the visible BG2's producer, independently of the gameplay
// module that currently handles Link. Dungeons, Mode 7 maps and scripted
// transfers keep their own tilemap. Fades, masks and palettes are PPU effects
// and do not relinquish terrain ownership by themselves.
static BackgroundSource GetBackgroundSource(const Ppu *ppu) {
  const BgLayer *bg = &ppu->bgLayer[1];
  if (!(enhanced_features0 & kFeatures0_SeamlessWorld) || player_is_indoors ||
      overworld_screen_index >= 0x80 || ppu->mode != 1 || ppu->forcedBlank ||
      !(ppu->brightness && ((ppu->screenEnabled[0] | ppu->screenEnabled[1]) & 2)) ||
      !bg->tilemapWider || !bg->tilemapHigher)
    return kBackgroundNative;

  switch (main_module_index) {
  case 9:  // Overworld. See kOverworldSubmodules for the tilemap producers.
    if ((submodule_index >= 1 && submodule_index <= 7) ||
        (submodule_index >= 13 && submodule_index <= 21))
      return kBackgroundNative;  // Inherited area scroll and its mosaic handoff.
    if (submodule_index == 35 || submodule_index == 44) {
      // MirrorWarp flips the world bit before AnimateMirrorWarp replaces
      // dung_bg2 in phase 7. The outgoing local map remains in RAM until then.
      if (subsubmodule_index && overworld_map_state < 8)
        return kBackgroundOutgoingMirror;
    }
    if (submodule_index == 46 &&
        (subsubmodule_index == 4 || subsubmodule_index == 5))
      return kBackgroundNative;  // Blue whirlpool transfer before the new map upload.
    return kBackgroundTerrain;
  case 11:  // Special overworld. Phase 23 fades the outgoing ordinary map.
    return submodule_index == 23 ? kBackgroundTerrain : kBackgroundNative;
  case 14:  // Menus and messages over a world scene.
    if (saved_module_for_menu != 9 || submodule_index == 3)
      return kBackgroundNative;
    // Mode 7 already owns the active map. During the flute destination
    // load, the camera changes before the terrain upload completes.
    if (submodule_index == 10 && overworld_map_state == 8)
      return kBackgroundNative;
    return kBackgroundTerrain;
  case 15:  // Closing iris before the dungeon loader claims BG2.
  case 16:  // Opening iris after the outdoor loader publishes its map.
  case 17:  // Outside portion of a fall. Dungeon_LoadEntrance sets indoors.
  case 18:  // Death/revival, while the outdoor layer remains displayed.
  case 23:  // Save-and-quit fade. The reset at the end hides BG2.
    return kBackgroundTerrain;
  case 21:  // Agahnim's scripted warp starts on the dungeon picture.
    return overworld_map_state >= 8 ? kBackgroundTerrain : kBackgroundNative;
  default:
    return kBackgroundNative;
  }
}

static void ConfigurePpuSideSpace() {
  // Let PPU impl know about the maximum allowed extra space on the sides and bottom
  int extra_right = 0, extra_left = 0, extra_bottom = 0;
//  printf("main %d, sub %d  (%d, %d, %d)\n", main_module_index, submodule_index, BG2HOFS_copy2, room_bounds_x.v[2 | (quadrant_fullsize_x >> 1)], quadrant_fullsize_x >> 1);
  int mod = main_module_index;
  if (mod == 14)
    mod = saved_module_for_menu;
  if (mod == 9) {
    if (main_module_index == 14 && submodule_index == 7 && overworld_map_state >= 4) {
      // World map
      extra_left = kPpuExtraLeftRight, extra_right = kPpuExtraLeftRight;
      extra_bottom = 16;
    } else {
      // outdoors
      extra_left = BG2HOFS_copy2 - ow_scroll_vars0.xstart;
      extra_right = ow_scroll_vars0.xend - BG2HOFS_copy2;
      extra_bottom = ow_scroll_vars0.yend - BG2VOFS_copy2;
    }
  } else if (mod == 7) {
    // indoors, except when the light cone is in use
    if (!(hdr_dungeon_dark_with_lantern && TS_copy != 0)) {
      int qm = quadrant_fullsize_x >> 1;
      extra_left = IntMax(BG2HOFS_copy2 - room_bounds_x.v[qm], 0);
      extra_right = IntMax(room_bounds_x.v[qm + 2] - BG2HOFS_copy2, 0);
    }

    int qy = quadrant_fullsize_y >> 1;
    extra_bottom = IntMax(room_bounds_y.v[qy + 2] - BG2VOFS_copy2, 0);
  } else if (mod == 20 || mod == 0 || mod == 1) {
    extra_left = kPpuExtraLeftRight, extra_right = kPpuExtraLeftRight;
    extra_bottom = 16;
  }
  PpuSetExtraSideSpace(g_zenv.ppu, extra_left, extra_right, extra_bottom);
}

// Use the picture's CGRAM while a filter owns the background rows.
// The target can itself be black (death) or white (warp) at completion.
// Skip the backdrop slot when testing for a solid endpoint.
static bool TerrainPaletteReady(const Ppu *ppu) {
  if (memcmp(ppu->cgram + 32, aux_palette_buffer + 32, 96 * sizeof(uint16)))
    return false;
  const uint16 first = ppu->cgram[33];
  if (first != 0 && first != 0x7fff) return true;
  for (int i = 34; i < 128; i++)
    if (ppu->cgram[i] != first) return true;
  return false;
}

// The ring holds tile numbers. At an area boundary the same number can
// denote different tiles on either side. Resolve each visible page once,
// including the world selected by the outgoing mirror phase.
static void PrepareTerrainPages(Ppu *ppu, PpuBg2Pages *pages, unsigned *seen,
                                int world, int y, int left, int right) {
  for (int x = left & ~511; x < right; x += 512) {
    const unsigned i = PpuBg2PageIndex(x, y);
    if (*seen & (1u << i)) continue;
    *seen |= 1u << i;
    const int area = Seamless_AreaAt(x, y);
    if (area < 0 || area == (overworld_screen_index & 0x3f)) continue;
    bool same_mountain;
    const int next = area | world;
    const int cur = (overworld_screen_index & 0x3f) | world;
    const Hd2dLook *look = Hd2dScene_NeighborLook(next, &same_mountain);
    PpuBg2Page *page = &pages->page[i];
    if (look) {
      page->chars = look->chars;
      page->liveFirst = kHd2dMovingTile;
      page->liveCount = same_mountain ? kHd2dMovingTiles : 0;
    }
    // A mirror may still display the outgoing world. Use its live colours.
    if (cur == overworld_screen_index && TerrainPaletteReady(ppu)) {
      if (look && (!same_mountain || kOverworldBgPalettes[next] != kOverworldBgPalettes[cur]))
        page->colors = look->colours;
      // The backdrop can differ even when both areas share a tileset and palette.
      page->backdrop = Overworld_AreaBackdrop(next);
      page->hasBackdrop = page->backdrop != Overworld_AreaBackdrop(cur);
    }
    if (!look && !page->hasBackdrop) continue;
    ppu->bg2Pages = pages;
  }
}

// Expand a visible row into the scratch PPU's 512-pixel BG2 ring.
static void DrawTerrainRow(Ppu *ppu, const uint16 *map8, size_t block_count,
                           int world, int y, int left, int right) {
  const int base = ppu->bgLayer[1].tilemapAdr;
  for (int x = left; x < right; x += 16) {
    const uint16 block = Seamless_BlockAtInWorld(x, y, world);
    if (block >= block_count) continue;
    const uint16 pos = ((y & 0x1f0) << 3) | ((x & 0x1f0) >> 3);
    const int addr = (base + Overworld_FindMap16VRAMAddress(pos)) & 0x7fff;
    const uint16 *tiles = map8 + block * 4;
    ppu->vram[addr] = tiles[0], ppu->vram[addr + 1] = tiles[1];
    ppu->vram[addr + 32] = tiles[2], ppu->vram[addr + 33] = tiles[3];
  }
}

// The NMI copies retain the high world bits when the PPU registers wrap.
// A mirror wave supplies a nearby horizontal position via HDMA.
static int WorldScroll(uint16 nmi, uint16 ppu) {
  return (int16)nmi + (((ppu - nmi + 512) & 1023) - 512);
}

// A one-shot scanline interrupt is consumed on the logical frame, even if
// no picture is drawn. Presentation may read the latch more than once.
static uint8 g_display_irq;

void ZeldaDrawPpuFrame(uint8 *pixel_buffer, size_t pitch, uint32 render_flags) {
  static Ppu display_ppu;
  Dma display_dma = *g_zenv.dma;
  Ppu *const live_ppu = g_zenv.ppu;
  Dma *const live_dma = g_zenv.dma;
  display_ppu = *live_ppu;
  g_zenv.ppu = &display_ppu;
  g_zenv.dma = &display_dma;
  SimpleHdma hdma_chans[2];

  const int height = render_flags & kPpuRenderFlags_Height240 ? 240 : 224;
  const BackgroundSource bg_source = GetBackgroundSource(&display_ppu);
  const uint16 *map8 = bg_source == kBackgroundNative ? NULL : GetMap16toMap8Table();
  const size_t block_count = kMap16ToMap8_SIZE / (4 * sizeof(*map8));
  const int world = (overworld_screen_index & 0x40) ^ (bg_source == kBackgroundOutgoingMirror ? 0x40 : 0);
  const bool preview = Seamless_IsPreview();
  if (display_ppu.extraLeftRight != 0 || height == 240)
    ConfigurePpuSideSpace();

  dma_startDma(g_zenv.dma, HDMAEN_copy, true);
  SimpleHdma_Init(&hdma_chans[0], &g_zenv.dma->channel[6]);
  SimpleHdma_Init(&hdma_chans[1], &g_zenv.dma->channel[7]);
  const bool wave = map8 &&
      ((hdma_chans[0].table && hdma_chans[0].ppu_addr == (uint8)BG2HOFS) ||
       (hdma_chans[1].table && hdma_chans[1].ppu_addr == (uint8)BG2HOFS));
  const BgLayer *bg = &display_ppu.bgLayer[1];
  PpuBg2Pages pages = {0};
  unsigned seen = 0;
  const int width = 256 + display_ppu.extraRightCur;
  if (map8) {
    Seamless_SetPreview(true);
    if (!wave) {
      const int x = WorldScroll(BG2HOFS_copy, bg->hScroll);
      const int y = WorldScroll(BG2VOFS_copy, bg->vScroll);
      for (int row = y & ~511; row <= y + height; row += 512)
        PrepareTerrainPages(&display_ppu, &pages, &seen, world, row, x - display_ppu.extraLeftCur, x + width);
      for (int row = y & ~15; row <= y + height; row += 16)
        DrawTerrainRow(&display_ppu, map8, block_count, world, row,
                       (x - display_ppu.extraLeftCur) & ~15, x + width);
    }
  }

  PpuBeginDrawing(g_zenv.ppu, pixel_buffer, pitch, render_flags);

  // Cheat: Let the PPU impl know about the hdma perspective correction so it can avoid guessing.
  if ((render_flags & kPpuRenderFlags_4x4Mode7) && g_zenv.ppu->mode == 7) {
    if (hdma_chans[0].table == kMapModeHdma0)
      PpuSetMode7PerspectiveCorrection(g_zenv.ppu, kMapMode_Zooms1[0], kMapMode_Zooms1[223]);
    else if (hdma_chans[0].table == kMapModeHdma1)
      PpuSetMode7PerspectiveCorrection(g_zenv.ppu, kMapMode_Zooms2[0], kMapMode_Zooms2[223]);
    else if (hdma_chans[0].table == kAttractIndirectHdmaTab)
      PpuSetMode7PerspectiveCorrection(g_zenv.ppu, hdma_table_dynamic[0], hdma_table_dynamic[223]);
    else
      PpuSetMode7PerspectiveCorrection(g_zenv.ppu, 0, 0);
  }

  int last_row = -32768, last_left = 0, last_end = 0;
  for (int i = 0; i <= height; i++) {
    if (wave && i) {
      // The rasterizer sees the scroll written by the preceding HDMA line.
      // Rewrite only when the sampled row or metatile span changes.
      int sample = i;
      if (display_ppu.mosaicEnabled & 2) {
        int phase = (render_flags & kPpuRenderFlags_NewRenderer) ? i : i - 1;
        sample -= phase % display_ppu.mosaicSize;
      }
      const int row = (WorldScroll(BG2VOFS_copy, bg->vScroll) + sample) & ~15;
      const int x = WorldScroll(BG2HOFS_copy, bg->hScroll);
      const int left = (x - display_ppu.extraLeftCur) & ~15;
      const int end = (x + width + 15) & ~15;
      if (row != last_row || left != last_left || end != last_end) {
        PrepareTerrainPages(&display_ppu, &pages, &seen, world, row, left, end);
        DrawTerrainRow(&display_ppu, map8, block_count, world, row, left, end);
        last_row = row, last_left = left, last_end = end;
      }
    }
    if (i == 128 && g_display_irq) {
      zelda_ppu_write(BG3HOFS, selectfile_var8);
      zelda_ppu_write(BG3HOFS, selectfile_var8 >> 8);
      zelda_ppu_write(BG3VOFS, 0);
      zelda_ppu_write(BG3VOFS, 0);
    }
    ppu_runLine(g_zenv.ppu, i);
    SimpleHdma_DoLine(&hdma_chans[0]);
    SimpleHdma_DoLine(&hdma_chans[1]);
  }
  if (map8) Seamless_SetPreview(preview);
  display_ppu.bg2Pages = NULL;
  g_zenv.ppu = live_ppu;
  g_zenv.dma = live_dma;
}

void HdmaSetup(uint32 addr6, uint32 addr7, uint8 transfer_unit, uint8 reg6, uint8 reg7, uint8 indirect_bank) {
  Dma *dma = g_zenv.dma;
  if (addr6) {
    dma_write(dma, DMAP6, transfer_unit);
    dma_write(dma, BBAD6, reg6);
    dma_write(dma, A1T6L, addr6);
    dma_write(dma, A1T6H, addr6 >> 8);
    dma_write(dma, A1B6, addr6 >> 16);
    dma_write(dma, DAS60, indirect_bank);
  }
  dma_write(dma, DMAP7, transfer_unit);
  dma_write(dma, BBAD7, reg7);
  dma_write(dma, A1T7L, addr7);
  dma_write(dma, A1T7H, addr7 >> 8);
  dma_write(dma, A1B7, addr7 >> 16);
  dma_write(dma, DAS70, indirect_bank);
}

static void ZeldaInitializationCode() {
  zelda_snes_dummy_write(NMITIMEN, 0);
  zelda_snes_dummy_write(HDMAEN, 0);
  zelda_snes_dummy_write(MDMAEN, 0);

  Sound_LoadIntroSongBank();

  Startup_InitializeMemory();

  animated_tile_data_src = 0xa680;
  dma_source_addr_9 = 0xb280;
  dma_source_addr_14 = 0xb280 + 0x60;
  zelda_snes_dummy_write(NMITIMEN, 0x81);
}

static void ClearOamBuffer() {  // 80841e
  for (int i = 0; i < 128; i++)
    oam_buf[i].y = 0xf0;
}

static void ZeldaRunGameLoop() {
  frame_counter++;
  ClearOamBuffer();
  Hd2d_BeginFrame();
  Module_MainRouting();
  NMI_PrepareSprites();
  nmi_boolean = 0;
}

void ZeldaInitialize() {
  QuickDraw_Reset();
  g_zenv.dma = dma_init(NULL);
  g_zenv.ppu = ppu_init();
  g_zenv.ram = g_ram;
  g_zenv.sram = (uint8*)calloc(8192, 1);
  g_zenv.vram = g_zenv.ppu->vram;
  g_zenv.player = SpcPlayer_Create();
  SpcPlayer_Initialize(g_zenv.player);
  dma_reset(g_zenv.dma);
  ppu_reset(g_zenv.ppu);
}

static void ZeldaRunPolyLoop() {
  if (intro_did_run_step && !nmi_flag_update_polyhedral) {
    Poly_RunFrame();
    intro_did_run_step = 0;
    nmi_flag_update_polyhedral = 0xff;
  }
}

void ZeldaRunFrameInternal(uint16 input, int run_what) {
  if (animated_tile_data_src == 0)
    ZeldaInitializationCode();

  if (run_what & 2)
    ZeldaRunPolyLoop();
  if (run_what & 1)
    ZeldaRunGameLoop();
  Interrupt_NMI(input);
}


static int IncrementCrystalCountdown(uint8 *a, int v) {
  int t = *a + v;
  *a = t;
  return t >> 8;
}

int frame_ctr_dbg;
static uint8 *g_emu_memory_ptr;
static ZeldaRunFrameFunc *g_emu_runframe;
static ZeldaSyncAllFunc *g_emu_syncall;

void ZeldaSetupEmuCallbacks(uint8 *emu_ram, ZeldaRunFrameFunc *func, ZeldaSyncAllFunc *sync_all) {
  g_emu_memory_ptr = emu_ram;
  g_emu_runframe = func;
  g_emu_syncall = sync_all;
}

static void EmuSynchronizeWholeState() {
  if (g_emu_syncall)
    g_emu_syncall();
}

// |ptr| must be a pointer into g_ram, will synchronize the RAM memory with the
// emulator.
static void EmuSyncMemoryRegion(void *ptr, size_t n) {
  uint8 *data = (uint8 *)ptr;
  assert(data >= g_ram && data < g_ram + 0x20000);
  if (g_emu_memory_ptr)
    memcpy(g_emu_memory_ptr + (data - g_ram), data, n);
}

static void Startup_InitializeMemory() {  // 8087c0
  memset(g_ram + 0x0, 0, 0x2000);
  main_palette_buffer[0] = 0;
  srm_var1 = 0;
  uint8 *sram = g_zenv.sram;
  if (PACKED_WORD(sram[0x3e5]) != 0x55aa)
    PACKED_WORD(sram[0x3e5]) = 0;
  if (PACKED_WORD(sram[0x8e5]) != 0x55aa)
    PACKED_WORD(sram[0x8e5]) = 0;
  if (PACKED_WORD(sram[0xde5]) != 0x55aa)
    PACKED_WORD(sram[0xde5]) = 0;
  INIDISP_copy = 0x80;
  flag_update_cgram_in_nmi++;
}

void ByteArray_AppendVl(ByteArray *arr, uint32 v) {
  for (; v >= 255; v -= 255)
    ByteArray_AppendByte(arr, 255);
  ByteArray_AppendByte(arr, v);
}

void saveFunc(void *ctx_in, void *data, size_t data_size) {
  ByteArray_AppendData((ByteArray *)ctx_in, data, data_size);
}

typedef struct LoadFuncState {
  uint8 *p, *pend;
} LoadFuncState;

void loadFunc(void *ctx, void *data, size_t data_size) {
  LoadFuncState *st = (LoadFuncState *)ctx;
  assert(st->pend - st->p >= data_size);
  memcpy(data, st->p, data_size);
  st->p += data_size;
}

static void InternalSaveLoad(SaveLoadFunc *func, void *ctx) {
  uint8 junk[58] = { 0 };
  func(ctx, junk, 27);
  func(ctx, g_zenv.player->ram, 0x10000);  // apu ram
  func(ctx, junk, 40); // junk
  dsp_saveload(g_zenv.player->dsp, func, ctx); // 3024 bytes of dsp
  func(ctx, junk, 15); // spc junk
  dma_saveload(g_zenv.dma, func, ctx); // 192 bytes of dma state
  ppu_saveload(g_zenv.ppu, func, ctx); // 66619 + 512 + 174
  func(ctx, g_zenv.sram, 0x2000);  // 8192 bytes of sram
  func(ctx, junk, 58); // snes junk
  func(ctx, g_zenv.ram, 0x20000);  // 0x20000 bytes of ram
  func(ctx, junk, 4); // snes junk
}

void ZeldaReset(bool preserve_sram) {
  QuickDraw_Reset();
  frame_ctr_dbg = 0;
  g_display_irq = 0;
  Seamless_Forget();
  Hd2dScene_InterruptCrossing();
  dma_reset(g_zenv.dma);
  ppu_reset(g_zenv.ppu);
  memset(g_zenv.ram, 0, 0x20000);
  if (!preserve_sram)
    memset(g_zenv.sram, 0, 0x2000);
  ZeldaApuLock();
  ZeldaRestoreMusicAfterLoad_Locked(true);
  ZeldaApuUnlock();
  EmuSynchronizeWholeState();

}

static void LoadSnesState(SaveLoadFunc *func, void *ctx, bool legacy) {
  // Do the actual loading
  ZeldaApuLock();
  InternalSaveLoad(func, ctx);
  if (legacy) memcpy(g_zenv.ram + 0x1DBA0, g_zenv.ram + 0x1b00, 224 * 2);
  g_display_irq = irq_flag;

  ZeldaRestoreMusicAfterLoad_Locked(false);
  ZeldaApuUnlock();
  LinkFigures_Again();
  EmuSynchronizeWholeState();
}

static void SaveSnesState(SaveLoadFunc *func, void *ctx) {
  ZeldaApuLock();
  ZeldaSaveMusicStateToRam_Locked();
  InternalSaveLoad(func, ctx);
  ZeldaApuUnlock();
}

typedef struct StateRecorder {
  uint16 last_inputs;
  uint32 frames_since_last;
  uint32 total_frames;

  // For replay
  uint32 replay_pos, replay_pos_last_complete;
  uint32 replay_frame_counter;
  uint32 replay_next_cmd_at;
  uint8 replay_cmd;
  bool replay_mode;

  ByteArray log;
  ByteArray base_snapshot, base_gameplay;
} StateRecorder;

static StateRecorder state_recorder;

void StateRecorder_Init(StateRecorder *sr) {
  memset(sr, 0, sizeof(*sr));
}

void StateRecorder_RecordCmd(StateRecorder *sr, uint8 cmd) {
  int frames = sr->frames_since_last;
  sr->frames_since_last = 0;
  int x = (cmd < 0xc0) ? 0xf : 0x1;
  ByteArray_AppendByte(&sr->log, cmd | (frames < x ? frames : x));
  if (frames >= x)
    ByteArray_AppendVl(&sr->log, frames - x);
}

void StateRecorder_Record(StateRecorder *sr, uint16 inputs) {
  uint16 diff = inputs ^ sr->last_inputs;
  if (diff != 0) {
    sr->last_inputs = inputs;
    //    printf("0x%.4x %d: ", diff, sr->frames_since_last);
    //    size_t lb = sr->log.size;
    for (int i = 0; i < 12; i++) {
      if ((diff >> i) & 1)
        StateRecorder_RecordCmd(sr, i << 4);
    }
    //    while (lb < sr->log.size)
    //      printf("%.2x ", sr->log.data[lb++]);
    //    printf("\n");
  }
}

void StateRecorder_RecordPatchByte(StateRecorder *sr, uint32 addr, const uint8 *value, int num) {
  assert(addr < 0x20000);

  //  printf("%d: PatchByte(0x%x, 0x%x. %d): ", sr->frames_since_last, addr, *value, num);
  //  size_t lb = sr->log.size;
  int lq = (num - 1) <= 3 ? (num - 1) : 3;
  StateRecorder_RecordCmd(sr, 0xc0 | (addr & 0x10000 ? 2 : 0) | lq << 2);
  if (lq == 3)
    ByteArray_AppendVl(&sr->log, num - 1 - 3);
  ByteArray_AppendByte(&sr->log, addr >> 8);
  ByteArray_AppendByte(&sr->log, addr);
  for (int i = 0; i < num; i++)
    ByteArray_AppendByte(&sr->log, value[i]);
  //  while (lb < sr->log.size)
  //    printf("%.2x ", sr->log.data[lb++]);
  //  printf("\n");
}

enum { kSnapshotHeaderSize = 32, kMaxSnapshotFile = 64 * 1024 * 1024 };

static void MeasureSnapshot(void *ctx, void *data, size_t length) {
  (void)data;
  *(size_t *)ctx += length;
}

static bool ReadReplayExtra(const uint8 **cur, const uint8 *end, int *total) {
  uint8 byte;
  do {
    if (*cur == end || *total > INT_MAX - **cur) return false;
    byte = *(*cur)++;
    *total += byte;
  } while (byte == 255);
  return true;
}

static bool ValidateReplayLog(MemBlk log, size_t resume_position) {
  const uint8 *cur = log.ptr, *end = log.ptr + log.size;
  bool boundary = resume_position == log.size;
  while (cur != end) {
    if ((size_t)(cur - log.ptr) == resume_position) boundary = true;
    uint8 cmd = *cur++;
    if (cmd >= 0xd0) return false;
    int mask = cmd < 0xc0 ? 15 : 1;
    int delay = cmd & mask;
    if (delay == mask && !ReadReplayExtra(&cur, end, &delay)) return false;
    if (cmd >= 0xc0) {
      int length = 1 + ((cmd >> 2) & 3);
      if (length == 4 && !ReadReplayExtra(&cur, end, &length)) return false;
      if ((size_t)(end - cur) < 2 || (size_t)length > (size_t)(end - cur) - 2) return false;
      cur += 2 + (size_t)length;
    }
  }
  return boundary;
}

enum { kGameplaySnapshotVersion = 2, kMaxGameplaySnapshotSize = 2 * 1024 * 1024 };

static bool TransferGameplay(MemBlk bytes, bool apply) {
  return Seamless_LoadGameplay(&bytes, apply) && Hd2dFar_LoadGameplay(&bytes, apply) && !bytes.size;
}

static void SaveGameplay(ByteArray *out) {
  Seamless_SaveGameplay(out);
  Hd2dFar_SaveGameplay(out);
}

static void WriteSnapshotWord(uint8 *out, uint32 value) {
  for (unsigned i = 0; i < 4; i++) out[i] = value >> (i * 8);
}

static bool CopySnapshotBytes(ByteArray *out, MemBlk bytes) {
  if (!bytes.size) return true;
  out->data = malloc(bytes.size);
  if (!out->data) return false;
  out->size = out->capacity = bytes.size;
  memcpy(out->data, bytes.ptr, bytes.size);
  return true;
}

static void FreeRecorderPayload(StateRecorder *sr) {
  ByteArray_Destroy(&sr->log);
  ByteArray_Destroy(&sr->base_snapshot);
  ByteArray_Destroy(&sr->base_gameplay);
}

static bool StateRecorder_Load(StateRecorder *sr, MemBlk file, bool replay_mode) {
  if (file.size < kSnapshotHeaderSize) return false;
  uint32 hdr[8];
  for (size_t i = 0; i < countof(hdr); i++) hdr[i] = ReadLe32(file.ptr + i * 4);
  const bool legacy = hdr[0] == 1;
  if ((!legacy && hdr[0] != kGameplaySnapshotVersion) || hdr[3] >= (1 << 12) ||
      hdr[4] > hdr[1] || hdr[7] > hdr[1] || (hdr[5] >> 1) > hdr[2])
    return false;

  size_t snapshot_size = 0;
  InternalSaveLoad(MeasureSnapshot, &snapshot_size);
  if (hdr[6] != snapshot_size) return false;
  MemBlk rest = {file.ptr + kSnapshotHeaderSize, file.size - kSnapshotHeaderSize};
  const size_t base_size = (hdr[5] & 1) ? snapshot_size : 0;
  MemBlk log = {Gameplay_Take(&rest, hdr[2]), hdr[2]};
  MemBlk base = {Gameplay_Take(&rest, base_size), base_size};
  const uint8 *current = Gameplay_Take(&rest, snapshot_size);
  if (!log.ptr || !base.ptr || !current || !ValidateReplayLog(log, hdr[5] >> 1)) return false;
  MemBlk base_gameplay = {0}, current_gameplay = {0};
  if (!legacy) {
    const uint8 *sizes = Gameplay_Take(&rest, 8);
    if (!sizes) return false;
    base_gameplay.size = ReadLe32(sizes);
    current_gameplay.size = ReadLe32(sizes + 4);
    if ((!base_size && base_gameplay.size) || base_gameplay.size > kMaxGameplaySnapshotSize ||
        !current_gameplay.size || current_gameplay.size > kMaxGameplaySnapshotSize)
      return false;
    base_gameplay.ptr = Gameplay_Take(&rest, base_gameplay.size);
    current_gameplay.ptr = Gameplay_Take(&rest, current_gameplay.size);
    if (!base_gameplay.ptr || !current_gameplay.ptr ||
        (base_gameplay.size && !TransferGameplay(base_gameplay, false)) ||
        !TransferGameplay(current_gameplay, false))
      return false;
  }
  if (rest.size) return false;

  StateRecorder incoming = {0};
  if (!CopySnapshotBytes(&incoming.log, log) ||
      !CopySnapshotBytes(&incoming.base_snapshot, base) ||
      !CopySnapshotBytes(&incoming.base_gameplay, base_gameplay)) {
    FreeRecorderPayload(&incoming);
    return false;
  }
  if (legacy && base_size) {
    // A legacy base can be saved again as v2 without losing its relocated HDMA data.
    uint8 *ram = incoming.base_snapshot.data + snapshot_size - 0x20000 - 4;
    memcpy(ram + 0x1dba0, ram + 0x1b00, 224 * 2);
  }
  incoming.total_frames = hdr[1];
  incoming.last_inputs = replay_mode ? 0 : hdr[3];
  incoming.frames_since_last = replay_mode ? 0 : hdr[4];
  incoming.replay_pos = incoming.replay_pos_last_complete = replay_mode ? 0 : hdr[5] >> 1;
  incoming.replay_frame_counter = replay_mode ? 0 : hdr[7];
  incoming.replay_mode = replay_mode || incoming.replay_frame_counter != 0;

  Seamless_Forget();
  Hd2dScene_InterruptCrossing();
  if (replay_mode && !base_size) {
    ZeldaReset(false);
  } else {
    uint8 *snapshot = (uint8 *)(replay_mode ? base.ptr : current);
    LoadFuncState state = {snapshot, snapshot + snapshot_size};
    LoadSnesState(&loadFunc, &state, legacy);
    assert(state.p == state.pend);
    MemBlk gameplay = replay_mode ? base_gameplay : current_gameplay;
    if (gameplay.size) {
      const bool loaded = TransferGameplay(gameplay, true);  // both records validated before publication
      assert(loaded);
      (void)loaded;
    }
  }
  FreeRecorderPayload(sr);
  *sr = incoming;
  return true;
}

static bool StateRecorder_Save(FILE *f, void *context) {
  StateRecorder *sr = context;
  uint32 hdr[8] = { 0 };
  ByteArray arr = {0}, gameplay = {0};
  SaveSnesState(&saveFunc, &arr);
  SaveGameplay(&gameplay);
  assert(sr->base_snapshot.size == 0 || sr->base_snapshot.size == arr.size);

  const size_t fixed = kSnapshotHeaderSize + sr->base_snapshot.size + arr.size + 8;
  if (sr->base_gameplay.size > kMaxGameplaySnapshotSize || gameplay.size > kMaxGameplaySnapshotSize ||
      sr->log.size > kMaxSnapshotFile - fixed - sr->base_gameplay.size - gameplay.size) {
    ByteArray_Destroy(&arr);
    ByteArray_Destroy(&gameplay);
    return false;
  }
  hdr[0] = kGameplaySnapshotVersion;
  hdr[1] = sr->total_frames;
  hdr[2] = (uint32)sr->log.size;
  hdr[3] = sr->last_inputs;
  hdr[4] = sr->frames_since_last;
  hdr[5] = sr->base_snapshot.size ? 1 : 0;
  hdr[6] = (uint32)arr.size;
  if (sr->replay_mode) {
    hdr[5] |= sr->replay_pos_last_complete << 1;
    hdr[7] = sr->replay_frame_counter;
  }
  uint8 header[kSnapshotHeaderSize], sizes[8];
  for (size_t i = 0; i < countof(hdr); i++) WriteSnapshotWord(header + i * 4, hdr[i]);
  WriteSnapshotWord(sizes, (uint32)sr->base_gameplay.size);
  WriteSnapshotWord(sizes + 4, (uint32)gameplay.size);
  bool ok = fwrite(header, 1, sizeof(header), f) == sizeof(header) &&
            (!sr->log.size || fwrite(sr->log.data, 1, sr->log.size, f) == sr->log.size) &&
            (!sr->base_snapshot.size || fwrite(sr->base_snapshot.data, 1, sr->base_snapshot.size, f) == sr->base_snapshot.size) &&
            fwrite(arr.data, 1, arr.size, f) == arr.size &&
            fwrite(sizes, 1, sizeof(sizes), f) == sizeof(sizes) &&
            (!sr->base_gameplay.size || fwrite(sr->base_gameplay.data, 1, sr->base_gameplay.size, f) == sr->base_gameplay.size) &&
            fwrite(gameplay.data, 1, gameplay.size, f) == gameplay.size;
  ByteArray_Destroy(&arr);
  ByteArray_Destroy(&gameplay);
  return ok;
}

void StateRecorder_ClearKeyLog(StateRecorder *sr) {
  printf("Clearing key log!\n");
  sr->base_snapshot.size = sr->base_gameplay.size = 0;
  SaveSnesState(&saveFunc, &sr->base_snapshot);
  SaveGameplay(&sr->base_gameplay);
  ByteArray old_log = sr->log;
  int old_frames_since_last = sr->frames_since_last;
  memset(&sr->log, 0, sizeof(sr->log));
  // If there are currently any active inputs, record them initially at timestamp 0.
  sr->frames_since_last = 0;
  if (sr->last_inputs) {
    for (int i = 0; i < 12; i++) {
      if ((sr->last_inputs >> i) & 1)
        StateRecorder_RecordCmd(sr, i << 4);
    }
  }
  if (sr->replay_mode) {
    // When clearing the key log while in replay mode, we want to keep
    // replaying but discarding all key history up until this point.
    if (sr->replay_next_cmd_at != 0xffffffff) {
      sr->replay_next_cmd_at -= old_frames_since_last;
      sr->frames_since_last = sr->replay_next_cmd_at;
      sr->replay_pos_last_complete = (uint32)sr->log.size;
      StateRecorder_RecordCmd(sr, sr->replay_cmd);
      int old_replay_pos = sr->replay_pos;
      sr->replay_pos = (uint32)sr->log.size;
      ByteArray_AppendData(&sr->log, old_log.data + old_replay_pos, old_log.size - old_replay_pos);
    }
    sr->total_frames -= sr->replay_frame_counter;
    sr->replay_frame_counter = 0;
  } else {
    sr->total_frames = 0;
  }
  ByteArray_Destroy(&old_log);
  sr->frames_since_last = 0;
}

uint16 StateRecorder_ReadNextReplayState(StateRecorder *sr) {
  assert(sr->replay_mode);
  while (sr->frames_since_last >= sr->replay_next_cmd_at) {
    int replay_pos = sr->replay_pos;
    if (replay_pos != sr->replay_pos_last_complete) {
      // Apply next command
      sr->frames_since_last = 0;
      if (sr->replay_cmd < 0xc0) {
        sr->last_inputs ^= 1 << (sr->replay_cmd >> 4);
      } else if (sr->replay_cmd < 0xd0) {
        int nb = 1 + ((sr->replay_cmd >> 2) & 3);
        uint8 t;
        if (nb == 4) do {
          nb += t = sr->log.data[replay_pos++];
        } while (t == 255);
        uint32 addr = ((sr->replay_cmd >> 1) & 1) << 16;
        addr |= sr->log.data[replay_pos++] << 8;
        addr |= sr->log.data[replay_pos++];
        do {
          g_ram[addr & 0x1ffff] = sr->log.data[replay_pos++];
          EmuSyncMemoryRegion(&g_ram[addr & 0x1ffff], 1);
        } while (addr++, --nb);
      } else {
        assert(0);
      }
    }
    sr->replay_pos_last_complete = replay_pos;
    if (replay_pos >= sr->log.size) {
      sr->replay_pos = replay_pos;
      sr->replay_next_cmd_at = 0xffffffff;
      break;
    }
    // Read the next one
    uint8 cmd = sr->log.data[replay_pos++], t;
    int mask = (cmd < 0xc0) ? 0xf : 0x1;
    int frames = cmd & mask;
    if (frames == mask) do {
      frames += t = sr->log.data[replay_pos++];
    } while (t == 255);
    sr->replay_next_cmd_at = frames;
    sr->replay_cmd = cmd;
    sr->replay_pos = replay_pos;
  }
  sr->frames_since_last++;
  // Turn off replay mode after we reached the final frame position
  if (++sr->replay_frame_counter >= sr->total_frames) {
    sr->replay_mode = false;
  }
  return sr->last_inputs;
}

void StateRecorder_StopReplay(StateRecorder *sr) {
  if (!sr->replay_mode)
    return;
  sr->replay_mode = false;
  sr->total_frames = sr->replay_frame_counter;
  sr->log.size = sr->replay_pos_last_complete;
  g_seamless_wanted = (enhanced_features0 & kFeatures0_SeamlessWorld) != 0;
}

#ifdef _DEBUG
// This can be used to read inputs from a text file for easier debugging
int InputStateReadFromFile() {
  static FILE *f;
  static uint32 next_ts, next_keys, cur_keys;
  char buf[64];
  char keys[64];

  while (state_recorder.total_frames == next_ts) {
    cur_keys = next_keys;
    if (!f)
      f = fopen("boss_bug.txt", "r");
    if (fgets(buf, sizeof(buf), f)) {
      if (sscanf(buf, "%d: %s", &next_ts, keys) == 1) keys[0] = 0;
      int i = 0;
      for (const char *s = keys; *s; s++) {
        static const char kKeys[] = "AXsSUDLRBY";
        const char *t = strchr(kKeys, *s);
        assert(t);
        i |= 1 << (t - kKeys);
      }
      next_keys = i;
    } else {
      next_ts = 0xffffffff;
    }
  }

  return cur_keys;
}
#endif

static void RecordEquipment(uint8 *bytes, int size) {
  EmuSyncMemoryRegion(bytes, size);
  StateRecorder_RecordPatchByte(&state_recorder, (uint32)(bytes - g_ram), bytes, size);
}

bool ZeldaReplayActive(void) {
  return state_recorder.replay_mode;
}

bool ZeldaRunFrame(int inputs) {

  // Avoid up/down and left/right from being pressed at the same time
  if ((inputs & 0x30) == 0x30) inputs ^= 0x30;
  if ((inputs & 0xc0) == 0xc0) inputs ^= 0xc0;

  frame_ctr_dbg++;

  const bool winter = Hd2d_SeasonStep();
  bool is_replay = state_recorder.replay_mode;

  // Either copy state or apply state
  if (is_replay) {
    QuickDraw_Reset();
    inputs = StateRecorder_ReadNextReplayState(&state_recorder);
  } else {
    //    input_state = InputStateReadFromFile();
    StateRecorder_Record(&state_recorder, inputs);

    // This is whether APUI00 is true or false, this is used by the ancilla code.
    uint8 apui00 = ZeldaIsMusicPlaying();
    if (apui00 != g_ram[kRam_APUI00]) {
      g_ram[kRam_APUI00] = apui00;
      EmuSyncMemoryRegion(&g_ram[kRam_APUI00], 1);
      StateRecorder_RecordPatchByte(&state_recorder, 0x648, &apui00, 1);
    }

    if (animated_tile_data_src != 0) {
      // Whenever we're no longer replaying, we'll remember what bugs were fixed,
      // but only if game is initialized.
      if (g_ram[kRam_BugsFixed] < kBugFix_Latest) {
        g_ram[kRam_BugsFixed] = kBugFix_Latest;
        EmuSyncMemoryRegion(&g_ram[kRam_BugsFixed], 1);
        StateRecorder_RecordPatchByte(&state_recorder, kRam_BugsFixed, &g_ram[kRam_BugsFixed], 1);
      }

      // Only live steps sample preferences. Replays receive these decisions
      // from the original stream even if the date, view or draw rate differs.
      // Session option, independent of the last draw and GL context readiness.
      const bool hd2d = Hd2d_IsOn(0);
      const bool outside = !player_is_indoors && overworld_screen_index < 0x80;
      const bool ordinary = outside && main_module_index == 9;
      const uint32 wanted_features = (g_wanted_zelda_features & ~kFeatures0_SeamlessWorld) |
          (g_seamless_wanted ? kFeatures0_SeamlessWorld : 0) |
          (ordinary && !submodule_index && g_seamless_wanted ? kFeatures0_ForestFallback : 0) |
          (hd2d && ordinary && submodule_index >= 13 && submodule_index <= 22 ? kFeatures0_FastCrossing : 0) |
          (hd2d && outside && winter && !savegame_is_darkworld && sram_progress_indicator >= 2 &&
           BYTE(overlay_index) != 0x9f ? kFeatures0_Winter : 0);
      if (enhanced_features0 != wanted_features) {
        enhanced_features0 = wanted_features;
        EmuSyncMemoryRegion(&enhanced_features0, sizeof(enhanced_features0));
        StateRecorder_RecordPatchByte(&state_recorder, kRam_Features0, (uint8 *)&enhanced_features0, 4);
      }
    }
    QuickDraw_Step(inputs, RecordEquipment);
    // Input and automatic feature/APU patches take effect on this same step.
    state_recorder.frames_since_last++;
    state_recorder.total_frames++;
  }

  int run_what;
  if (g_ram[kRam_BugsFixed] < kBugFix_PolyRenderer) {
    // A previous version of this code alternated the game loop with
    // the poly renderer.
    run_what = (is_nmi_thread_active && thread_other_stack != 0x1f31) ? 2 : 1;
  } else {
    // The snes seems to let poly rendering run for a little
    // while each fram until it eventually completes a frame.
    // Simulate this by rendering the poly every n:th frame.
    run_what = (is_nmi_thread_active && IncrementCrystalCountdown(&g_ram[kRam_CrystalRotateCounter], virq_trigger)) ? 3 : 1;
    EmuSyncMemoryRegion(&g_ram[kRam_CrystalRotateCounter], 1);
  }

  if (g_emu_runframe == NULL || enhanced_features0 != 0 || g_zenv.dialogue_flags) {
    // can't compare against real impl when running with extra features.
    ZeldaRunFrameInternal(inputs, run_what);
  } else {
    g_emu_runframe(inputs, run_what);
  }

  // A replay owns the active policy while playing. The last recorded
  // policy becomes the session's request when live stepping resumes.
  if (is_replay && (animated_tile_data_src || !state_recorder.replay_mode))
    g_seamless_wanted = (enhanced_features0 & kFeatures0_SeamlessWorld) != 0;
  g_display_irq = irq_flag;
  if (irq_flag & 0x80) {
    irq_flag = 0;
    EmuSyncMemoryRegion(&irq_flag, 1);
    zelda_snes_dummy_write(NMITIMEN, 0x81);
  }
  LinkFigures_Frame();
  ZeldaPushApuState();

  return is_replay;
}

void ZeldaSetLanguage(const char *language) {
  static const uint8 kDefaultConf[3] = { 0, 0, 0 };
  MemBlk found = { kDefaultConf, 3 };
  if (language) {
    size_t n = strlen(language);
    for (int i = 0; ; i++) {
      MemBlk mb = kDialogueMap(i);
      if (mb.ptr == 0) {
        fprintf(stderr, "Unable to find language '%s'\n", language);
        break;
      }
      MemBlk name = FindIndexInMemblk(mb, 0);
      if (name.size == n && !memcmp(name.ptr, language, n)) {
        found = FindIndexInMemblk(mb, 1);
        break;
      }
    }
  }
  g_zenv.dialogue_blk = kDialogue(found.ptr[0]);
  g_zenv.dialogue_font_blk = kDialogueFont(found.ptr[1]);
  g_zenv.dialogue_flags = found.ptr[2];
}


static const char *const kReferenceSaves[] = {
  "Chapter 1 - Zelda's Rescue.sav",
  "Chapter 2 - After Eastern Palace.sav",
  "Chapter 3 - After Desert Palace.sav",
  "Chapter 4 - After Tower of Hera.sav",
  "Chapter 5 - After Hyrule Castle Tower.sav",
  "Chapter 6 - After Dark Palace.sav",
  "Chapter 7 - After Swamp Palace.sav",
  "Chapter 8 - After Skull Woods.sav",
  "Chapter 9 - After Gargoyle's Domain.sav",
  "Chapter 10 - After Ice Palace.sav",
  "Chapter 11 - After Misery Mire.sav",
  "Chapter 12 - After Turtle Rock.sav",
  "Chapter 13 - After Ganon's Tower.sav",
};

bool SaveLoadSlot(int cmd, int which) {
  QuickDraw_Cancel();
  if (Seamless_IsPreview() || which < 0 || cmd < kSaveLoad_Save || cmd > kSaveLoad_Replay) return false;
  char name[128];
  if (which & 256) {
    if (cmd == kSaveLoad_Save || (size_t)(which - 256) >= countof(kReferenceSaves)) return false;
    snprintf(name, sizeof(name), "saves/ref/%s", kReferenceSaves[which - 256]);
  } else {
    snprintf(name, sizeof(name), "saves/save%d.sav", which);
  }
  if (cmd == kSaveLoad_Save) {
    if (!AtomicWriteFile(name, StateRecorder_Save, &state_recorder)) return false;
    // Only a committed replacement can invalidate the old slot's preview.
    Hd2dStates_Saved(which);
    printf("*** Saved slot %d\n", which);
    return true;
  }

  size_t length = 0;
  uint8 *file = ReadRegularFileBounded(name, kMaxSnapshotFile, &length);
  if (!file) {
    if (errno != ENOENT) fprintf(stderr, "Unable to read %s.\n", name);
    return false;
  }
  bool ok = StateRecorder_Load(&state_recorder, (MemBlk){file, length}, cmd == kSaveLoad_Replay);
  if (ok) QuickDraw_Reset();
  if (ok) {
    Hd2dStates_CancelCapture();
    printf("*** %s slot %d\n", cmd == kSaveLoad_Load ? "Loaded" : "Replaying", which);
  } else {
    fprintf(stderr, "%s is invalid or incompatible. The current game was kept.\n", name);
  }
  free(file);
  return ok;
}

typedef struct StateRecoderMultiPatch {
  uint32 count;
  uint32 addr;
  uint8 vals[256];
} StateRecoderMultiPatch;


void StateRecoderMultiPatch_Init(StateRecoderMultiPatch *mp) {
  mp->count = mp->addr = 0;
}

void StateRecoderMultiPatch_Commit(StateRecoderMultiPatch *mp) {
  if (mp->count)
    StateRecorder_RecordPatchByte(&state_recorder, mp->addr, mp->vals, mp->count);
}

void StateRecoderMultiPatch_Patch(StateRecoderMultiPatch *mp, uint32 addr, uint8 value) {
  if (mp->count >= 256 || addr != mp->addr + mp->count) {
    StateRecoderMultiPatch_Commit(mp);
    mp->addr = addr;
    mp->count = 0;
  }
  mp->vals[mp->count++] = value;
  g_ram[addr] = value;
  EmuSyncMemoryRegion(&g_ram[addr], 1);
}

void PatchCommand(char c) {
  StateRecoderMultiPatch mp;

  StateRecoderMultiPatch_Init(&mp);
  if (c == 'w') {
    StateRecoderMultiPatch_Patch(&mp, 0xf372, 80);  // health filler
    StateRecoderMultiPatch_Patch(&mp, 0xf373, 80);  // magic filler
    //    b.Patch(0x1FE01, 25);
  } else if (c == 'W') {
    StateRecoderMultiPatch_Patch(&mp, 0xf375, 10);  // link_bomb_filler
    StateRecoderMultiPatch_Patch(&mp, 0xf376, 10);  // link_arrow_filler
    uint16 rupees = link_rupees_goal + 100;
    StateRecoderMultiPatch_Patch(&mp, 0xf360, rupees);  // link_rupees_goal
    StateRecoderMultiPatch_Patch(&mp, 0xf361, rupees >> 8);  // link_rupees_goal
  } else if (c == 'k') {
    StateRecorder_ClearKeyLog(&state_recorder);
  } else if (c == 'o') {
    StateRecoderMultiPatch_Patch(&mp, 0xf36f, 1);
  } else if (c == 'l') {
    StateRecorder_StopReplay(&state_recorder);
  } else if (c == 'E') {
    StateRecoderMultiPatch_Patch(&mp, 0x37f, g_ram[0x37f] ^ 1);
  }
  StateRecoderMultiPatch_Commit(&mp);
}


enum { kSramFileSize = 8192 };

void ZeldaReadSram() {
  FILE *f = OpenRegularFileForRead("saves/sram.dat");
  if (!f) {
    if (errno != ENOENT)
      fprintf(stderr, "Error opening saves/sram.dat; current SRAM was kept.\n");
    return;
  }
  uint8 data[kSramFileSize];
  const bool read_ok = fread(data, 1, sizeof(data), f) == sizeof(data);
  if (fclose(f) == 0 && read_ok) {
    memcpy(g_zenv.sram, data, sizeof(data));
    EmuSynchronizeWholeState();
  } else {
    fprintf(stderr, "Error reading saves/sram.dat; current SRAM was kept.\n");
  }
}

static bool WriteSramContents(FILE *file, void *data) {
  return fwrite(data, 1, kSramFileSize, file) == kSramFileSize;
}

static bool BackUpSram(FILE *from) {
  uint8 previous[kSramFileSize];
  const size_t length = fread(previous, 1, sizeof(previous), from);
  if (length == sizeof(previous) && fgetc(from) == EOF && !ferror(from))
    return AtomicWriteFile("saves/sram.bak", WriteSramContents, previous);
  if (ferror(from)) return false;

  // Keep the entire unusual file, including any padding, away from the normal backup.
  return fseek(from, 0, SEEK_SET) == 0 &&
         ArchiveFile("saves/sram-recovery", "sram.dat", from);
}

void ZeldaWriteSram() {
  if (Seamless_IsPreview()) return;
  FILE *from = OpenRegularFileForRead("saves/sram.dat");
  if (from) {
    bool backed_up = BackUpSram(from);
    if (fclose(from) != 0 || !backed_up) {
      fprintf(stderr, "Unable to back up saves/sram.dat; new SRAM was not saved.\n");
      return;
    }
  } else if (errno != ENOENT) {
    fprintf(stderr, "Unable to open saves/sram.dat; new SRAM was not saved.\n");
    return;
  }
  AtomicWriteFile("saves/sram.dat", WriteSramContents, g_zenv.sram);
}
