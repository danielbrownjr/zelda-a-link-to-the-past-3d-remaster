#include "touch_input.h"
#include "src/input_state.h"
#if defined(POCKET_TOUCH_CONFIG) && POCKET_TOUCH_GAMEPLAY
#include "src/touch_quick.h"
#endif
#include <math.h>
#include <stddef.h>

// Fixed synthetic test plane. Ordinary sessions do not install a layout.
const TouchLayout kTouchTestLayout = {
  800, 375, 9, {
    { kTouchMovement, 119, 254, 168, 168 },
    { 4, 260, 349, 96, 48 }, { 5, 540, 349, 96, 48 },  // Select, Start
    { 6, 739, 249, 56, 56 }, { 7, 681, 307, 56, 56 },  // A, B
    { 8, 681, 191, 56, 56 }, { 9, 623, 249, 56, 56 },  // X, Y
    { 10, 119, 115, 76, 48 }, { 11, 681, 115, 76, 48 },  // L, R
  }
};

static bool ValidLayout(const TouchLayout *layout) {
  if (layout->width <= 0 || layout->height <= 0 || layout->count <= 0 || layout->count > kTouchMaxTargets)
    return false;
  bool movement = false, quick = false;
  for (int i = 0; i < layout->count; i++) {
    const TouchTarget *a = &layout->targets[i];
    if (a->control == kTouchMovement) {
      if (movement) return false;
      movement = true;
    } else if (a->control == kTouchQD) {
      if (quick) return false;
      quick = true;
    } else if (a->control < 4 || !InputControlMask(a->control)) {
      return false;
    }
    if (!(a->width > 0 && a->height > 0 && a->x >= a->width / 2 && a->y >= a->height / 2 &&
          a->x + a->width / 2 <= layout->width && a->y + a->height / 2 <= layout->height))
      return false;
    for (int j = 0; j < i; j++) {
      const TouchTarget *b = &layout->targets[j];
      if (fabsf(a->x - b->x) < (a->width + b->width) / 2 &&
          fabsf(a->y - b->y) < (a->height + b->height) / 2)
        return false;
    }
  }
  return true;
}

bool TouchInput_Configure(TouchInput *input, const TouchLayout *layout) {
  TouchInput_Cancel(input);
  if (!layout || !ValidLayout(layout)) {
    input->layout = (TouchLayout){0};
    return layout == NULL;
  }
  input->layout = *layout;
  input->density = 1;  // standalone test layouts use dp
  return true;
}

void TouchInput_Cancel(TouchInput *input) {
  input->stream = (TouchStream){0};
}

static int FindPointer(const TouchStream *s, int id) {
  for (int i = 0; i < s->count; i++)
    if (s->contacts[i].id == id) return i;
  return -1;
}

// Check the entire snapshot first. A missing pointer or an orphan move
// cannot replace a lost up or synthesize a press.
static bool ValidPacket(const TouchStream *s, const TouchPacket *p) {
  if (p->count < 1 || p->count > kTouchMaxPointers || p->width <= 0 || p->height <= 0 || p->device < 0)
    return false;
  if (s->count && (s->device != p->device || s->width != p->width || s->height != p->height))
    return false;
  bool down = p->action == kTouchDown || p->action == kTouchPointerDown;
  if (p->count != s->count + down) return false;
  switch (p->action) {
  case kTouchDown:
  case kTouchUp:
    if (p->count != 1) return false;
    break;
  case kTouchPointerDown:
  case kTouchPointerUp:
    if (p->count == 1) return false;
    break;
  case kTouchPointerAbort:
  case kTouchMove:
    break;
  default:
    return false;
  }
  uint32_t seen = 0;
  bool changed = false;
  for (int i = 0; i < p->count; i++) {
    const TouchPoint *point = &p->points[i];
    if ((unsigned)point->id >= 32 || !isfinite(point->x) || !isfinite(point->y))
      return false;
    uint32_t bit = 1u << point->id;
    if (seen & bit) return false;
    seen |= bit;
    if (point->id == p->changed) changed = true;
    bool fresh = down && point->id == p->changed;
    if ((FindPointer(s, point->id) < 0) != fresh) return false;
  }
  return changed || p->action == kTouchMove;
}

static void Move(TouchStream *s, double x, double y) {
  // Eight sectors clockwise from north. Normalize each axis to pad radius.
  double radius2 = x * x + y * y;
  if (radius2 < (s->movement ? 0.22 * 0.22 : 0.30 * 0.30)) {
    s->movement = 0;
    return;
  }
  double angle = atan2(x, -y) * (4.0 / 3.141592653589793);
  if (s->movement && fabs(remainder(angle - s->sector, 8.0)) < 27.5 / 45.0)
    return;  // 5 degrees past the boundary, including the wrap around north
  s->sector = ((int)floor(angle + 0.5) + 8) % 8;
  static const int cardinal[] = {0, 3, 1, 2};  // Up, Right, Down, Left
  s->movement = InputControlMask(cardinal[s->sector / 2]);
  if (s->sector & 1) s->movement |= InputControlMask(cardinal[((s->sector + 1) % 8) / 2]);
}

static void Release(TouchInput *input, TouchContact *contact, bool intentional) {
  if (contact->target < 0) return;
  TouchStream *s = &input->stream;
  int control = input->layout.targets[contact->target].control;
  contact->target = -1;
  if (control == kTouchQD) return;
  if (control == kTouchMovement) {
    s->movement = 0;
    return;
  }
  uint16_t bit = InputControlMask(control);
  if (intentional && !(s->sampled & bit)) s->taps |= bit;
  if (!--s->owners[control]) {
    s->held &= ~bit;
    s->sampled &= ~bit;
  }
}

static void Acquire(TouchInput *input, int id, double x, double y) {
  TouchStream *s = &input->stream;
  TouchContact *contact = &s->contacts[s->count++];
  *contact = (TouchContact){ id, -1 };
  for (int i = 0; i < input->layout.count; i++) {
    const TouchTarget *t = &input->layout.targets[i];
#if defined(POCKET_TOUCH_CONFIG) && POCKET_TOUCH_GAMEPLAY
    // New contacts in a modal wheel may only acquire movement. The wheel
    // consumes the other downs by ID, never by a synthetic action mask.
    if (t->control != kTouchMovement && TouchQuick_Modal()) continue;
#endif
    double dx = x - t->x, dy = y - t->y;
    if (dx < -t->width / 2 || dx >= t->width / 2 || dy < -t->height / 2 || dy >= t->height / 2)
      continue;
    for (int j = 0; j < s->count - 1; j++)
      if (s->contacts[j].target == i) return;
    contact->target = i;
    if (t->control == kTouchQD) return;
    if (t->control == kTouchMovement) {
      Move(s, 2 * dx / t->width, 2 * dy / t->height);
    } else {
      s->owners[t->control]++;
      s->held |= InputControlMask(t->control);
    }
    return;
  }
}

bool TouchInput_Event(TouchInput *input, const TouchPacket *p) {
  TouchStream *s = &input->stream;
  if (!input->layout.count) return false;
  if (p->action == kTouchCancel) {
    TouchInput_Cancel(input);
    return true;
  }
  if (!ValidPacket(s, p)) {
    TouchInput_Cancel(input);
    return false;
  }
  if (!s->count) {
    s->device = p->device;
    s->width = p->width;
    s->height = p->height;
  }
  double scale_x = (double)input->layout.width / p->width;
  double scale_y = (double)input->layout.height / p->height;
  double action_slop = 10.0 * input->density;
  int fresh = -1;
  // Update old owners before acquisition so Android index order cannot
  // decide which targets are free. Retired contacts remain unclaimed.
  for (int i = 0; i < p->count; i++) {
    const TouchPoint *point = &p->points[i];
    int index = FindPointer(s, point->id);
    if (index < 0) {
      fresh = i;
      continue;
    }
    TouchContact *contact = &s->contacts[index];
    if (contact->target < 0) continue;
    const TouchTarget *t = &input->layout.targets[contact->target];
    double dx = point->x * scale_x - t->x, dy = point->y * scale_y - t->y;
    if (t->control == kTouchMovement)
      Move(s, 2 * dx / t->width, 2 * dy / t->height);
    else if (t->control != kTouchQD &&
             (fabs(dx) > t->width / 2 + action_slop || fabs(dy) > t->height / 2 + action_slop))
      Release(input, contact, false);
  }
  if (fresh >= 0) {
    const TouchPoint *point = &p->points[fresh];
    Acquire(input, point->id, point->x * scale_x, point->y * scale_y);
  } else if (p->action != kTouchMove) {
    int index = FindPointer(s, p->changed);
    Release(input, &s->contacts[index], p->action != kTouchPointerAbort);
    s->contacts[index] = s->contacts[--s->count];
  }
  return true;
}

uint16_t TouchInput_Peek(const TouchInput *input) {
  const TouchStream *s = &input->stream;
  return s->held | s->taps | s->movement;
}

int TouchInput_Sample(TouchInput *input, int physical) {
  TouchStream *s = &input->stream;
  int merged = physical | s->held | s->taps;
  if (!(physical & 0xf0)) merged |= s->movement;
  s->sampled = s->held;
  s->taps = 0;
  return merged;
}
