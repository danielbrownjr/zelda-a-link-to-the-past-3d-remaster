// ROM-free integration of the Android SDL filter, physical routing and the
// final sample. Stub the live simulation, never hardware or a controller ID
// for touch. Replay admission uses the same pre-step guard as the game.
#include "main.c"
#include "hud.h"
#include <assert.h>
#include <jni.h>

JNIEXPORT void JNICALL
Java_com_danielbrownjr_pockethyrule_EngineActivity_interruptQuickDraw(JNIEnv *, jclass);

void PocketHyrule_Log(const char *message) {}
void PocketHyrule_LogSdlError(const char *message) {}
static int sampled;
static bool replay;
bool __wrap_ZeldaReplayActive(void) { return replay; }
static void Record(uint8 *bytes, int size) {}
bool __wrap_ZeldaRunFrame(int inputs) {
  sampled = inputs;
  if (!replay) QuickDraw_Step(inputs, Record);
  return replay;
}

static PocketLifecycle lifecycle = {.foreground = true, .focused = true};
static uint64_t token;
static int64_t time_ms = 1000;
static TouchPacket packet = {
  .device = 4, .changed = 9, .count = 1, .points = {{9, 681, 307}},
};

static void Post(int action) {
  packet.action = action;
  assert(TouchBridge_Post(token, ++time_ms, &packet));
}

static void Dispatch(void) {
  SDL_Event event;
  assert(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_USEREVENT, SDL_LASTEVENT) == 1);
  assert(AndroidInputFilter(&lifecycle, event));
}

static void Press(void) {
  TouchBridge_SetActive(true);
  token = TouchBridge_Begin(800, 375, time_ms);
  assert(token);
  Post(kTouchDown);
  Dispatch();
}

static int Step(void) {
  AndroidGameStep(g_input1_state, false);
  return sampled;
}

static void Physical(int button, bool pressed) {
  SDL_Event event = {.type = pressed ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP};
  event.cbutton.which = 17;
  event.cbutton.button = button;
  event.cbutton.timestamp = ++time_ms;
  assert(!AndroidInputFilter(&lifecycle, event));
  ZeldaHandleControllerEvent(&event);
}

static void Mixed(void) {
  Press();
  assert(!g_input1_state && !g_gamepad_modifiers && Step() == 1);
  Physical(SDL_CONTROLLER_BUTTON_B, true);
  Post(kTouchUp);
  Dispatch();
  assert(g_input1_state == 1 && Step() == 1);
  Physical(SDL_CONTROLLER_BUTTON_B, false);
  assert(!Step());

  Physical(SDL_CONTROLLER_BUTTON_B, true);
  Press();
  Physical(SDL_CONTROLLER_BUTTON_B, false);
  assert(!g_input1_state && Step() == 1);
  HandleCommand(kKeys_Controls + 6, true);
  TouchBridge_Invalidate(token);
  assert(Step() == 256);
  HandleCommand(kKeys_Controls + 6, false);
  assert(!Step());
  Press();
  Post(kTouchUp);
  Dispatch();
  assert(Step() == 1 && !Step());
  puts("PASS physical and virtual holds in both orders, scoped cancel and single-step pulse");
}

static void Interruptions(void) {
  const Uint32 types[] = {SDL_WINDOWEVENT, SDL_WINDOWEVENT, SDL_WINDOWEVENT, SDL_WINDOWEVENT,
                          SDL_APP_WILLENTERBACKGROUND, SDL_APP_DIDENTERBACKGROUND,
                          SDL_CONTROLLERDEVICEREMOVED, SDL_RENDER_DEVICE_RESET};
  const Uint8 windows[] = {SDL_WINDOWEVENT_FOCUS_LOST, SDL_WINDOWEVENT_HIDDEN,
                           SDL_WINDOWEVENT_MINIMIZED, SDL_WINDOWEVENT_SIZE_CHANGED};
  for (size_t i = 0; i < SDL_arraysize(types); i++) {
    Press();
    Post(kTouchUp);  // already queued when the session is interrupted
    SDL_Event event = {.type = types[i]};
    if (i < SDL_arraysize(windows)) event.window.event = windows[i];
    AndroidInputFilter(&lifecycle, event);
    Dispatch();
    assert(!Step() && !TouchBridge_Post(token, ++time_ms, &packet));
    AndroidInputFilter(&lifecycle, (SDL_Event){.type = SDL_APP_DIDENTERFOREGROUND});
    event.type = SDL_WINDOWEVENT;
    event.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
    AndroidInputFilter(&lifecycle, event);
    assert(!Step() && !TouchBridge_Begin(800, 375, time_ms));
  }
  Press();
  Post(kTouchUp);
  Dispatch();
  Java_com_danielbrownjr_pockethyrule_EngineActivity_interruptQuickDraw(NULL, NULL);
  assert(!Step() && !Step());
  Press();
  Post(kTouchUp);
  lifecycle.redraw = true;
  AndroidFrameInput(&lifecycle, false);
  TouchBridge_SetActive(true);
  Dispatch();
  assert(!lifecycle.redraw && !Step());
  Press();
  g_paused = true;
  assert(!Step());
  g_paused = false;
  assert(!Step());
  Press();
  replay = true;
  assert(!Step());
  replay = false;
  assert(!Step());
  puts("PASS global cancellation, queued releases, stale tokens, pause and replay boundaries");
}

static void Shoulder(void) {
  main_module_index = 9;
  link_item_bow = link_item_boomerang = 1;
  for (int i = 1; i <= 2; ++i) {
    hud_cur_item = i;
    Hud_UpdateEquippedItem();
    Step();
  }
  HandleGamepadInput(17, kGamepadBtn_R2, true, ++time_ms);
  HandleGamepadInput(17, kGamepadBtn_R2, false, ++time_ms);
  Press();
  TouchBridge_Invalidate(token);
  assert(!Step() && hud_cur_item == 2);  // competing action canceled the queued tap
  HandleGamepadInput(17, kGamepadBtn_R2, true, ++time_ms);
  HandleGamepadInput(17, kGamepadBtn_R2, false, ++time_ms);
  assert(!Step() && hud_cur_item == 1);
  Press();
  Hd2dSettings_Ask();
  assert(Hd2dSettings_Busy() && !Step() && !TouchBridge_Peek());
  puts("PASS competing action cancels Quick Draw, next physical tap succeeds, native menu blocks touch");
}

int main(void) {
  assert(POCKET_TOUCH_TEST_LAYOUT && !SDL_Init(SDL_INIT_EVENTS));
  ZeldaInitialize();
  ParseConfigFile("/dev/null");
  assert(GetControlButton(7) == kGamepadBtn_B);
  Mixed();
  Interruptions();
  Shoulder();
  TouchBridge_SetActive(false);
  SDL_Quit();
}
