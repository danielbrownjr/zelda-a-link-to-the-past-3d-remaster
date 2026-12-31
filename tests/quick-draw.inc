// Synthetic world and inventory. Production SDL dispatch, HUD, item handler,
// step recorder, snapshots and both renderers. No ROM or user's profile.
static void QuickAxis(int axis, int value, Uint32 ticks, int id = 7) {
  SDL_Event event{};
  event.type = SDL_CONTROLLERAXISMOTION;
  event.caxis.which = id;
  event.caxis.axis = axis;
  event.caxis.timestamp = ticks;
  event.caxis.value = value;
  ZeldaHandleControllerEvent(&event);
}
static void QuickButton(int button, bool down, Uint32 ticks, int id = 7) {
  SDL_Event event{};
  event.type = down ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP;
  event.cbutton.which = id;
  event.cbutton.button = button;
  event.cbutton.timestamp = ticks;
  ZeldaHandleControllerEvent(&event);
}
static void Trigger(int value, Uint32 ticks, int id = 7) {
  QuickAxis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, value, ticks, id);
}
static void OpenWheel(Uint32 t) {
  Trigger(16000, t);
  Trigger(32767, t + 60);
  QuickDraw_Tick(t + 249);
  Require(!QuickDraw_View(), "below threshold");
  QuickDraw_Tick(t + 250);
  Require(QuickDraw_View(), "exact boundary opens once");
}
static void Aim(int x, int y) {
  QuickAxis(SDL_CONTROLLER_AXIS_RIGHTX, x, 0);
  QuickAxis(SDL_CONTROLLER_AXIS_RIGHTY, y, 0);
}
static void Tap(Uint32 t) {
  Trigger(16000, t);
  Trigger(12000, t + 100);
  Trigger(11999, t + 249);
  Trigger(0, t + 249);
}
static void QuickFrame(const RendererFuncs &draw, bool hd) {
  Hd2d_SetEnabled(hd, true);
  uint8 *pixels = nullptr;
  int pitch = 0;
  draw.BeginDraw(256, 224, &pixels, &pitch);
  Require(pixels && pitch == 1024, "wheel framebuffer");
  std::memset(pixels, 0, pitch * 224);
  draw.EndDraw();
  std::vector<uint8> rgba(200 * 200 * 4);
  glReadPixels(0, 0, 200, 200, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  int gold = 0, mint = 0;
  for (size_t i = 0; i < rgba.size(); i += 4) {
    if (rgba[i] > 185 && rgba[i+1] > 155 && rgba[i+2] < 140) ++gold;
    if (rgba[i] < 125 && rgba[i+1] > 180 && rgba[i+2] > 160) ++mint;
  }
  std::printf("wheel hd=%d gold=%d mint=%d\n", hd, gold, mint);
  Require(glGetError() == GL_NO_ERROR && Hd2d_IsOn(0) == hd && gold > 100 && mint > 50,
          "wheel highlight and borders reach the actual framebuffer");
}

static void TestQuickDraw(const RendererFuncs *draw) {
  InitSimulation(false);
  ParseConfigFile("/dev/null");
  if (draw) SetOverworld(2, false);
  Require(QuickDraw_Binding() == kGamepadBtn_R2, "free RT");
  g_hd2d_prefs.quick_draw = 2;
  Require(QuickDraw_Binding() == -1, "RB occupied by normal R");
  Require(SetControlButton(11, kGamepadBtn_R2) && QuickDraw_Binding() == kGamepadBtn_R1,
          "moving R frees RB");
  g_hd2d_prefs.quick_draw = 0;
  Require(QuickDraw_Binding() == -1, "live remap overrides RT");
  ResetControlButtons();
  Require(SetControlButton(12, kGamepadBtn_R2) && QuickDraw_Binding() == -1, "save wins");
  ResetControlButtons();
  // Operate the actual Settings > Controls page using logical pad commands.
  g_zenv.ppu->forcedBlank = false;
  g_zenv.ppu->brightness = 15;
  Hd2dSettings_Ask();
  Require(Hd2dSettings_Open(), "open controls");
  auto key = [](int command) { Hd2dSettings_Key(0, kKeys_Controls + command); };
  for (int i = 0; i < 8; ++i) key(1);
  key(6);
  for (int i = 0; i < 3; ++i) key(1);
  key(3);
  Require(QuickDraw_Binding() == kGamepadBtn_L2, "controller selects LT in native settings");
  key(2);
  key(7);
  key(7);
  Require(!Hd2dSettings_Busy() && QuickDraw_Binding() == kGamepadBtn_R2, "controller returns to gameplay");
  auto step = [] { Require(!ZeldaRunFrame(0), "live step"); };
  step();
  OpenWheel(0xfffffff0u);
  Require(!QuickDraw_View()->count, "empty wheel after tick wrap");
  Aim(0, -25000);
  Trigger(0, 300);
  step();
  Require(!hud_cur_item, "empty no-op");
  link_item_bow = 1;
  link_item_boomerang = 2;
  hud_cur_item = 1;
  Hud_UpdateEquippedItem();
  Require(!link_num_arrows && Hud_CanEquipQuick(1) && !Hud_CanEquipQuick(4) &&
          !Hud_CanEquipQuick(0) && !Hud_CanEquipQuick(16) && !Hud_CanEquipQuick(25),
          "ownership follows inventory rather than firing availability");
  step();
  Tap(1000);
  step();
  Require(hud_cur_item == 1, "no previous item");
  enhanced_features0 |= kFeatures0_SwitchLR;
  filtered_joypad_L = kJoypadL_R;
  Hud_HandleItemSwitchInputs();
  filtered_joypad_L = 0;
  Require(hud_cur_item == 2, "ordinary L/R selection");
  step();
  Tap(1500);
  Require(hud_cur_item == 2, "only a live step can equip");
  step();
  Require(hud_cur_item == 1 && current_item_y == 3, "tap at 249 ms changes equipment once");
  Tap(2000);
  step();
  Require(hud_cur_item == 2, "second tap reverses the first");
  Trigger(16000, 2300);
  Trigger(0, 2550);
  step();
  Require(hud_cur_item == 2, "250 ms release without direction never taps");
  main_module_index = 14;
  hud_cur_item = 1;
  step();
  hud_cur_item = 2;
  step();
  main_module_index = 9;
  hud_cur_item = 1;
  Hud_UpdateEquippedItem();
  step();
  Tap(2650);
  step();
  Require(hud_cur_item == 2, "ordinary inventory commit updates history");
  OpenWheel(3000);
  Require(QuickDraw_View()->count == 2, "partial wheel");
  Aim(0, -16383);
  Require(QuickDraw_View()->hot == -1, "stick engage dead zone");
  Aim(0, -16384);
  Require(QuickDraw_View()->hot == 0, "north");
  Aim(0, -20000);  // settle the radius before changing the angle, SDL reports one axis per event
  Aim(9000, -20000);
  Require(QuickDraw_View()->hot == 0, "stay north just across boundary");
  Aim(12000, -20000);
  Require(QuickDraw_View()->hot == 1, "cross angular margin");
  Aim(0, -10000);
  Require(QuickDraw_View()->hot == 0, "smaller disengage radius");
  Aim(0, -9999);
  Require(QuickDraw_View()->hot == -1, "return to center");
  Trigger(0, 3500);
  step();
  Require(hud_cur_item == 2, "center cancels");
  OpenWheel(4000);
  Aim(0, -25000);
  Trigger(0, 4400);
  link_item_bow = 0;
  step();
  Tap(4500);
  step();
  Require(hud_cur_item == 2, "lost choice and invalid history harmless");
  link_item_bow = 1;
  Aim(0, -31000);
  OpenWheel(5000);
  Require(QuickDraw_View()->hot == -1, "no stale stick navigation");
  Aim(-25000, 0);
  Trigger(0, 5400);
  step();
  Require(hud_cur_item == 2, "blank sector cancels");

  // Cancel pending decisions and in-progress holds at ownership boundaries.
  for (int i = 0; i < 11; ++i) {
    OpenWheel(6000);
    Aim(0, -26000);
    switch (i) {
    case 0: QuickDraw_Cancel(); break;  // focus, surface or pause
    case 1: QuickDraw_Disconnect(7); break;
    case 2: Trigger(25000, 6300, 8); Trigger(0, 6310, 8); break;
    case 3: QuickAxis(SDL_CONTROLLER_AXIS_RIGHTX, 20000, 6320, 8); break;
    case 4: Hd2dSettings_Ask(); Hd2dSettings_CancelPending(); break;
    case 5: main_module_index = 14; step(); main_module_index = 9; break;
    case 6: flag_block_link_menu = 1; step(); flag_block_link_menu = 0; break;
    case 7: Require(SaveLoadSlot(kSaveLoad_Save, 27), "save during hold"); break;
    case 8: Require(SaveLoadSlot(kSaveLoad_Load, 27), "load during hold"); break;
    case 9: QuickButton(SDL_CONTROLLER_BUTTON_A, true, 6300);
            QuickButton(SDL_CONTROLLER_BUTTON_A, false, 6310); break;
    case 10: QuickDraw_Reset(); break;
    }
    Require(!QuickDraw_View(), "no renderer required to relinquish ownership");
    if (i == 0) {
      Trigger(30000, 6350);
      QuickDraw_Tick(6800);
      Require(!QuickDraw_View(), "repeated high after cancellation cannot rearm");
    }
    Trigger(0, 7000);
    step();
    Require(hud_cur_item == 2, "no phantom dispatch after cancellation");
  }
  OpenWheel(7100);
  Aim(0, -21000);
  Trigger(0, 7400);
  QuickDraw_Cancel();
  step();
  Require(hud_cur_item == 2, "interrupted queued selection discarded");
  std::puts("PASS tap, hold, hysteresis, cancellation, remaps, inventory and invalid history");

  std::fill_n(&link_item_bow, 20, 1);
  link_item_mirror = 2;
  link_item_bombs = 5;
  for (int i = 0; i < 4; ++i) link_bottle_info[i] = 2 + i;
  link_bottle_info[3] = 255;
  Require(!Hud_CanEquipQuick(24), "malformed bottle cannot index icon data");
  link_bottle_info[3] = 5;
  QuickDraw_Reset();
  exercise_items = true;
  PatchCommand('k');
  uint64_t trace[8];
  for (int i = 0; i < 8; ++i) {
    if (i == 1) {
      OpenWheel(8000);
      Require(QuickDraw_View()->count == 23, "all owned slots and four bottles");
      for (int n = 0; n < 23; ++n)
        Require(QuickDraw_View()->items[n] == (n < 15 ? n + 1 : n + 2), "every slot reachable");
      Aim(25000, 0);
      QuickButton(SDL_CONTROLLER_BUTTON_DPAD_LEFT, true, 8300);
      QuickButton(SDL_CONTROLLER_BUTTON_DPAD_LEFT, false, 8310);
      Require(QuickDraw_View()->page == 2 && QuickDraw_View()->hot == -1, "wrap and require recenter");
      Aim(0, 0);
      Aim(-24000, 0);
      Require(QuickDraw_View()->hot == 6, "last bottle highlighted");
    }
    if (i == 2) Trigger(0, 8500);
    if (i == 3) Tap(9000);
    if (i == 4) {
      OpenWheel(9500);
      Aim(0, -30000);
    }
    if (i == 5) Trigger(0, 9900);
    if (i == 6) Tap(10000);
    step();
    trace[i] = GameplayDigest();
    std::printf("TRACE %d %016llx\n", i, (unsigned long long)trace[i]);
    if (draw && QuickDraw_View()) {
      QuickFrame(*draw, false);
      QuickFrame(*draw, true);
      Require(GameplayDigest() == trace[i], "draw leaves state unchanged");
    }
    const int expected[] = {2, 2, 24, 2, 2, 1, 2, 2};
    Require(Hud_QuickItem() == expected[i] && !link_item_in_hand && !link_position_mode &&
            !(filtered_joypad_H & kJoypadH_Y) && link_bottle_info[3] == 5 && link_item_bombs == 5,
            "selection never activates or consumes");
  }
  Require(SaveLoadSlot(kSaveLoad_Save, 28), "record equipment changes");
  g_hd2d_prefs.quick_draw = 4;
  Require(QuickDraw_Binding() == -1 && SetControlButton(12, kGamepadBtn_R2), "off and remapped for replay");
  Require(SaveLoadSlot(kSaveLoad_Replay, 28), "load equipment stream");
  for (int i = 0; i < 8; ++i) {
    Require(ZeldaRunFrame(0x200) && GameplayDigest() == trace[i], "exact equipment replay under changed mapping");
    if (i == 2) {
      Require(SaveLoadSlot(kSaveLoad_Save, 29) && SaveLoadSlot(kSaveLoad_Load, 29) &&
              GameplayDigest() == trace[i], "snapshot with selected bottle and replay position");
    }
  }
  Link_HandleYItem();
  Require(!link_item_in_hand && !link_position_mode && !(button_mask_b_y & 0x40), "real Y handler stays idle");
  Trigger(0, 12000);
  ResetControlButtons();
  g_hd2d_prefs.quick_draw = 0;
  step();
  OpenWheel(13000);
  ZeldaReset(true);
  Require(!QuickDraw_View(), "real engine reset drops ownership");
  std::puts("PASS Quick Draw full inventory, pages, equip-only, replay and snapshot");
}
