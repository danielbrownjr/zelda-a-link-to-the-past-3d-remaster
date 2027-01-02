// Compiled only in the opt-in integration fixture. Use production marker
// transport, ownership, inventory, step recorder and replay serialization.
extern "C" {
#include "snes/dsp.h"
#include "touch_session.h"
#include "src/input_state.h"
#include "src/touch_overlay.h"
#include "src/touch_quick.h"
}

// The legacy snapshot writes whole DSP and DMA structs, including ABI
// padding. Give these two synthetic allocations deterministic initial
// bytes before their real constructors run. Never mask serialized bytes
// or change how the game allocates or records state.
static thread_local bool starting_probe;
extern "C" void *__real_malloc(size_t size);
extern "C" void *__wrap_malloc(size_t size) {
  void *p = __real_malloc(size);
  if (starting_probe && p && (size == sizeof(Dsp) || size == sizeof(Dma)))
    std::memset(p, 0, size);
  return p;
}

namespace TouchProbe {
static uint64_t token;
static int64_t ms;
static bool walking;
static TouchSnapshot config;

static void Pump() {
  SDL_Event e;
  while (SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_USEREVENT, SDL_LASTEVENT) == 1)
    TouchBridge_Event(&e);
}

static void Configure(int mode, bool taps) {
  config = {};
  config.layout = kTouchTestLayout;
  config.layout.targets[config.layout.count++] = {kTouchQD, 535, 214, 56, 56};
  config.mode = mode;
  config.tap_select = taps;
  config.haptics = true;
  config.density = config.opacity = 1;
  for (float &v : config.groups) v = 1;
  config.wheel[0] = 535;
  config.wheel[1] = 214;
  config.wheel[2] = 52;
  config.wheel[3] = -1;
  TouchSession_Publish(&config);
  TouchSession_Frame(true);
  TouchBridge_Presented();
  walking = false;
  ms = 100000;
  token = TouchBridge_Begin(800, 375, ms);
  Require((token != 0) == (mode != kTouchDisabled), "mode admission");
}

static void Send(int action, int dt, int dx = 0, int dy = 0) {
  TouchPacket p{};
  p.action = action;
  p.changed = 19;
  p.count = 1;
  p.points[0] = {19, 535.f + dx, 214.f + dy};
  if (walking) {
    p.points[p.count++] = {3, 175, 254};
    if (action == kTouchDown) p.action = kTouchPointerDown;
    if (action == kTouchUp) p.action = kTouchPointerUp;
    if (action == kTouchMove) std::swap(p.points[0], p.points[1]);
  }
  Require(TouchBridge_Post(token, ms += dt, &p), "post contact");
  Pump();
  Require(TouchBridge_CurrentEpoch(), "valid contact stream");
}

static void Walk(bool begin) {
  TouchPacket p{};
  p.action = begin ? kTouchDown : kTouchUp;
  p.changed = 3;
  p.count = 1;
  p.points[0] = {3, 175, 254};
  Require(TouchBridge_Post(token, ++ms, &p), "post movement");
  Pump();
  walking = begin;
}

static void Click(int dx = 0, int dy = 0, int delay = 30) {
  Send(kTouchDown, 1, dx, dy);
  Send(kTouchUp, delay, dx, dy);
}

static void Open() {
  Send(kTouchDown, 1);
  if (config.tap_select) Send(kTouchUp, 20);
  else {
    Send(kTouchMove, 249);
    Require(!TouchQuick_View(), "249ms below hold");
    Send(kTouchMove, 1);
  }
  Require(TouchQuick_View() && !QuickDraw_View(), "only the touch wheel is visible");
}

static void North() {
  Open();
  if (config.tap_select) Click(0, -52);
  else {
    Send(kTouchMove, 5, 0, -45);
    Send(kTouchMove, 5, 9, -19);
    Require(TouchQuick_View() && TouchQuick_View()->hot == 0, "sticky by radius and angle");
    Send(kTouchUp, 5, 9, -19);
  }
}

static void Swap() {
  if (config.tap_select) {
    Open();
    Require(TouchQuick_View()->swap, "explicit swap reachable");
    Click(-104, 0);
  } else Click(0, 0, 249);
}

static void Present(const RendererFuncs &draw, bool es, bool hd) {
  Hd2d_SetEnabled(hd, true);
  uint8 *pixels = nullptr;
  int pitch = 0;
  draw.BeginDraw(256, 224, &pixels, &pitch);
  Require(pixels && pitch == 1024, "synthetic presentation");
  std::memset(pixels, 0, pitch * 224);
  draw.EndDraw();
  Require(!TouchOverlay_Present(es, 200, 200, false) && glGetError() == GL_NO_ERROR,
          "actual final pass");
}

static int patches;
static void Patched(uint8 *, int) { ++patches; }

static void Interruptions() {
  QuickDraw_Reset();
  auto step = [] {
    QuickDraw_Step(TouchBridge_Sample(0), Patched);
    Require(!patches && Hud_QuickItem() == 2, "interruption never equips or swaps");
  };
  step();
  for (int moving = 0; moving < 2; ++moving) {
    Configure(kTouchVisible, false);
    if (moving) Walk(true);
    Open();
    Send(kTouchMove, 5, 0, -52);
    Send(kTouchPointerAbort, 5, 0, -52);
    TouchPacket stale{};
    stale.action = moving ? kTouchPointerUp : kTouchUp;
    stale.changed = 19;
    stale.count = 1 + moving;
    stale.points[0] = {19, 535, 162};
    stale.points[1] = {3, 175, 254};
    Require(TouchBridge_Post(token, ++ms, &stale), "inject stale up");
    Pump();
    Require(!TouchBridge_Post(token, ++ms, &stale) && !TouchQuick_Held() &&
            !TouchBridge_TakeTick() && TouchBridge_Sample(0x200) == 0x200, "stale release fenced");
    step();
  }
  for (int from = 0; from < 3; ++from) {
    for (int to = 0; to < 3; ++to) {
      if (from == to) continue;
      Configure(from, false);
      if (from) North();
      uint64_t retired = token;
      Configure(to, true);
      TouchPacket late{};
      Require(!TouchBridge_Post(retired, ms, &late) && !TouchQuick_Held() &&
              !TouchBridge_TakeTick() && TouchBridge_Sample(0x241) == 0x241, "mode fence");
      step();
    }
  }
  for (int i = 0; i < 13; ++i) {
    Configure(kTouchVisible, i % 2);
    North();
    switch (i) {
    case 0: TouchBridge_Invalidate(token); break;
    case 1: TouchSession_Frame(false); break;
    case 2: TouchOverlay_Suspend(); break;
    case 3: ++config.theme; TouchSession_Publish(&config); break;
    case 4: config.layout.targets[9].x -= 12; TouchSession_Publish(&config); break;
    case 5: QuickDraw_Disconnect(8); break;
    case 6: QuickDraw_Cancel(); break;
    case 7: QuickDraw_Reset(); break;
    case 8: ++link_bottle_info[0]; break;
    case 9: link_item_bow = 0; break;
    case 10: main_module_index = 14; break;
    case 11: link_is_bunny_mirror = 1; break;
    case 12: link_item_bow = 2; break;
    }
    step();
    Require(!TouchQuick_View() && !TouchBridge_TakeTick(), "decision retired before acknowledgement");
    link_item_bow = 1;
    link_bottle_info[0] = 2;
    main_module_index = 9;
    link_is_bunny_mirror = 0;
    step();
  }
  // Clamp the wheel to the right and above a compact QD key. Direct
  // selection of the east label would otherwise resolve to north-east.
  Configure(kTouchVisible, false);
  config.wheel[0] += 36;
  config.wheel[1] -= 52;
  TouchSession_Publish(&config);
  TouchSession_Frame(true);
  TouchBridge_Presented();
  token = TouchBridge_Begin(800, 375, ms);
  Open();
  Send(kTouchMove, 5, 88, -52);
  Require(TouchQuick_View() && TouchQuick_View()->hot == 2, "offset east label");
  Send(kTouchUp, 5, 36, -52);
  step();
  Require(!TouchQuick_Held(), "displayed center cancels a displaced gesture");

  Configure(kTouchVisible, false);
  link_is_bunny_mirror = 1;
  Click();
  Require(!TouchQuick_Held() && !TouchQuick_Available(), "bunny restriction");
  link_is_bunny_mirror = 0;
  Open();
  Send(kTouchMove, 1, 0, -50);
  TouchPacket p{};
  p.count = 1;
  p.action = kTouchUp;
  p.changed = 19;
  p.points[0] = {19, 535, 164};
  for (int i = 0; i < 128; ++i)
    Require(TouchBridge_Post(token, ++ms, &p), "bounded ring filled");
  Require(!TouchBridge_Post(token, ++ms, &p), "queue exhaustion retires open choice");
  Pump();
  step();
  Require(!TouchQuick_Held() && !TouchBridge_TakeTick(), "late markers cannot confirm");

  Configure(kTouchVisible, false);
  Send(kTouchDown, 1);
  Send(kTouchMove, 100, 0, -50);
  QuickDraw_Tick(SDL_GetTicks() + 300);
  Require(TouchQuick_View() && TouchQuick_View()->hot == 0, "stationary pre-aim appears on tick");
  Send(kTouchUp, 201, -104, 0);
  step();
  Open();
  Trigger(16000, 20000);
  QuickDraw_Tick(20250);
  Require(!TouchQuick_View() && QuickDraw_View(), "physical preempts touch");
  Send(kTouchUp, 10, 0, -52);
  Click();
  Require(!TouchQuick_Held() && QuickDraw_View(), "touch cannot steal physical wheel");
  TouchBridge_Invalidate(token);
  TouchBridge_Peek();
  Require(QuickDraw_View(), "virtual reset preserves physical wheel");
  Trigger(16000, 20260, 8);
  Trigger(0, 20270, 8);
  Trigger(0, 20280);
  step();
  Require(!QuickDraw_View(), "second controller cannot confirm first wheel");
  Configure(kTouchVisible, true);
  Open();
  QuickDraw_Axis(7, true, 14000);
  Require(TouchQuick_View(), "subthreshold axis");
  QuickDraw_Axis(8, true, 16384);
  Require(!TouchQuick_View(), "physical stick takes precedence");
  Open();
  QuickButton(SDL_CONTROLLER_BUTTON_A, true, 21000);
  QuickButton(SDL_CONTROLLER_BUTTON_A, false, 21001);
  Require(!TouchQuick_View(), "competing physical action");
  step();
  Open();
  Send(kTouchDown, 1, 0, -52);
  Send(kTouchMove, 1, 52, 0);
  Send(kTouchUp, 1, 0, -52);
  Require(TouchQuick_View() && TouchQuick_View()->hot < 0, "drag out disarms second tap");
  Click(200, 0);
  Require(!TouchQuick_Held() && !TouchBridge_Peek(), "outside cancels without click-through");
  step();

  std::fill_n(&link_item_bow, 20, 0);
  std::fill_n(link_bottle_info, 4, 0);
  hud_cur_item = 0;
  for (int count = 0; count <= 1; ++count) {
    link_item_bow = count;
    hud_cur_item = count;
    QuickDraw_Step(0, Patched);
    Open();
    Click(-104, 52);
    Click(-104, 0);
    Require(TouchQuick_View() && TouchQuick_View()->count == count && !TouchQuick_View()->page &&
            !TouchQuick_View()->swap, "empty and single item cannot swap or page");
    Click();
    QuickDraw_Step(0, Patched);
    Require(!patches && !TouchQuick_Held(), "no phantom selection");
  }
}

static void Record(const RendererFuncs *draw) {
  const int style = std::atoi(std::getenv("TOUCH_STYLE"));
  const bool pad = style == 0, tap = style == 2 || style == 4;
  const bool es = std::getenv("TOUCH_ES") != nullptr;
  if (!draw) Require(!SDL_Init(SDL_INIT_EVENTS), "event queue");
  starting_probe = true;
  InitSimulation(false);
  starting_probe = false;
  ParseConfigFile("/dev/null");
  SetOverworld(2, false);
  std::fill_n(&link_item_bow, 20, 1);
  link_item_mirror = 2;
  link_item_bombs = 5;
  for (int i = 0; i < 4; ++i) link_bottle_info[i] = 2 + i;
  hud_cur_item = 2;
  Hud_UpdateEquippedItem();
  QuickDraw_Reset();
  exercise_items = true;
  Configure(pad ? kTouchDisabled : style > 2 ? kTouchInvisible : kTouchVisible, tap);
  PatchCommand('k');
  uint64_t trace[24];
  for (int i = 0; i < 24; ++i) {
    if (i == 1) {
      if (pad) {
        OpenWheel(8000);
        QuickButton(SDL_CONTROLLER_BUTTON_DPAD_LEFT, true, 8300);
        QuickButton(SDL_CONTROLLER_BUTTON_DPAD_LEFT, false, 8310);
        Aim(0, 0);
        Aim(-24000, 0);
      } else {
        Walk(true);
        Open();
        Require(TouchQuick_View()->count == 23, "full inventory");
        if (tap) Click(-104, -52);
        else Send(kTouchUp, 10, -104, -52);
        const auto *v = TouchQuick_View();
        Require(v && v->page == 2 && v->hot < 0 && v->latched, "wrap without equip");
        Click(-52, -52);
        Require(TouchQuick_View() && !*TouchQuick_View()->labels[7], "partial page empty cell");
        Send(kTouchDown, 1, -52, 0);
        Require(TouchQuick_View()->hot == 6, "last bottle targeted");
      }
    }
    if (i == 2) {
      if (pad) Trigger(0, 8500);
      else Send(kTouchUp, 5, -52, 0);
    }
    if (i == 3) {
      if (pad) Tap(9000);
      else { Walk(false); Swap(); }
    }
    // A recent pair now exists. Cancel both a swap and a highlighted
    // item with the final finger and with movement held independently.
    if (i == 4 && !pad) {
      for (int moving = 0; moving < 2; ++moving) {
        if (moving) Walk(true);
        for (int swap = 0; swap < 2; ++swap) {
          int dx = swap && tap ? -104 : 0, dy = swap ? 0 : -52;
          if (tap || !swap) {
            Open();
            Require(TouchQuick_View()->swap, "recent pair available before abort");
          }
          Send(tap || swap ? kTouchDown : kTouchMove, 5, dx, dy);
          if (!swap) Require(TouchQuick_View()->hot == 0, "live highlight before abort");
          Send(kTouchPointerAbort, 5, dx, dy);
          int held = 0x200 | (moving ? InputControlMask(3) : 0);
          Require(!TouchQuick_Held() && !TouchQuick_View() && !TouchBridge_TakeTick() &&
                  TouchBridge_Sample(0x200) == held, "abort preserves movement and physical hold");
          QuickDraw_Step(0, Patched);
          Require(!patches && Hud_QuickItem() == 2, "abort discards equip and swap");
        }
        if (moving) Walk(false);
      }
    }
    if (i == 4) {
      if (pad) { OpenWheel(9500); Aim(0, 0); Trigger(0, 9900); }
      else {
        Open();
        if (tap) Click();
        else { Send(kTouchMove, 10, 0, -45); Send(kTouchUp, 4, 3, 5); }
      }
    }
    if (i == 5) {
      if (pad) { OpenWheel(10000); Aim(0, -24000); Trigger(0, 10400); }
      else North();
    }
    if (i == 6) {
      if (pad) { OpenWheel(11000); QuickDraw_Cancel(); Trigger(0, 11400); }
      else {
        Open();
        Send(tap ? kTouchDown : kTouchMove, 5, 52, 0);
        Send(kTouchPointerAbort, 5, 52, 0);
        Require(!TouchQuick_Held() && !TouchBridge_TakeTick(), "interruption clears choice and tick");
      }
    }
    if (i == 7) { if (pad) Tap(12000); else Swap(); }
    // Start, Select, X, A, B and shoulders use ordinary step bits. Exercise
    // the same edges as inventory, map and confirmation navigation.
    int expected = (i == 1 || i == 2) ? InputControlMask(3) : 0;
    if (i >= 8 && i % 2 == 0) {
      const int actions[] = {5, 4, 8, 6, 7, 10, 11, 5};
      int offset = actions[(i - 8) / 2];
      expected = InputControlMask(offset);
      const auto &t = config.layout.targets[offset - 3];
      if (!pad) Click((int)t.x - 535, (int)t.y - 214);
    }
    int inputs = TouchBridge_Sample(pad ? expected : 0);
    Require(inputs == expected && !ZeldaRunFrame(inputs), "live logical input");
    trace[i] = GameplayDigest();
    std::printf("TRACE %d %016llx\n", i, (unsigned long long)trace[i]);
    if (draw && (!es || i % 3 == 1)) {
      Present(*draw, es, false);
      if (!es) Present(*draw, es, true);
      Require(GameplayDigest() == trace[i], "presentations leave simulation intact");
    }
    const int item[] = {2, 2, 24, 2, 2, 1, 1, 2};
    if (i < 8)
      Require(Hud_QuickItem() == item[i] && !link_item_in_hand && !link_position_mode &&
              link_bottle_info[3] == 5 && link_item_bombs == 5, "equip without use");
  }
  Require(SaveLoadSlot(kSaveLoad_Save, 28), "serialize actual recorder");
  if (!pad) North();
  Require(SaveLoadSlot(kSaveLoad_Replay, 28), "load real replay");
  Require(!TouchQuick_Held() && !TouchQuick_Available(), "replay closes input");
  for (int i = 0; i < 24; ++i)
    Require(ZeldaRunFrame(0x200) && GameplayDigest() == trace[i], "byte patch playback");
  if (!pad && !draw) Interruptions();
  TouchOverlay_Release(draw != nullptr);
  std::puts("PASS actual recorder and replay, 24 live and 24 replay steps");
}
}  // namespace TouchProbe

static void TestTouchQuick(const RendererFuncs *draw) { TouchProbe::Record(draw); }
