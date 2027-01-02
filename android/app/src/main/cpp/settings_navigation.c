#if defined(POCKET_TOUCH_CONFIG) && POCKET_TOUCH_GAMEPLAY
#include "settings_navigation.h"
#include "hd2d/settings.h"
#include "src/config.h"
#include <stdatomic.h>
#if defined(__ANDROID__) && !defined(POCKET_TOUCH_BRIDGE_FIXTURE)
#include <SDL.h>
#include <jni.h>

JNIEXPORT jboolean JNICALL
Java_com_danielbrownjr_pockethyrule_SettingsNavigation_submit(JNIEnv *env, jclass cls, jlong token, jint action) {
  (void)env;
  (void)cls;
  return SettingsNavigation_Post(token, action);
}

JNIEXPORT void JNICALL
Java_com_danielbrownjr_pockethyrule_SettingsNavigation_interrupt(JNIEnv *env, jclass cls) {
  (void)env;
  (void)cls;
  SettingsNavigation_Interrupt();
}

// Only cross JNI on a menu transition, never on idle gameplay frames.
static void Present(uint64_t token) {
  JNIEnv *env = SDL_AndroidGetJNIEnv();
  jobject activity = SDL_AndroidGetActivity();
  if (!activity) return;
  jclass cls = (*env)->GetObjectClass(env, activity);
  jmethodID method = (*env)->GetMethodID(env, cls, "onSettingsNavigation", "(J)V");
  if (method) (*env)->CallVoidMethod(env, activity, method, (jlong)token);
  (*env)->DeleteLocalRef(env, cls);
  (*env)->DeleteLocalRef(env, activity);
}
#else
static void Present(uint64_t token) { (void)token; }
#endif

enum { kInterrupted = 15, kWaiting = 32, kBack = 7, kConfirm = 6 };
// [generation | flags (4 bits) | pending action + 1 (4 bits)]
static _Atomic uint64_t mailbox;
static uint64_t generation, shown;
static unsigned view;

uint64_t SettingsNavigation_State(void) {
  return atomic_load(&mailbox) & ~UINT64_C(15);
}

bool SettingsNavigation_Post(uint64_t token, int control) {
  if (!token || (token & 15) ||
      ((unsigned)control > 3 && control != kConfirm && control != kBack) ||
      ((token & kWaiting) && control != kBack)) return false;
  return atomic_compare_exchange_strong(&mailbox, &token, token + control + 1);
}

void SettingsNavigation_Interrupt(void) {
  atomic_store(&mailbox, kInterrupted);
}

void SettingsNavigation_Frame(bool ready, void (*dispatch)(int, int)) {
  unsigned current = Hd2dSettings_Navigation();
  uint64_t pending = atomic_load(&mailbox);
  if (pending == shown && (ready ? current == view : !shown)) return;
  if (!atomic_compare_exchange_strong(&mailbox, &pending, 0)) return;
  if (!ready || pending == kInterrupted) {
    if (current) Hd2dSettings_CancelPending();
  } else if (current && current == view && pending != shown) {
    // A physical navigation event invalidates the old generation first.
    // A binding prompt accepts Escape only, never a substitute input.
    const int offset = (pending & 15) - 1;
    if (pending & kWaiting) dispatch(SDLK_ESCAPE, 0);
    else dispatch(offset == kConfirm ? SDLK_RETURN : 0, kKeys_Controls + offset);
  }
  view = ready ? Hd2dSettings_Navigation() : 0;
  const uint64_t next = view ? (++generation << 8) | ((view & 7u) << 4) : 0;
  uint64_t empty = 0;
  if (atomic_compare_exchange_strong(&mailbox, &empty, next) && next != shown)
    Present(shown = next);
}
#endif
