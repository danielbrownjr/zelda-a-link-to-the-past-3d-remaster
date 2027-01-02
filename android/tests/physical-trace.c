// Host SDL, Android mappings and the live Quick Draw step. No device required.
#include "main.c"
#include <assert.h>

void PocketHyrule_Log(const char *message) {}
void PocketHyrule_LogSdlError(const char *message) {}
static void Record(uint8 *bytes, int size) {}
static int sample;

bool __wrap_ZeldaRunFrame(int inputs) {
  sample = inputs;
  QuickDraw_Step(inputs, Record);
  return false;
}

static void Trace(void) {
  int inputs = g_input1_state;
  if (inputs & 0xf0) g_stick.buttons = 0;
  inputs |= g_stick.buttons | g_thumb_taps;
  g_thumb_taps = 0;
  AndroidGameStep(inputs, false);
  printf("%03x %03x %02x %05x %d\n", sample, g_input1_state, g_stick.buttons,
         g_gamepad_modifiers, g_stick.device);
}

int main(void) {
  assert(!SDL_Init(SDL_INIT_EVENTS));
  ZeldaInitialize();
  ParseConfigFile("/dev/null");
  for (int mask = 0; mask < 4096; mask++) {
    for (int j = 0; j < 12; j++) HandleCommand(kKeys_Controls + j, !!(mask & (1 << j)));
    Trace();
  }
  ClearHeldInput();
  static const int buttons[] = {
    SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_X,
    SDL_CONTROLLER_BUTTON_Y, SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN,
    SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT, SDL_CONTROLLER_BUTTON_LEFTSHOULDER,
    SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, SDL_CONTROLLER_BUTTON_BACK, SDL_CONTROLLER_BUTTON_START,
  };
  unsigned x = 0x5afecafe;
  PocketLifecycle state = {.foreground = true, .focused = true};
  for (int i = 0; i < 8192; i++) {
    x = x * 1664525u + 1013904223u;
    SDL_Event e = {0};
    if ((x >> 30) == 0) {
      e.type = SDL_CONTROLLERAXISMOTION;
      e.caxis.which = 5 + ((x >> 20) & 1);
      e.caxis.axis = (x >> 21) & 1;
      e.caxis.value = (int)(x & 0xffff) - 32768;
    } else {
      e.type = (x & (1 << 24)) ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP;
      e.cbutton.which = 5 + ((x >> 20) & 1);
      e.cbutton.button = buttons[(x >> 8) % SDL_arraysize(buttons)];
    }
    e.common.timestamp = 1000 + 7 * i;
    assert(!AndroidInputFilter(&state, e));
    ZeldaHandleControllerEvent(&e);
    Trace();
    if (!(i % 251)) ClearHeldInput();
  }
  SDL_Quit();
}
