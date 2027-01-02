// Exercise the production SPSC slots, SDL marker order and clock mapping.
// No window, input device, JNI VM, game assets or test clock required.
#include "touch_bridge.c"
#include <assert.h>
#include <stdio.h>

static TouchPacket down = {
  .device = 4, .action = kTouchDown, .changed = 7, .count = 1,
  .points = {{7, 681, 307}},
};

static SDL_Event Next(void) {
  SDL_Event e;
  assert(SDL_PeepEvents(&e, 1, SDL_GETEVENT, marker, marker) == 1);
  return e;
}

static void Deliver(void) {
  SDL_Event e = Next();
  assert(TouchBridge_Event(&e));
}

static int SDLCALL Reject(void *arg, SDL_Event *e) {
  (void)arg;
  return e->type != marker;
}

static void ClockAndOrder(void) {
  uint64_t token = TouchBridge_Begin(800, 375, 9000);
  assert(token);
  producer.ticks = UINT32_MAX - 5;
  producer.valid_from = 8999;
  assert(TouchBridge_Post(token, 8999, &down));
  TouchPacket up = down;
  up.action = kTouchUp;
  assert(TouchBridge_Post(token, 9008, &up));
  assert(slots[0].ticks == UINT32_MAX - 6 && slots[1].ticks == 2);
  assert(slots[0].session == (token >> 32) && slots[0].generation == (uint32_t)token);
  assert(!TouchBridge_Peek());  // a future marker must not change this step
  Deliver();
  assert(TouchBridge_Peek() == 1);
  Deliver();
  assert(TouchBridge_Begin(800, 375, 9009) == token);
  assert(TouchBridge_Sample(0) == 1 && TouchBridge_Sample(0) == 0);

  assert(TouchBridge_Post(token, 9010, &down));
  Deliver();
  assert(!TouchBridge_Post(token, 9009, &up));
  assert(!TouchBridge_Sample(0));
  assert(!TouchBridge_Post(token, 9012, &up));
  token = TouchBridge_Begin(800, 375, 9020);
  assert(TouchBridge_Post(token, 9020, &down));
  assert(TouchBridge_Post(token, 9021, &up));
  SDL_Event missing = Next();
  Deliver();  // out-of-order marker aborts the generation
  assert(TouchBridge_Event(&missing));
  assert(!TouchBridge_Peek() && !TouchBridge_Post(token, 9022, &down));
  puts("PASS ordered markers, session identity, clock wrap, regression and sequence gap");
}

static void Failures(void) {
  uint64_t token = TouchBridge_Begin(800, 375, 10000);
  assert(TouchBridge_Post(token, 10000, &down));
  Deliver();
  assert(TouchBridge_Sample(0) == 1);
  TouchPacket move = down;
  move.action = kTouchMove;
  for (int i = 0; i < 128; i++) assert(TouchBridge_Post(token, 10001 + i, &move));
  assert(!TouchBridge_Post(token, 10129, &move));
  assert(TouchBridge_Sample(0x100) == 0x100);
  uint64_t next = TouchBridge_Begin(800, 375, 10200);
  assert(next && next != token && TouchBridge_Post(next, 10201, &down));
  for (int i = 0; i < 128; i++) Deliver();
  assert(!TouchBridge_Peek());
  Deliver();
  assert(TouchBridge_Peek() == 1);
  SDL_SetEventFilter(Reject, NULL);
  assert(!TouchBridge_Post(next, 10202, &move));
  SDL_SetEventFilter(NULL, NULL);
  assert(!TouchBridge_Sample(0));
  assert(atomic_load(&read_pos) == atomic_load(&written));
  puts("PASS 128 pending packets, overflow, stale markers and failed SDL push");
}

static void Invalidation(void) {
  uint64_t a = TouchBridge_Begin(800, 375, 11000);
  assert(TouchBridge_Post(a, 11002, &down));
  Deliver();
  uint64_t b = TouchBridge_Begin(1600, 750, 11003);
  assert(a != b && !TouchBridge_Peek());
  assert(!TouchBridge_Post(a, 11004, &down));
  TouchPacket scaled = down;
  scaled.points[0].x *= 2;
  scaled.points[0].y *= 2;
  assert(TouchBridge_Post(b, 11004, &scaled));
  Deliver();
  TouchBridge_Invalidate(a);
  assert(TouchBridge_Sample(0) == 1);
  assert(TouchBridge_Post(b, 11005, &scaled));  // duplicate down
  Deliver();
  assert(!TouchBridge_Peek() && !TouchBridge_Post(b, 11006, &scaled));
  b = TouchBridge_Begin(800, 375, 12000);
  assert(TouchBridge_Post(b, 12000, &down));
  Deliver();
  TouchBridge_Invalidate(b);  // UI interruption, no draw or up
  assert(TouchBridge_Sample(0x80) == 0x80);
  b = TouchBridge_Begin(800, 375, 12001);
  assert(TouchBridge_Post(b, 12002, &down));
  Deliver();
  TouchBridge_SetActive(false);
  assert(!TouchBridge_Begin(800, 375, 12003) && !TouchBridge_Peek());
  assert(!TouchBridge_Post(b, 12004, &down));
  TouchBridge_SetActive(true);
  uint64_t current = TouchBridge_Begin(800, 375, 20000);
  assert(current && producer.valid_from > 0);
  assert(!TouchBridge_Post(current, producer.valid_from - 1, &down));
  assert(!TouchBridge_Peek());
  TouchBridge_SetActive(false);
  puts("PASS resize, stale token, malformed stream, UI invalidation, disable and delayed down");
}

int main(void) {
  assert(!TouchBridge_Begin(800, 375, 1000));
  assert(!SDL_Init(SDL_INIT_EVENTS));
  TouchBridge_SetActive(true);
  assert(Java_com_danielbrownjr_pockethyrule_TouchSurfaceBridge_enabled(NULL, NULL) ==
         POCKET_TOUCH_TEST_LAYOUT);
  if (POCKET_TOUCH_TEST_LAYOUT) {
    ClockAndOrder();
    Failures();
    Invalidation();
  } else {
    assert(!marker && !TouchBridge_Begin(800, 375, 1001));
    assert(!TouchBridge_Post(1, 1002, &down));
    assert(!TouchBridge_Event(&(SDL_Event){.type = SDL_FINGERDOWN}));
    for (int i = 0; i < 4096; i++) assert(TouchBridge_Sample(i) == i);
    puts("PASS default build has no marker, session, interception or input change");
  }
  SDL_Quit();
}
