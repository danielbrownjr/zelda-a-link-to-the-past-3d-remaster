#include "quick_draw.h"
#include "config.h"
#include <SDL_gamecontroller.h>
#include "hud.h"
#include "variables.h"
#include "hd2d/settings.h"
#include <math.h>
#include <string.h>

#if defined(POCKET_TOUCH_CONFIG) && POCKET_TOUCH_GAMEPLAY
#define TOUCH_QUICK 1
#include "touch_quick.h"
#include "android/app/src/main/cpp/touch_session.h"
#include <stdio.h>
#endif

// No gesture, timing or history state belongs in emulated RAM.
static uint8 current, previous;
static bool live;
static struct {
  bool held, open, need_center;
  unsigned known_axes;
  int device, button, x, y;
  uint32_t start;
  QuickWheel wheel;
} gesture;
static struct {
  int device, button, count;
  uint8 slots[4];  // zero means tap. Drain the entire batch on the next step.
} pending;

// Consume matching ups even after losing ownership. In particular, repeated
// high trigger samples after focus regain cannot arm a second gesture.
static struct {
  int device;
  uint32_t mask;
} captured[8];

int QuickDraw_Binding(void) {
  static const int buttons[] = { kGamepadBtn_R2, kGamepadBtn_L2, kGamepadBtn_R1, kGamepadBtn_L1 };
  unsigned i = g_hd2d_prefs.quick_draw;
  if (i >= countof(buttons) || !GamepadButtonAvailable(buttons[i])) return -1;
  return buttons[i];
}

#ifdef TOUCH_QUICK
// One tag covers the held gesture and its batch. Physical and touch
// decisions cannot coexist in the four-entry queue.
static bool touch_owner;
#endif

void QuickDraw_Cancel(void) {
#ifdef TOUCH_QUICK
  if (touch_owner) TouchBridge_QuickTick(false);
  touch_owner = false;
#endif
  memset(&gesture, 0, sizeof(gesture));
  pending.count = 0;
}

void QuickDraw_Disconnect(int device) {
  QuickDraw_Cancel();
  for (int i = 0; i < countof(captured); ++i)
    if (captured[i].device == device) captured[i].mask = 0;
}

void QuickDraw_Reset(void) {
  QuickDraw_Cancel();
  current = previous = 0;
  live = false;
}

static bool InPlay(void) {
  return (main_module_index == 7 || main_module_index == 9 || main_module_index == 11) && !submodule_index;
}

static bool PlayerControl(void) {
  return InPlay() && !flag_custom_spell_anim_active && !flag_is_link_immobilized &&
         !flag_block_link_menu && !trigger_special_entrance && !is_archer_or_shovel_game &&
         !link_is_bunny_mirror && !link_player_handler_state && !link_item_in_hand &&
         !link_position_mode && !(button_mask_b_y & 0x40) && !(joypad1H_last & 0xf0) && !joypad1L_last;
}

static void Observe(void) {
  uint8 equipped = Hud_QuickItem();
  if (previous && !Hud_CanEquipQuick(previous)) previous = 0;
  if (equipped != current) {
    // Depletion may already have replaced the outgoing item in the HUD.
    // Keep the older valid choice unless it is the replacement itself.
    if (Hud_CanEquipQuick(current)) previous = current;
    if (previous == equipped) previous = 0;
    current = equipped;
  }
}

static void OpenWheel(void) {
  QuickWheel *w = &gesture.wheel;
  for (int slot = 1; slot <= kHudItem_Bottle4; ++slot)
    if (Hud_CanEquipQuick(slot)) w->items[w->count++] = slot;
  w->hot = -1;
  gesture.open = true;
}

static void Page(int direction) {
  QuickWheel *w = &gesture.wheel;
  int pages = (w->count + kQuickPageSize - 1) / kQuickPageSize;
  if (pages > 1) {
    w->page = (w->page + (direction > 0 ? 1 : pages - 1)) % pages;
    w->hot = -1;
  }
}

static bool Queue(int slot) {
  if (pending.count == countof(pending.slots)) {
    QuickDraw_Cancel();
    return false;
  }
  pending.device = gesture.device;
  pending.button = gesture.button;
  pending.slots[pending.count++] = slot;
  return true;
}

#ifdef TOUCH_QUICK
#include "touch_quick.inc"
#endif

// Live decisions enter the same step as the other recorder patches. The
// replay reader applies those bytes without consulting any of this state.
void QuickDraw_Step(int inputs, void (*record)(uint8 *, int)) {
  live = true;
  if (main_module_index < 6) current = previous = 0;
  // Observe committed equipment even while an ordinary L/R switch is held.
  // During module 14 the inventory cursor is only a provisional selection.
  if (InPlay()) Observe();
  if (!PlayerControl() || (inputs & ~0xf0)) {
    QuickDraw_Cancel();
    return;
  }
  if ((gesture.held && gesture.button != QuickDraw_Binding()) ||
      (pending.count && pending.button != QuickDraw_Binding())) QuickDraw_Cancel();
#ifdef TOUCH_QUICK
  if (touch_owner && !TouchValid()) QuickDraw_Cancel();
#endif
  for (int i = 0; i < pending.count; ++i) {
#ifdef TOUCH_QUICK
    // Invalidation can race the drain after the SDL marker was consumed.
    if (touch_owner && !TouchBridge_CurrentEpoch()) {
      QuickDraw_Cancel();
      return;
    }
#endif
    uint8 slot = pending.slots[i];
    uint8 choice = slot ? slot : current ? previous : 0;
#ifdef TOUCH_QUICK
    if (touch_owner && Hud_CanEquipQuick(choice) && choice != Hud_QuickItem())
      TouchBridge_QuickTick(true);
#endif
    Hud_EquipQuick(choice, record);
    Observe();
  }
  pending.count = 0;
#ifdef TOUCH_QUICK
  if (!gesture.held) touch_owner = false;
#endif
}

// SDL emits one changed axis at a time. Read both at press, scoped to the
// instance that owns this gesture. Never keep a controller handle across events.
static void SeedStick(int device) {
  SDL_GameController *pad = SDL_GameControllerFromInstanceID(device);
  if (pad && SDL_GameControllerGetAttached(pad) &&
      SDL_GameControllerHasAxis(pad, SDL_CONTROLLER_AXIS_RIGHTX) &&
      SDL_GameControllerHasAxis(pad, SDL_CONTROLLER_AXIS_RIGHTY)) {
    gesture.x = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_RIGHTX);
    gesture.y = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_RIGHTY);
    gesture.known_axes = 3;
  } else {
    gesture.need_center = true;
  }
}

static void Highlight(void) {
  if (gesture.known_axes != 3) return;
  QuickWheel *w = &gesture.wheel;
  double x = gesture.x, y = gesture.y, radius2 = x*x + y*y;
  if (radius2 < 10000.0 * 10000.0) {
    gesture.need_center = false;
    w->hot = -1;
    return;
  }
  if (gesture.need_center || (w->hot < 0 && radius2 < 16384.0 * 16384.0)) return;
  // Angle in eighth turns. Stay in the current sector for six degrees
  // beyond its edge, including where north wraps around.
  double angle = atan2(x, -y) * (4.0 / 3.141592653589793);
  if (w->hot >= 0 && fabs(remainder(angle - w->hot, 8.0)) < 28.5 / 45.0) return;
  w->hot = ((int)floor(angle + 0.5) + 8) % 8;
}

void QuickDraw_Tick(uint32_t ticks) {
#ifdef TOUCH_QUICK
  if (touch_owner) {
    TouchTick(ticks);
    return;
  }
#endif
  if (!gesture.held || gesture.open || ticks - gesture.start < kQuickHoldMs) return;
  OpenWheel();
  Highlight();
}

void QuickDraw_Axis(int device, bool horizontal, int value) {
#ifdef TOUCH_QUICK
  if (touch_owner) {
    if (value >= 16384 || value <= -16384) QuickDraw_Cancel();
    return;
  }
#endif
  if (!gesture.held) return;
  if (device != gesture.device) {
    if (value >= 16384 || value <= -16384) QuickDraw_Cancel();
    return;
  }
  if (horizontal) gesture.x = value;
  else gesture.y = value;
  gesture.known_axes |= horizontal ? 1 : 2;
  if (gesture.open || gesture.need_center) Highlight();
}

static void Release(uint32_t ticks) {
  QuickWheel *w = &gesture.wheel;
  int slot = 0;
  if (gesture.open) {
    if (w->hot < 0) return;
    slot = w->items[w->page * kQuickPageSize + w->hot];
    if (!Hud_CanEquipQuick(slot)) return;
  } else if (ticks - gesture.start >= kQuickHoldMs) {
    return;  // down and up arrived together after a stall, no tap
  }
  Queue(slot);
}

bool QuickDraw_Button(int device, int button, bool pressed, uint32_t ticks, bool allow) {
  if (button < 0 || button >= kGamepadBtn_Count) return false;
  uint32_t bit = 1u << button;
  int free_slot = -1;
  bool other_held = false;
  for (int i = 0; i < countof(captured); ++i) {
    if (!captured[i].mask) free_slot = i;
    else if (captured[i].device != device && (captured[i].mask & bit)) other_held = true;
    if (captured[i].device != device || !(captured[i].mask & bit)) continue;
    if (!pressed) {
      captured[i].mask &= ~bit;
#ifdef TOUCH_QUICK
      if (touch_owner) return true;  // an old captured up cannot release touch
#endif
      if (gesture.held && device == gesture.device && button == gesture.button) {
        if (allow && PlayerControl() && button == QuickDraw_Binding()) Release(ticks);
        memset(&gesture, 0, sizeof(gesture));
      }
    }
    return true;
  }
  if (!pressed) return false;
#ifdef TOUCH_QUICK
  if (touch_owner) {
    // Ordinary D-pad motion survives. Remapped actions still cancel in
    // HandleCommand. A physical QD press wins in either event order.
    if (button >= kGamepadBtn_DpadUp && button <= kGamepadBtn_DpadRight) return false;
    QuickDraw_Cancel();
  }
#endif
  bool conflict = other_held || (gesture.held && device != gesture.device) ||
                  (pending.count && device != pending.device);
  if (conflict || !allow || free_slot < 0) QuickDraw_Cancel();
  if (!allow || free_slot < 0) return false;

  QuickWheel *w = &gesture.wheel;
  if (gesture.open && (button == kGamepadBtn_DpadLeft || button == kGamepadBtn_DpadRight)) {
    int pages = (w->count + kQuickPageSize - 1) / kQuickPageSize;
    if (pages > 1) {
      Page(button == kGamepadBtn_DpadRight ? 1 : -1);
      gesture.need_center = true;
      w->hot = -1;
      Highlight();
    }
  } else if (button == QuickDraw_Binding()) {
    if (!conflict && live && PlayerControl()) {
      gesture.held = true;
      gesture.device = device;
      gesture.button = button;
      gesture.start = ticks;
      SeedStick(device);
    }
  } else {
    QuickDraw_Cancel();
    return false;
  }
  captured[free_slot].device = device;
  captured[free_slot].mask = bit;
  return true;
}

const QuickWheel *QuickDraw_View(void) {
#ifdef TOUCH_QUICK
  if (touch_owner) return NULL;  // the final pass owns this wheel
#endif
  return gesture.open ? &gesture.wheel : NULL;
}

const char *QuickDraw_Name(int slot) {
  static const char *const labels[] = {
    "", "BOW", "BOOMERANG", "HOOKSHOT", "BOMBS", "POWDER", "FIRE ROD", "ICE ROD",
    "BOMBOS", "ETHER", "QUAKE", "LAMP", "HAMMER", "FLUTE", "NET", "BOOK", "",
    "SOMARIA", "BYRNA", "CAPE", "MIRROR"
  };
  static const char *const bottles[] = { "", "BOTTLE", "EMPTY", "RED", "GREEN", "BLUE", "FAIRY", "BEE", "GOOD BEE" };
  if (slot <= 0 || slot > kHudItem_Bottle4 || !Hud_CanEquipQuick(slot)) return "";
  if (slot >= kHudItem_Bottle1) return bottles[link_bottle_info[slot - kHudItem_Bottle1]];
  if (slot == kHudItem_Flute && link_item_flute == 1) return "SHOVEL";
  if (slot == kHudItem_Mushroom && link_item_mushroom == 1) return "MUSHROOM";
  return labels[slot];
}
