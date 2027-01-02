// Linux host test of the game-thread router, with no SDL, JNI or game data.
#include "touch_input.h"
#include "src/input_state.h"
#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>

enum { kUp = 0x10, kDown = 0x20, kLeft = 0x40, kRight = 0x80, kA = 0x100, kB = 1, kY = 2 };
static const int masks[] = { kUp, kDown, kLeft, kRight, 4, 8, kA, kB, 512, kY, 1024, 2048 };

static TouchPacket Down(int id, float x, float y) {
  return (TouchPacket){.action = kTouchDown, .device = 3, .changed = id, .count = 1,
                       .width = 800, .height = 375, .points = {{id, x, y}}};
}

static void Send(TouchInput *input, TouchPacket *p, int action, int changed) {
  p->action = action;
  p->changed = changed;
  assert(TouchInput_Event(input, p));
}

static void Reject(TouchInput *input, const TouchPacket *p) {
  assert(!TouchInput_Event(input, p));
  assert(!input->stream.count && !TouchInput_Peek(input));
}

static void CommandsAndDisabled(void) {
  TouchInput input = {0};
  TouchPacket p = Down(7, 739, 249);
  Reject(&input, &p);
  for (int mask = 0; mask < 4096; mask++)
    assert(TouchInput_Sample(&input, mask) == mask);
  for (int i = 0; i < 12; i++) assert(InputControlMask(i) == masks[i]);
  assert(!InputControlMask(INT_MIN) && !InputControlMask(-1) && !InputControlMask(INT_MAX));
  for (int i = 12; i < 1024; i++) assert(!InputControlMask(i));

  TouchLayout layout = kTouchTestLayout;
  assert(TouchInput_Configure(&input, &layout));
  layout.targets[1].control = 12;
  assert(TouchInput_Event(&input, &p));  // configuration was copied
  assert(TouchInput_Sample(&input, 0) == kA);
  assert(!TouchInput_Configure(&input, &layout));
  Reject(&input, &p);
  layout.targets[1].control = 0;
  assert(!TouchInput_Configure(&input, &layout));
  layout.targets[1] = layout.targets[2];
  assert(!TouchInput_Configure(&input, &layout));  // overlapping targets
  layout.targets[1].x = NAN;
  assert(!TouchInput_Configure(&input, &layout));
  layout = kTouchTestLayout;
  layout.count = kTouchMaxTargets + 1;
  assert(!TouchInput_Configure(&input, &layout));

  assert(TouchInput_Configure(&input, &kTouchTestLayout));
  assert(TouchInput_Event(&input, &p));
  assert(TouchInput_Configure(&input, NULL));
  Reject(&input, &p);
  puts("PASS control allowlist, geometry validation and disabled physical equivalence");
}

static void MoveTo(TouchInput *input, TouchPacket *p, float x, float y, int expected) {
  p->points[0].x = 119 + x;
  p->points[0].y = 254 + y;
  Send(input, p, kTouchMove, -1);
  assert(TouchInput_Peek(input) == expected);
}

static void Movement(void) {
  TouchInput input = {0};
  assert(TouchInput_Configure(&input, &kTouchTestLayout));
  TouchPacket p = Down(12, 119, 254);
  assert(TouchInput_Event(&input, &p));
  assert(!TouchInput_Peek(&input));
  MoveTo(&input, &p, 0, -25, 0);
  MoveTo(&input, &p, 0, -26, kUp);  // enter at 30% of 84
  MoveTo(&input, &p, 0, -19, kUp);
  MoveTo(&input, &p, 0, -18, 0);  // leave below 22%
  MoveTo(&input, &p, 0, -60, kUp);
  MoveTo(&input, &p, -28, -60, kUp);  // 25 degrees, wrap around north
  MoveTo(&input, &p, 28, -60, kUp);
  MoveTo(&input, &p, 33, -60, kUp | kRight);
  MoveTo(&input, &p, 22, -60, kUp | kRight);
  MoveTo(&input, &p, 800, 0, kRight);  // capture beyond surface
  MoveTo(&input, &p, 60, 60, kRight | kDown);
  MoveTo(&input, &p, 0, 60, kDown);
  MoveTo(&input, &p, -60, 60, kLeft | kDown);
  MoveTo(&input, &p, -60, 0, kLeft);
  MoveTo(&input, &p, -60, -60, kLeft | kUp);
  Send(&input, &p, kTouchUp, 12);
  assert(TouchInput_Sample(&input, 0) == 0);
  p = Down(29, 1478, 747);
  p.width *= 2;
  p.height *= 3;
  assert(TouchInput_Event(&input, &p));
  assert(TouchInput_Peek(&input) == kA);
  puts("PASS eight sectors, angular and radial hysteresis, outside drag and nonuniform scaling");
}

static void MixedOwners(void) {
  TouchInput input = {0};
  assert(TouchInput_Configure(&input, &kTouchTestLayout));
  TouchPacket p = Down(12, 150, 223);
  assert(TouchInput_Event(&input, &p));
  p.points[1] = p.points[0];
  p.points[0] = (TouchPoint){7, 681, 307};
  p.count = 2;
  Send(&input, &p, kTouchPointerDown, 7);
  p.points[2] = (TouchPoint){2, 623, 249};
  p.count = 3;
  Send(&input, &p, kTouchPointerDown, 2);
  for (int n = 0; n < 120; n++)
    assert(TouchInput_Sample(&input, 0) == (kUp | kRight | kB | kY));
  assert(TouchInput_Sample(&input, kLeft | kB) == (kLeft | kB | kY));
  Send(&input, &p, kTouchPointerUp, 7);
  assert(TouchInput_Sample(&input, kB) == (kUp | kRight | kB | kY));
  assert(TouchInput_Sample(&input, 0) == (kUp | kRight | kY));
  p.points[0] = p.points[2];
  p.count = 2;
  Send(&input, &p, kTouchPointerAbort, 2);
  assert(TouchInput_Sample(&input, 0) == (kUp | kRight));
  p.points[0] = (TouchPoint){7, 739, 249};  // ID reused before final up
  Send(&input, &p, kTouchPointerDown, 7);
  assert(TouchInput_Sample(&input, kA) == (kUp | kRight | kA));
  assert(TouchInput_Sample(&input, 0) == (kUp | kRight | kA));
  TouchInput_Cancel(&input);
  assert(TouchInput_Sample(&input, kA) == kA);
  Reject(&input, &p);

  TouchLayout layout = kTouchTestLayout;
  layout.targets[3].control = 7;  // A and B both contribute to B
  assert(TouchInput_Configure(&input, &layout));
  p = Down(1, 739, 249);
  assert(TouchInput_Event(&input, &p));
  p.points[1] = (TouchPoint){2, 681, 307};
  p.count = 2;
  Send(&input, &p, kTouchPointerDown, 2);
  assert(input.stream.owners[7] == 2 && TouchInput_Sample(&input, 0) == kB);
  Send(&input, &p, kTouchPointerUp, 2);
  assert(input.stream.owners[7] == 1 && TouchInput_Peek(&input) == kB);
  p.count = 1;
  Send(&input, &p, kTouchUp, 1);
  assert(!TouchInput_Peek(&input));
  puts("PASS simultaneous movement plus B/Y, physical priority, independent holds, ID reuse and aliases");
}

static void PulsesAndCapture(void) {
  TouchInput input = {0};
  assert(TouchInput_Configure(&input, &kTouchTestLayout));
  TouchPacket p = Down(31, 739, 249);
  for (int n = 0; n < 2; n++) {
    Send(&input, &p, kTouchDown, 31);
    Send(&input, &p, kTouchUp, 31);
  }
  assert(TouchInput_Peek(&input) == kA);
  assert(TouchInput_Sample(&input, kB) == (kA | kB));
  assert(!TouchInput_Sample(&input, 0));
  Send(&input, &p, kTouchDown, 31);
  Send(&input, &p, kTouchUp, 31);
  TouchPacket cancel = {.action = kTouchCancel};
  assert(TouchInput_Event(&input, &cancel));
  assert(!TouchInput_Sample(&input, 0));
  Send(&input, &p, kTouchDown, 31);
  p.points[0].x += 38;
  Send(&input, &p, kTouchMove, -1);
  assert(TouchInput_Peek(&input) == kA);
  p.points[0].x += 1;
  Send(&input, &p, kTouchUp, 31);
  assert(!TouchInput_Sample(&input, 0));  // final coordinates matter

  p = Down(5, 681, 307);
  assert(TouchInput_Event(&input, &p));
  p.count = 2;
  p.points[1] = (TouchPoint){8, 681, 307};
  Send(&input, &p, kTouchPointerDown, 8);
  assert(input.stream.owners[7] == 1);
  Send(&input, &p, kTouchPointerAbort, 5);
  p.count = 1;
  p.points[0] = p.points[1];
  Send(&input, &p, kTouchMove, -1);
  assert(!TouchInput_Peek(&input));  // ignored contact cannot take over
  Send(&input, &p, kTouchUp, 8);
  p = Down(3, 400, 100);
  assert(TouchInput_Event(&input, &p));
  p.points[0] = (TouchPoint){3, 739, 249};
  Send(&input, &p, kTouchMove, -1);
  Send(&input, &p, kTouchUp, 3);
  assert(!TouchInput_Peek(&input));
  puts("PASS short taps fold once, cancellation drops pending work, no slide-in or takeover");
}

static void Malformed(void) {
  TouchInput input = {0};
  assert(TouchInput_Configure(&input, &kTouchTestLayout));
  for (int n = 0; n < 14; n++) {
    TouchPacket p = Down(9, 739, 249);
    assert(TouchInput_Event(&input, &p));
    p.action = kTouchMove;
    switch (n) {
    case 0: p.count = 0; break;
    case 1: p.count = kTouchMaxPointers + 1; break;
    case 2: p.device++; break;
    case 3: p.width++; break;
    case 4: p.height = 0; break;
    case 5: p.points[0].id = -1; break;
    case 6: p.points[0].id = 32; break;
    case 7: p.points[0].x = NAN; break;
    case 8: p.points[0].y = INFINITY; break;
    case 9: p.action = kTouchUp; p.changed = 6; break;
    case 10: p.action = kTouchDown; break;
    case 11: p.action = 99; break;
    case 12: p.action = kTouchPointerDown; p.count = 2; p.points[1] = p.points[0]; break;
    case 13: p.points[0].id = 1; break;
    }
    Reject(&input, &p);
    p = Down(9, 739, 249);
    p.action = kTouchMove;
    Reject(&input, &p);
    p.action = kTouchUp;
    Reject(&input, &p);
  }
  puts("PASS malformed snapshots, orphan movement and stale releases fail closed");
}

static uint32_t seed = 0x41554354;
static unsigned Random(void) {
  seed = seed * 1664525u + 1013904223u;
  return seed >> 8;
}

static void Shuffle(TouchPacket *p) {
  for (int i = 1; i < p->count; i++) {
    int j = Random() % (i + 1);
    TouchPoint point = p->points[i];
    p->points[i] = p->points[j];
    p->points[j] = point;
  }
}

static void SeededStreams(void) {
  TouchInput input = {0};
  assert(TouchInput_Configure(&input, &kTouchTestLayout));
  for (int trial = 0; trial < 1000; trial++) {
    TouchPacket p = {.width = 800, .height = 375, .device = trial % 8};
    int expected = 0, by_id[32] = {0}, count = 2 + Random() % 9;
    int base = Random() % 32, start = Random() % 10;
    for (int n = 0; n < count; n++) {
      int slot = (start + n) % 10, id = (base + 7 * n) % 32;
      TouchPoint point = {id, 400, 100};
      if (slot == 0) {
        point = (TouchPoint){id, 150, 223};
        by_id[id] = kUp | kRight;
      } else if (slot < 9) {
        TouchTarget t = kTouchTestLayout.targets[slot];
        point = (TouchPoint){id, t.x, t.y};
        by_id[id] = masks[t.control];
      }
      p.points[p.count++] = point;
      Shuffle(&p);
      Send(&input, &p, n ? kTouchPointerDown : kTouchDown, id);
      expected |= by_id[id];
      assert(TouchInput_Sample(&input, 0) == expected);
    }
    while (p.count) {
      Shuffle(&p);
      Send(&input, &p, kTouchMove, -1);
      assert(TouchInput_Sample(&input, 0) == expected);
      if (Random() % 13 == 0) {
        Send(&input, &p, kTouchCancel, -1);
        break;
      }
      int index = Random() % p.count, id = p.points[index].id;
      Send(&input, &p, p.count == 1 ? kTouchUp : Random() % 2 ? kTouchPointerUp : kTouchPointerAbort, id);
      p.points[index] = p.points[--p.count];
      expected &= ~by_id[id];
      assert(TouchInput_Sample(&input, 0) == expected);
    }
    assert(!input.stream.count && !TouchInput_Peek(&input));
  }
  puts("PASS 1000 seeded 2-10 pointer streams, reordered indices, random release and cancellation");
}

int main(void) {
  CommandsAndDisabled();
  Movement();
  MixedOwners();
  PulsesAndCapture();
  Malformed();
  SeededStreams();
}
