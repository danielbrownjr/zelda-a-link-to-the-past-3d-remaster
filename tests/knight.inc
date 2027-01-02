// Flat synthetic room. The two 8x8 weapon cells have distinct solid colours,
// so a dropped row of either half is visible even without the original artwork.
enum { kKnightWidth = 960, kKnightHeight = 540 };

static void TestKnight(const RendererFuncs &funcs) {
  ZeldaInitialize();
  Hd2d_SetEnabled(true, true);
  g_asset_ptrs[69] = reinterpret_cast<const uint8 *>(blocks);  // synthetic room object table
  g_asset_sizes[69] = sizeof(blocks);
  player_is_indoors = 1;
  main_module_index = 7;
  overworld_map_state = 5;
  dungeon_room_index = 1;
  cur_palace_index_x2 = 0xff;
  link_x_coord = 512 + 144;
  link_y_coord = 176;
  BG2HOFS_copy2 = link_x_coord - 128;
  BG2VOFS_copy2 = link_y_coord - 112;
  Ppu *ppu = g_zenv.ppu;
  ppu->mode = 1;
  ppu->forcedBlank = false;
  ppu->screenEnabled[0] = 0x12;
  ppu->brightness = 15;
  ppu->objTileAdr1 = 0x4000;
  ppu->objTileAdr2 = 0x5000;
  std::fill_n(g_zenv.vram + ppu->bgLayer[1].tileAdr + 0x100 * 16, 8, 0x00ff);
  ppu->cgram[1] = 7 | 7 << 5 | 7 << 10;
  std::fill_n(dung_bg2, 4096, (uint16)0x100);
  for (int y = 0; y < 64; ++y)
    for (int x = 0; x < 64; ++x)
      dung_bg2_attr_table[y * 64 + x] = x < 5 || y < 5 || x >= 59 || y >= 59;
  g_hd2d_prefs.angle = kHd2dAngle_Start - kHd2dAngle_Usual;
  g_hd2d_prefs.wall_less = kHd2dWall_Most - kHd2dWall_Start;
  g_hd2d_prefs.room_lens = kHd2dLens_Start;
  constexpr int first = 48;
  constexpr int W = kKnightWidth, H = kKnightHeight;
  std::vector<uint32_t> flat(224 * kPpuXPixels);
  std::vector<uint8> rgba(W * H * 4);
  const auto check = [&](int type, int direction, int pose, bool foreground) {
    for (int i = 0; i < 128; ++i) oam_buf[i].y = 0xf0;
    oam_cur_ptr = 0x800 + first * 4;
    Hd2d_BeginFrame();
    sprite_type[0] = type;
    sprite_state[0] = 9;
    SpritePrep_LoadProperties(0);
    Sprite_SetX(0, cur_sprite_x = BG2HOFS_copy2 + 170);
    Sprite_SetY(0, cur_sprite_y = BG2VOFS_copy2 + 96);
    sprite_D[0] = sprite_head_dir[0] = direction;
    sprite_graphics[0] = pose;
    Hd2d_BeginEntity(kHd2dOwner_Sprite, 0);
    Guard_HandleAllAnimation(0);
    Hd2d_EndEntity();
    const int weapon = first + (direction == 3 ? 5 : 1);
    for (int i = 0; i < 2; ++i) {
      const OamEnt &o = oam_buf[weapon + i];
      const int addr = (o.flags & 1 ? ppu->objTileAdr2 : ppu->objTileAdr1) + o.charnum * 16;
      std::fill_n(g_zenv.vram + addr, 8, i == 0 ? 0x00ff : 0xff00);
      const int palette = 128 + ((o.flags >> 1) & 7) * 16;
      ppu->cgram[palette + 1] = 31;
      ppu->cgram[palette + 2] = 31 << 5;
    }
    if (foreground) {
      const OamEnt &tip = oam_buf[weapon];
      Hd2d_BeginEntity(kHd2dOwner_Sprite, 1);
      SetOamHelper0(oam_buf + 32, tip.x - 4, tip.y - 2, 0x20, 0, 2);
      Hd2d_EndEntity();
      for (int tile : {0x20, 0x21, 0x30, 0x31})
        std::fill_n(g_zenv.vram + ppu->objTileAdr1 + tile * 16, 8, 0x00ff);
      ppu->cgram[129] = 31 << 10;
    }
    std::copy_n(ppu->cgram, 256, aux_palette_buffer);
    NMI_PrepareSprites();
    std::memcpy(ppu->oam, oam_buf, sizeof(ppu->oam));  // same transfer as the NMI
    const auto before = GameplayDigest();
    PpuBeginDrawing(ppu, reinterpret_cast<uint8 *>(flat.data()), 4 * kPpuXPixels, kPpuRenderFlags_NewRenderer);
    for (int y = 0; y <= 224; ++y) ppu_runLine(ppu, y);
    int cr = 0, cg = 0;
    for (auto pixel : flat) {
      cr += (pixel & 0xffffff) == 0xff0000;
      cg += (pixel & 0xffffff) == 0xff00;
    }

    scene = *__real_Hd2dScene_Capture();
    Require(scene.valid && scene.num_rooms == 1 && scene.indoors, "knight fixture room capture");
    uint8 *pixels = nullptr;
    int pitch = 0;
    funcs.BeginDraw(256, 224, &pixels, &pitch);
    Require(pixels && pitch >= 256 * 4, "knight frame allocated");
    std::memset(pixels, 0, 224 * pitch);
    funcs.EndDraw();
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    Require(glGetError() == GL_NO_ERROR && Hd2d_IsOn(0), "knight HD-2D frame");
    int r = 0, g = 0, first_row = H, last_row = -1;
    for (int y = 0; y < H; ++y) {
      for (int x = 0; x < W; ++x) {
        const uint8 *px = rgba.data() + (y * W + x) * 4;
        r += px[0] > px[1] + 50;
        g += px[1] > px[0] + 50;
        if (std::abs(px[0] - px[1]) > 50) {
          first_row = std::min(first_row, y);
          last_row = y;
        }
      }
    }
    std::printf("guard=%02x direction=%d pose=%d angle=%d lens=%d front=%d classic=%d/%d hd=%d/%d span=%d\n",
                type, direction, pose, kHd2dAngle_Usual + g_hd2d_prefs.angle, g_hd2d_prefs.room_lens,
                foreground, cr, cg, r, g, last_row - first_row + 1);
    Require(GameplayDigest() == before, "knight rendering preserves gameplay state");
    if (foreground) {
      Require(cr == 0 && cg > 0 && r == 0 && g > 0 && g < 24 * 24, "foreground still covers the tip");
    } else {
      Require(cr == 64 && cg == 64, "Classic PPU shows both complete weapon cells");
      // The screen scale is 3x. Check both areas and adjacency, including the joint between the two cells.
      if (type != 0x43)
        Require(r == 24 * 24 && g == 24 * 24 && last_row - first_row + 1 == (direction < 2 ? 24 : 48),
                "HD-2D sword retains both complete adjacent cells");
    }
    for (int i = 0; i < scene.num_parts; ++i) {
      const Hd2dPart &p = scene.parts[i];
      const bool blade = type != 0x43 && direction == 2 && (p.order == weapon || p.order == weapon + 1);
      Require(p.guard_blade == blade, "only the two south-facing sword pieces get the floor depth bound");
    }
  };
  for (int pose : {0, 1, 2, 3}) check(0x42, 2, pose, false);
  check(0x41, 2, 0, true);
  check(0x41, 0, 11, false);
  check(0x41, 1, 4, false);
  check(0x41, 3, 7, false);
  check(0x41, 2, 0, false);
  check(0x43, 2, 0, false);  // spear soldier reuses the capture slots, never the sword bound
  for (int angle : {kHd2dAngle_Least, kHd2dAngle_Most}) {
    for (int lens : {0, (int)kHd2dLens_Most}) {
      g_hd2d_prefs.angle = angle - kHd2dAngle_Usual;
      g_hd2d_prefs.room_lens = lens;
      Hd2d_SetEnabled(true, true);
      check(0x41, 2, 0, false);
    }
  }
}
