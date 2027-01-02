// Included by quick_draw.c only in integrated touch builds. The physical
// and touch paths share gesture.wheel, eligibility, history and Step.
static struct {
  int pointer, down, rail;
  float x, y, last_x, last_y;
  bool latched, moved;
  uint32_t inventory;
  uint8 variants[9];
  TouchQuickView view;
} finger;

bool TouchQuick_Held(void) { return touch_owner && gesture.held; }
bool TouchQuick_Modal(void) { return TouchQuick_Held() && gesture.open; }

void TouchQuick_Retire(void) {
  if (touch_owner) QuickDraw_Cancel();
}

static uint32_t Inventory(uint8 variants[9]) {
  uint32_t mask = 0;
  for (int i = 1; i <= kHudItem_Bottle4; ++i)
    if (Hud_CanEquipQuick(i)) mask |= 1u << i;
  // Bottle contents, the shovel/flute and mushroom/powder can change
  // without changing the set of owned slots. Never equip a stale label.
  memcpy(variants, link_bottle_info, 4);
  variants[4] = link_item_flute;
  variants[5] = link_item_mushroom;
  variants[6] = link_item_boomerang;
  variants[7] = link_item_bow;
  variants[8] = link_item_mirror;
  return mask;
}

static bool TouchValid(void) {
  uint8 variants[9];
  return TouchBridge_CurrentEpoch() && PlayerControl() && !Hd2dSettings_Busy() &&
         QuickDraw_Binding() == (gesture.held ? gesture.button : pending.button) &&
         Inventory(variants) == finger.inventory && !memcmp(variants, finger.variants, sizeof(variants));
}

bool TouchQuick_Available(void) {
  return live && PlayerControl() && QuickDraw_Binding() >= 0 && !Hd2dSettings_Busy() &&
         (touch_owner || (!gesture.held && !pending.count));
}

static bool CanSwap(void) {
  return current && current != previous && Hud_CanEquipQuick(current) && Hud_CanEquipQuick(previous);
}

static void LabelPage(void) {
  const QuickWheel *w = &gesture.wheel;
  for (int i = 0; i < 8; ++i) {
    int slot = w->items[w->page * 8 + i];
    char *label = finger.view.labels[i];
    if (slot >= kHudItem_Bottle1)
      snprintf(label, sizeof(finger.view.labels[i]), "%d %s", slot - kHudItem_Bottle1 + 1, QuickDraw_Name(slot));
    else
      snprintf(label, sizeof(finger.view.labels[i]), "%s", QuickDraw_Name(slot));
  }
}

const TouchQuickView *TouchQuick_View(void) {
  // Sampling for a skipped or extra presentation must never change
  // the pending decision. Tick, event dispatch and Step retire it.
  if (!TouchQuick_Modal() || !TouchValid()) return NULL;
  const QuickWheel *w = &gesture.wheel;
  TouchQuickView *v = &finger.view;
  v->count = w->count;
  v->page = w->page;
  v->hot = w->hot;
  v->swap = CanSwap();
  v->latched = finger.latched;
  v->pressed = finger.latched ? finger.down : finger.rail;
  return v;
}

static void AimFinger(float x, float y);

static void TouchTick(uint32_t now) {
  if (!TouchValid()) {
    QuickDraw_Cancel();
    return;
  }
  if (!gesture.held || gesture.open || TouchSession_Current()->tap_select) return;
  int32_t elapsed = (int32_t)(now - gesture.start);
  if (elapsed >= kQuickHoldMs) {
    OpenWheel();
    LabelPage();
    AimFinger(finger.last_x, finger.last_y);
  }
}

// Targets are half-open cells in the very same surface as the controller.
// No directional hit testing is used for the second tap.
static int Cell(float x, float y) {
  const float *w = TouchSession_Current()->wheel;
  float dx = (x - w[0]) / w[2], dy = (y - w[1]) / w[2];
  if (dx < -2.5f || dx >= 2.5f || dy < -1.5f || dy >= 1.5f) return -1;
  int col = (int)floorf(dx + .5f), row = (int)floorf(dy + .5f);
  if (col == 2 * w[3]) return kWheelSwap + row;
  if (col < -1 || col > 1) return -1;
  static const int cells[] = {7, 0, 1, 6, kWheelCancel, 2, 5, 4, 3};
  return cells[4 + 3 * row + col];
}

static bool Selectable(int index) {
  return (unsigned)index < 8 && Hud_CanEquipQuick(gesture.wheel.items[8 * gesture.wheel.page + index]);
}

static void AimFinger(float x, float y) {
  QuickWheel *w = &gesture.wheel;
  double dx = (x - finger.x) / TouchSession_Current()->density;
  double dy = (y - finger.y) / TouchSession_Current()->density;
  double r2 = dx * dx + dy * dy;
  int cell = Cell(x, y);
  finger.rail = -1;
  // A 48 dp full-scale radial throw with a 24 dp engage point.
  // Returning inside the smaller radius explicitly cancels the aim.
  const double neutral = 48.0 * 10000 / 32767;
  if (r2 < neutral * neutral) {
    w->hot = -1;
    return;
  }
  if (cell == kWheelSwap) {
    // Swap is disabled during a hold. Never interpret it as east or west.
    w->hot = -1;
    return;
  }
  if (r2 >= 24 * 24 && (cell == kWheelPrev || cell == kWheelNext)) {
    finger.rail = cell;
    w->hot = -1;
    return;
  }
  // The wheel can be clamped away from the thumb by safe areas. A
  // deliberate move onto a label must win over its displaced bearing.
  // Retain the chosen label slightly farther out to avoid edge chatter.
  const float *wheel = TouchSession_Current()->wheel;
  float u = (x - wheel[0]) / wheel[2], v = (y - wheel[1]) / wheel[2];
  float du = u - roundf(u), dv = v - roundf(v);
  if (cell == kWheelCancel &&
      hypotf(x - wheel[0], y - wheel[1]) < neutral * TouchSession_Current()->density) {
    w->hot = -1;
    finger.rail = kWheelCancel;
    return;
  }
  if (w->hot < 0 && r2 < 24 * 24) return;
  float radius = w->hot == cell ? .42f : .30f;
  if ((unsigned)cell < 8 && du * du + dv * dv <= radius * radius) {
    w->hot = Selectable(cell) ? cell : -1;
    return;
  }
  double angle = atan2(dx, -dy) * (4.0 / 3.141592653589793);
  if (w->hot >= 0 && fabs(remainder(angle - w->hot, 8.0)) < 28.5 / 45.0) return;
  int hot = ((int)floor(angle + .5) + 8) % 8;
  w->hot = Selectable(hot) ? hot : -1;
}

static void CloseTouch(void) {
  memset(&gesture, 0, sizeof(gesture));
  if (!pending.count) touch_owner = false;
  finger.pointer = -1;
}

static void Choose(int index) {
  if (index == kWheelPrev || index == kWheelNext) {
    bool multiple = gesture.wheel.count > 8;
    if (multiple) Page(index == kWheelNext ? 1 : -1);
    gesture.wheel.hot = -1;
    finger.latched = true;
    finger.pointer = finger.down = finger.rail = -1;
    LabelPage();
    TouchBridge_QuickTick(multiple);
    return;
  }
  if (index == kWheelSwap && CanSwap()) Queue(0);
  else if (Selectable(index)) Queue(gesture.wheel.items[gesture.wheel.page * 8 + index]);
  else TouchBridge_QuickTick(false);
  CloseTouch();
}

void TouchQuick_Event(const TouchInput *input, const TouchPacket *p) {
  const TouchStream *s = &input->stream;
  if (p->action == kTouchCancel || (TouchInput_Peek(input) & ~0xf0)) {
    TouchQuick_Retire();
    return;
  }
  if (touch_owner) TouchTick(p->ticks);
  bool down = p->action == kTouchDown || p->action == kTouchPointerDown;
  bool up = p->action == kTouchUp || p->action == kTouchPointerUp;
  if (p->action == kTouchPointerAbort && touch_owner && finger.pointer == p->changed) {
    TouchQuick_Retire();
    return;
  }
  int target = down ? s->contacts[s->count - 1].target : -1;
  int control = target >= 0 ? input->layout.targets[target].control : -3;
  int id = down ? p->changed : finger.pointer;
  const TouchPoint *pt = NULL;
  for (int i = 0; i < p->count; ++i)
    if (p->points[i].id == id) pt = &p->points[i];
  if (!pt) return;
  float x = pt->x * ((float)input->layout.width / p->width);
  float y = pt->y * ((float)input->layout.height / p->height);
  if (down) {
    if (control == kTouchMovement) return;
    if (TouchQuick_Modal() && finger.latched && finger.pointer < 0) {
      int hit = Cell(x, y);
      if (hit < 0) {
        TouchQuick_Retire();
        return;
      }
      finger.pointer = id;
      finger.down = hit;
      gesture.wheel.hot = Selectable(hit) ? hit : -1;
      TouchSession_Acquired();
    } else {
      if (control != kTouchQD || gesture.held || !TouchQuick_Available()) return;
      touch_owner = true;
      gesture.held = true;
      gesture.button = QuickDraw_Binding();
      gesture.start = p->ticks;
      finger.inventory = Inventory(finger.variants);
      finger.pointer = id;
      finger.down = finger.rail = -1;
      finger.latched = finger.moved = false;
      TouchSession_Acquired();
    }
    finger.x = finger.last_x = x;
    finger.y = finger.last_y = y;
    return;
  }
  if (!TouchQuick_Held() || finger.pointer < 0 || (up && p->changed != finger.pointer)) return;
  finger.last_x = x;
  finger.last_y = y;
  float slop = 16 * TouchSession_Current()->density;
  if (fabsf(x - finger.x) > slop || fabsf(y - finger.y) > slop) finger.moved = true;
  if (finger.latched) {
    if (Cell(x, y) != finger.down) {
      finger.down = -1;
      gesture.wheel.hot = -1;
    }
    if (!up) return;
    int hit = finger.down;
    finger.down = finger.pointer = -1;
    if (Selectable(hit) || hit == kWheelCancel || hit == kWheelPrev || hit == kWheelNext ||
        (hit == kWheelSwap && CanSwap())) Choose(hit);
    return;
  }
  if (TouchSession_Current()->tap_select) {
    if (!up) return;
    if (finger.moved) {
      CloseTouch();
      return;
    }
    OpenWheel();
    LabelPage();
    finger.latched = true;
    finger.pointer = -1;
    return;
  }
  // A delayed UI delivery may cross a frame tick. Use the source clock.
  if (up && p->ticks - gesture.start < kQuickHoldMs) {
    if (!finger.moved && CanSwap()) Queue(0);
    CloseTouch();
    return;
  }
  if (gesture.open) {
    int before = gesture.wheel.hot;
    AimFinger(x, y);
    if (up) Choose(finger.rail >= 0 ? finger.rail : gesture.wheel.hot);
    else if (before != gesture.wheel.hot) TouchBridge_QuickTick(gesture.wheel.hot >= 0);
  }
}
