// Linux host fixture. Compile the Android event filter and pre-step boundary
// in place. The frame stand-in runs the real Quick Draw step without a ROM.
#include "main.c"
#include "hud.h"
#include <jni.h>
#include <assert.h>

JNIEXPORT void JNICALL
Java_com_danielbrownjr_pockethyrule_EngineActivity_interruptQuickDraw(JNIEnv *, jclass);

void PocketHyrule_Log(const char *message) {}
void PocketHyrule_LogSdlError(const char *message) {}
static void Record(uint8 *bytes, int size) {}
bool __wrap_ZeldaRunFrame(int inputs) {
  QuickDraw_Step(inputs, Record);
  return false;
}

static void Trigger(int value) {
  SDL_Event e = {.type = SDL_CONTROLLERAXISMOTION};
  e.caxis.which = 7;
  e.caxis.axis = SDL_CONTROLLER_AXIS_TRIGGERRIGHT;
  e.caxis.timestamp = value ? 1000 : 1100;
  e.caxis.value = value;
  ZeldaHandleControllerEvent(&e);
}

static void QueueTap(void) {
  Trigger(20000);
  Trigger(0);
}

static void Unchanged(const char *path) {
  AndroidGameStep(0, false);
  if (hud_cur_item != 2) {
    fprintf(stderr, "FAIL queued tap escaped %s\n", path);
    exit(1);
  }
  printf("PASS %s\n", path);
}

int main(void) {
  ZeldaInitialize();
  ParseConfigFile("/dev/null");
  main_module_index = 9;
  link_item_bow = link_item_boomerang = 1;
  for (int i = 1; i <= 2; ++i) {
    hud_cur_item = i;
    Hud_UpdateEquippedItem();
    AndroidGameStep(0, false);
  }
  PocketLifecycle state = {.foreground = true, .focused = true};
  SDL_Event e = {.type = SDL_WINDOWEVENT};
  e.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
  QueueTap();
  ZeldaHandleControllerEvent(&e);
  Unchanged("SDL focus loss");

  QueueTap();
  g_input1_state = 0xff;
  AndroidInputFilter(&state, e);
  assert(!state.focused && !g_input1_state);
  e.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
  AndroidInputFilter(&state, e);
  assert(state.focused);
  Unchanged("Android ClearHeldInput");

  QueueTap();
  AndroidInputFilter(&state, (SDL_Event){.type = SDL_APP_DIDENTERBACKGROUND});
  assert(!state.foreground);
  assert(AndroidInputFilter(&state, (SDL_Event){.type = SDL_CONTROLLERBUTTONDOWN}));
  AndroidInputFilter(&state, (SDL_Event){.type = SDL_APP_DIDENTERFOREGROUND});
  assert(state.foreground);
  Unchanged("background and return");

  Trigger(20000);
  AndroidInputFilter(&state, (SDL_Event){.type = SDL_APP_WILLENTERBACKGROUND});
  SDL_Event up = {.type = SDL_CONTROLLERAXISMOTION};
  up.caxis.which = 7;
  up.caxis.axis = SDL_CONTROLLER_AXIS_TRIGGERRIGHT;
  assert(AndroidInputFilter(&state, up));
  AndroidInputFilter(&state, (SDL_Event){.type = SDL_APP_DIDENTERFOREGROUND});
  Unchanged("suspended release");

  const Uint32 types[] = {SDL_CONTROLLERDEVICEREMOVED, SDL_CONTROLLERDEVICEREMAPPED, SDL_RENDER_DEVICE_RESET};
  const char *paths[] = {"controller disconnect", "controller reassignment", "renderer reset"};
  for (int i = 0; i < 3; ++i) {
    QueueTap();
    SDL_Event interrupt = {.type = types[i]};
    interrupt.cdevice.which = 7;
    ZeldaHandleControllerEvent(&interrupt);
    Unchanged(paths[i]);
  }
  QueueTap();
  Java_com_danielbrownjr_pockethyrule_EngineActivity_interruptQuickDraw(NULL, NULL);
  Unchanged("session interruption before step");
  assert(!PocketLifecycle_TakeQuickDrawInterrupt());
  QueueTap();
  AndroidGameStep(0, false);
  assert(hud_cur_item == 1);
  puts("PASS new tap after interruptions");
}
