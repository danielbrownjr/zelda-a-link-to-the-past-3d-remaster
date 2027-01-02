#ifdef POCKET_TOUCH_CONFIG
#include "touch_session.h"
#include "src/touch_overlay.h"
#include "src/touch_quick.h"
#include <jni.h>
#include <math.h>
#include <stdatomic.h>
#include <string.h>

// One replaceable, bounded snapshot, separate from the ordered contact ring.
// Only copy plain data under the lock. Never wait for GL, Java or disk here.
static SDL_SpinLock lock;
static _Atomic bool changed;
static TouchSnapshot pending, current;

const TouchSnapshot *TouchSession_Current(void) { return &current; }

static bool Valid(const TouchSnapshot *p) {
  if (!p || (p->mode != kTouchVisible && p->mode != kTouchInvisible) ||
      (unsigned)p->theme >= kTouchThemeCount || !(p->opacity >= .2f && p->opacity <= 1) ||
      !(p->density >= .5f && p->density <= 10) || (p->layout.count != 9 && p->layout.count != 10)) return false;
  for (int i = 0; i < 4; ++i)
    if (!(p->groups[i] >= .2f && p->groups[i] <= 1)) return false;
  // The nine-target form is retained for the 01C host probe. Android
  // supplies ten targets and the same validated wheel for both styles.
  if (p->layout.count == 10) {
    float cx = p->wheel[0], cy = p->wheel[1], step = p->wheel[2], sign = p->wheel[3];
    float mid = cx + sign * step * .5f;
    const TouchTarget *movement = p->layout.targets;
    if (!(step >= 48 * p->density && fabsf(sign) == 1 &&
          mid >= 2 * step && mid + 2 * step <= p->layout.width &&
          cy >= 1.5f * step && cy + 1.5f * step <= p->layout.height) ||
        (fabsf(mid - movement->x) < 2 * step + movement->width / 2 &&
         fabsf(cy - movement->y) < 1.5f * step + movement->height / 2)) return false;
  }
  for (int i = 0; i < p->layout.count; ++i) {
    const TouchTarget *t = &p->layout.targets[i];
    if (t->control != (i == 9 ? kTouchQD : i ? i + 3 : kTouchMovement) ||
        t->width < 48 * p->density || t->height < 48 * p->density) return false;
    for (int j = 0; j < i; ++j) {
      const TouchTarget *b = &p->layout.targets[j];
      if (fabsf(t->x - b->x) < (t->width + b->width) / 2 + 2 * p->density - .01f &&
          fabsf(t->y - b->y) < (t->height + b->height) / 2 + 2 * p->density - .01f) return false;
    }
  }
  TouchInput check = {0};
  return TouchInput_Configure(&check, &p->layout);
}

void TouchSession_Publish(const TouchSnapshot *next) {
  if (!POCKET_TOUCH_GAMEPLAY) return;
  TouchSnapshot value = {0};
  if (Valid(next)) value = *next;
  SDL_AtomicLock(&lock);
  TouchBridge_Fence();
  pending = value;
  atomic_store(&changed, true);
  SDL_AtomicUnlock(&lock);
}

// Observe only real SDL pads opened by the engine. The registry borrows no
// handles and does not acquire, close or change the physical player's device.
typedef struct {
  SDL_JoystickID id;
  uint32_t buttons;
  bool outside[SDL_CONTROLLER_AXIS_MAX];
} Pad;
static struct {
  Pad pads[32];
  int count;
  bool ready, waiting, hidden;
  Uint32 since;
} devices;

void TouchSession_Acquired(void) {
  devices.waiting = devices.hidden = false;
}

void TouchSession_ResetPads(void) {
  devices.ready = false;
  devices.count = 0;
  TouchSession_Acquired();
}

static Pad *Find(SDL_JoystickID id) {
  for (int i = 0; i < devices.count; ++i)
    if (devices.pads[i].id == id) return &devices.pads[i];
  return NULL;
}

static bool Outside(int axis, int sample) {
  return sample >= 16000 || (axis < SDL_CONTROLLER_AXIS_TRIGGERLEFT && sample <= -16000);
}

static void Reconcile(bool remap) {
  Pad fresh[SDL_arraysize(devices.pads)];
  int count = 0;
  int n = SDL_NumJoysticks();
  for (int i = 0; i < n && count < (int)SDL_arraysize(fresh); ++i) {
    SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
    SDL_GameController *pad = SDL_GameControllerFromInstanceID(id);
    if (id < 0 || !pad || SDL_JoystickIsVirtual(i) || !SDL_GameControllerGetAttached(pad)) continue;
    Pad *known = Find(id);
    if (known && !remap) {
      fresh[count++] = *known;
      continue;
    }
    Pad p = {.id = id};
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX && b < 32; ++b)
      if (SDL_GameControllerGetButton(pad, (SDL_GameControllerButton)b)) p.buttons |= 1u << b;
    for (int a = 0; a < SDL_CONTROLLER_AXIS_MAX; ++a)
      p.outside[a] = Outside(a, SDL_GameControllerGetAxis(pad, (SDL_GameControllerAxis)a));
    fresh[count++] = p;
  }
  memcpy(devices.pads, fresh, count * sizeof(Pad));
  devices.count = count;
  if (!count) TouchSession_Acquired();
}

void TouchSession_Controller(const SDL_Event *event) {
  if (!devices.ready) return;
  bool edge = false;
  switch (event->type) {
  case SDL_CONTROLLERDEVICEADDED:
  case SDL_CONTROLLERDEVICEREMOVED:
  case SDL_CONTROLLERDEVICEREMAPPED:
    Reconcile(event->type == SDL_CONTROLLERDEVICEREMAPPED);
    return;
  case SDL_CONTROLLERBUTTONDOWN:
  case SDL_CONTROLLERBUTTONUP: {
    Pad *pad = Find(event->cbutton.which);
    int b = event->cbutton.button;
    if (!pad || b >= 32 || b >= SDL_CONTROLLER_BUTTON_MAX) return;
    uint32_t mask = 1u << b;
    if (event->type == SDL_CONTROLLERBUTTONUP) pad->buttons &= ~mask;
    else {
      edge = !(pad->buttons & mask);
      pad->buttons |= mask;
    }
    break;
  }
  case SDL_CONTROLLERAXISMOTION: {
    Pad *pad = Find(event->caxis.which);
    int axis = event->caxis.axis, v = event->caxis.value;
    if (!pad || axis >= SDL_CONTROLLER_AXIS_MAX) return;
    if (!pad->outside[axis] && Outside(axis, v)) edge = pad->outside[axis] = true;
    if (v > -12000 && v < 12000) pad->outside[axis] = false;
    break;
  }
  default:
    return;
  }
  if (edge && !devices.hidden && !devices.waiting) {
    devices.since = SDL_GetTicks();
    devices.waiting = true;
  }
}

bool TouchSession_Hidden(const TouchStream *stream, Uint32 now) {
#if POCKET_TOUCH_GAMEPLAY
  if (TouchQuick_Held()) return false;
#endif
  if (!devices.ready || current.mode != kTouchVisible || !current.auto_hide) return false;
  for (int i = 0; i < stream->count; ++i)
    if (stream->contacts[i].target >= 0) return false;
  if (devices.waiting && now - devices.since >= 300) {
    devices.waiting = false;
    devices.hidden = true;
  }
  return devices.hidden;
}

void TouchSession_Frame(bool ready) {
  if (!POCKET_TOUCH_GAMEPLAY) return;
  if (atomic_load(&changed)) {
    // Serialization covers only the epoch and data copy. Configure is a CPU
    // operation. The first draw and its asset load happen after unlocking.
    SDL_AtomicLock(&lock);
    TouchOverlay_Suspend();
    TouchSession_ResetPads();
    current = pending;
    bool active = current.mode != kTouchDisabled;
    TouchOverlay_Configure(current.mode, current.theme, current.analog, active ? current.opacity : 1);
    TouchBridge_SetEnabled(active);
    atomic_store(&changed, false);
    SDL_AtomicUnlock(&lock);
  }
  TouchBridge_SetActive(ready);
  bool watch = ready && current.mode == kTouchVisible && current.auto_hide;
  if (!watch) TouchSession_ResetPads();
  else if (!devices.ready) {
    Reconcile(false);
    devices.ready = true;
  }
}

JNIEXPORT jboolean JNICALL
Java_com_danielbrownjr_pockethyrule_TouchRuntime_permitted(JNIEnv *env, jclass type) {
  (void)env;
  (void)type;
  return POCKET_TOUCH_GAMEPLAY != 0;
}

JNIEXPORT jboolean JNICALL
Java_com_danielbrownjr_pockethyrule_TouchRuntime_takeTick(JNIEnv *env, jclass type) {
  (void)env;
  (void)type;
  return TouchBridge_TakeTick();
}

JNIEXPORT void JNICALL
Java_com_danielbrownjr_pockethyrule_TouchRuntime_publish(
    JNIEnv *env, jclass type, jint width, jint height, jfloat density, jint mode, jint theme,
    jboolean analog, jboolean hide, jboolean haptics, jboolean reduced,
    jint opacity, jintArray groups, jfloatArray targets,
    jboolean tap_select, jfloatArray wheel) {
  (void)type;
  if (!POCKET_TOUCH_GAMEPLAY) return;
  if (mode == kTouchDisabled || !targets || !groups || !wheel ||
      (*env)->GetArrayLength(env, groups) != 4 || (*env)->GetArrayLength(env, targets) != 40 ||
      (*env)->GetArrayLength(env, wheel) != 4) {
    TouchSession_Publish(NULL);
    return;
  }
  jint group[4];
  jfloat data[40];
  (*env)->GetIntArrayRegion(env, groups, 0, 4, group);
  (*env)->GetFloatArrayRegion(env, targets, 0, 40, data);
  TouchSnapshot p = {.layout = {.width = width, .height = height, .count = 10},
                     .mode = mode, .theme = theme, .analog = analog, .auto_hide = hide,
                     .haptics = haptics, .reduced = reduced, .opacity = opacity / 100.f, .density = density};
  (*env)->GetFloatArrayRegion(env, wheel, 0, 4, p.wheel);
  p.tap_select = tap_select;
  for (int i = 0; i < 4; i++) p.groups[i] = group[i] / 100.f;
  for (int i = 0; i < 10; i++)
    p.layout.targets[i] = (TouchTarget){i == 9 ? kTouchQD : i ? i + 3 : kTouchMovement,
        data[i * 4], data[i * 4 + 1], data[i * 4 + 2], data[i * 4 + 3]};
  TouchSession_Publish(&p);
}
#endif
