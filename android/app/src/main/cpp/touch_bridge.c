#include "touch_bridge.h"
#include <jni.h>
#include <stdatomic.h>

// The SDL event is an ordered marker, never a pointer to Java or queue
// storage. Only the UI writes slots and only the SDL thread retires them.
// Publishing a slot precedes pushing its marker. A rejected push aborts
// the entire generation, so losing an up cannot leave an action held.
enum { kCapacity = 128 };
static TouchPacket slots[kCapacity];
_Static_assert(sizeof(slots) <= 128 * 1024, "Touch queue budget");
static _Atomic uint32_t written, read_pos, generation;
static Uint32 marker;
static _Atomic uint64_t opened;

// Only the game thread changes the low bit (1 = admitting input). Either
// thread may invalidate by advancing two, without reopening a closed gate.
static struct {
  uint32_t session, generation, ticks;
  int width, height;
  int64_t uptime, valid_from, last;
} producer;

static TouchInput input;
static uint32_t applied;
#ifdef POCKET_TOUCH_CONFIG
#include "touch_session.h"
#include "src/touch_quick.h"
#include "src/input_state.h"
static _Atomic bool enabled;
static _Atomic uint64_t feedback;
static uint16_t fresh_actions;

// Called by the producer before publishing a replacement. No old marker or
// tick can survive the generation change, even before the next SDL pump.
void TouchBridge_Fence(void) {
  atomic_store(&enabled, false);
  atomic_fetch_add(&generation, 2);
  atomic_store(&feedback, 0);
}

bool TouchBridge_CurrentEpoch(void) {
  return (applied & 1) && atomic_load(&enabled) && applied == atomic_load(&generation);
}

void TouchBridge_QuickTick(bool accepted) {
  if (!accepted) atomic_store(&feedback, 0);
  else if (TouchSession_Current()->haptics && TouchBridge_CurrentEpoch())
    atomic_store(&feedback, ((uint64_t)applied << 32) | SDL_GetTicks());
}

bool TouchBridge_TakeTick(void) {
  uint64_t stamp = atomic_exchange(&feedback, 0);
  return stamp && (uint32_t)(stamp >> 32) == atomic_load(&generation) &&
      atomic_load(&enabled) && SDL_GetTicks() - (uint32_t)stamp <= 150;
}
#else
static _Atomic bool enabled = POCKET_TOUCH_ACTIVE != 0;
#endif

#ifdef POCKET_TOUCH_PRESENTATION
static _Atomic bool presented;

void TouchBridge_Presented(void) {
  atomic_store(&presented, true);
}
#endif

static uint64_t Token(void) {
  return (uint64_t)producer.session << 32 | producer.generation;
}

void TouchBridge_Invalidate(uint64_t token) {
  if (!token || token != Token()) return;
  uint32_t expected = producer.generation;
  atomic_compare_exchange_strong(&generation, &expected, expected + 2);
}

uint64_t TouchBridge_Begin(int width, int height, int64_t uptime) {
  uint32_t g = atomic_load(&generation);
  if (!(g & 1) || !atomic_load(&enabled)) return 0;
#ifdef POCKET_TOUCH_PRESENTATION
  if (!atomic_load(&presented)) return 0;
#endif
  if (width <= 0 || height <= 0 || uptime < 0) {
    TouchBridge_Invalidate(Token());
    return 0;
  }
  if (producer.generation == g) {
    // Multiple complete taps before a game step share a session.
    if (producer.width == width && producer.height == height) return Token();
    TouchBridge_Invalidate(Token());
    g = atomic_load(&generation);
    if (!(g & 1) || !atomic_load(&enabled)) return 0;
  }
  producer.session++;
  producer.generation = g;
  producer.width = width;
  producer.height = height;
  producer.uptime = uptime;
  // The game can suspend and reopen without an Android focus callback.
  // Pair uptime with the SDL clock so a queued pre-reopen down stays stale.
  uint64_t now = SDL_GetTicks64();
  uint64_t start = atomic_load(&opened);
  if (start > now || g != atomic_load(&generation)) return 0;
  producer.valid_from = uptime - (int64_t)(now - start);
  producer.ticks = (uint32_t)now;
  producer.last = -1;
  return Token();
}

bool TouchBridge_Post(uint64_t token, int64_t time, const TouchPacket *packet) {
  if (!token || token != Token() || producer.generation != atomic_load(&generation))
    return false;
  uint32_t seq = atomic_load(&written);
  if (time < 0 || time < producer.last || time < producer.valid_from ||
      packet->count < 1 || packet->count > kTouchMaxPointers || packet->action == kTouchCancel ||
      seq - atomic_load(&read_pos) >= kCapacity) {
    TouchBridge_Invalidate(token);
    return false;
  }
  producer.last = time;
  TouchPacket *out = &slots[seq % kCapacity];
  *out = *packet;
  out->width = producer.width;
  out->height = producer.height;
  out->session = producer.session;
  out->generation = producer.generation;
  out->sequence = seq;
  // Keep source time across a delayed SDL pump, including unsigned wrap.
  out->ticks = producer.ticks + (uint32_t)time - (uint32_t)producer.uptime;
  atomic_store(&written, seq + 1);
  SDL_Event event = {0};
  event.type = marker;
  event.user.windowID = producer.generation;
  event.user.code = (Sint32)seq;
  if (SDL_PushEvent(&event) != 1) {
    TouchBridge_Invalidate(token);
    return false;
  }
  return true;
}

// Snapshot the write boundary before the generation. Never retire a packet
// produced for a newer generation while discarding old, unmarked packets.
static void Synchronize(void) {
  uint32_t end = atomic_load(&written), g = atomic_load(&generation);
  if (g != applied) {
    TouchInput_Cancel(&input);
#ifdef POCKET_TOUCH_CONFIG
#if POCKET_TOUCH_GAMEPLAY
    TouchQuick_Retire();
#endif
    fresh_actions = 0;
    atomic_store(&feedback, 0);
#endif
    applied = g;
  }
  uint32_t pos = atomic_load(&read_pos);
  while (pos != end && slots[pos % kCapacity].generation != g) pos++;
  atomic_store(&read_pos, pos);
}

void TouchBridge_SetEnabled(bool allow) {
  TouchBridge_SetActive(false);
  atomic_store(&enabled, POCKET_TOUCH_ACTIVE && allow);
}

const TouchInput *TouchBridge_View(void) {
  if (!POCKET_TOUCH_ACTIVE) return NULL;
  Synchronize();
  return (applied & 1) ? &input : NULL;
}

void TouchBridge_SetActive(bool active) {
  if (!POCKET_TOUCH_ACTIVE || (active && !atomic_load(&enabled))) return;
  if (active == (bool)(atomic_load(&generation) & 1)) return;
  if (active) {
    if (!marker) marker = SDL_RegisterEvents(1);
#ifdef POCKET_TOUCH_CONFIG
    const TouchSnapshot *snapshot = TouchSession_Current();
    const TouchLayout *layout = &snapshot->layout;
#else
    const TouchLayout *layout = &kTouchTestLayout;
#endif
    if (marker == (Uint32)-1 || !layout->count || !TouchInput_Configure(&input, layout)) return;
#ifdef POCKET_TOUCH_CONFIG
    input.density = snapshot->density;
#endif
    atomic_store(&opened, SDL_GetTicks64());
  } else {
#ifdef POCKET_TOUCH_PRESENTATION
    atomic_store(&presented, false);
#endif
    TouchInput_Configure(&input, NULL);
  }
  atomic_fetch_add(&generation, 1);
  Synchronize();
}

bool TouchBridge_Event(const SDL_Event *event) {
  if (!POCKET_TOUCH_ACTIVE || !marker || event->type != marker) return false;
  Synchronize();
  if (!(applied & 1) || event->user.windowID != applied) return true;
  uint32_t pos = atomic_load(&read_pos);
  const TouchPacket *packet = &slots[pos % kCapacity];
  if (pos == atomic_load(&written) || (uint32_t)event->user.code != pos ||
      packet->sequence != pos || packet->generation != applied ||
      !TouchInput_Event(&input, packet)) {
    atomic_fetch_add(&generation, 2);
    Synchronize();
    return true;
  }
#ifdef POCKET_TOUCH_CONFIG
#if POCKET_TOUCH_GAMEPLAY
  if (input.layout.count == 10) TouchQuick_Event(&input, packet);
#endif
  // Only an accepted fresh contact reveals the artwork. An off-key down
  // remains unclaimed and cannot produce haptics by sliding in.
  if (packet->action == kTouchDown || packet->action == kTouchPointerDown) {
    int target = input.stream.contacts[input.stream.count - 1].target;
    if (target >= 0) {
      int key = input.layout.targets[target].control;
      if (key != kTouchQD) TouchSession_Acquired();
      if (key >= 4 && TouchSession_Current()->haptics)
        fresh_actions |= InputControlMask(key);
    }
  }
  fresh_actions &= TouchInput_Peek(&input);
  if (packet->action == kTouchPointerAbort) atomic_store(&feedback, 0);
#endif
  atomic_store(&read_pos, pos + 1);
  return true;
}

uint16_t TouchBridge_Peek(void) {
  if (!POCKET_TOUCH_ACTIVE) return 0;
  Synchronize();
  return TouchInput_Peek(&input);
}

int TouchBridge_Sample(int physical) {
  if (!POCKET_TOUCH_ACTIVE) return physical;
  Synchronize();
#ifdef POCKET_TOUCH_CONFIG
  if (fresh_actions && (TouchInput_Peek(&input) & fresh_actions))
    atomic_store(&feedback, ((uint64_t)applied << 32) | SDL_GetTicks());
  fresh_actions = 0;
#endif
  int merged = TouchInput_Sample(&input, physical);
  // Cancellation can arrive after the last marker and before this step.
  return applied == atomic_load(&generation) ? merged : physical;
}

JNIEXPORT jboolean JNICALL
Java_com_danielbrownjr_pockethyrule_TouchSurfaceBridge_enabled(JNIEnv *env, jclass type) {
  (void)env;
  (void)type;
  return atomic_load(&enabled) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jlong JNICALL
Java_com_danielbrownjr_pockethyrule_TouchSurfaceBridge_begin(
    JNIEnv *env, jclass type, jint width, jint height, jlong uptime) {
  (void)env;
  (void)type;
  return (jlong)TouchBridge_Begin(width, height, uptime);
}

JNIEXPORT void JNICALL
Java_com_danielbrownjr_pockethyrule_TouchSurfaceBridge_invalidate(JNIEnv *env, jclass type, jlong token) {
  (void)env;
  (void)type;
  TouchBridge_Invalidate((uint64_t)token);
}

JNIEXPORT jboolean JNICALL
Java_com_danielbrownjr_pockethyrule_TouchSurfaceBridge_packet(
    JNIEnv *env, jclass type, jlong token, jint device, jint action, jint changed, jlong time,
    jint count, jintArray ids, jfloatArray xs, jfloatArray ys) {
  (void)type;
  if (count < 1 || count > kTouchMaxPointers || !ids || !xs || !ys ||
      (*env)->GetArrayLength(env, ids) < count || (*env)->GetArrayLength(env, xs) < count ||
      (*env)->GetArrayLength(env, ys) < count) {
    TouchBridge_Invalidate((uint64_t)token);
    return JNI_FALSE;
  }
  jint id[kTouchMaxPointers];
  jfloat x[kTouchMaxPointers], y[kTouchMaxPointers];
  (*env)->GetIntArrayRegion(env, ids, 0, count, id);
  (*env)->GetFloatArrayRegion(env, xs, 0, count, x);
  (*env)->GetFloatArrayRegion(env, ys, 0, count, y);
  TouchPacket p = {.device = device, .action = action, .changed = changed, .count = count};
  for (int i = 0; i < count; i++) p.points[i] = (TouchPoint){id[i], x[i], y[i]};
  return TouchBridge_Post((uint64_t)token, time, &p);
}
