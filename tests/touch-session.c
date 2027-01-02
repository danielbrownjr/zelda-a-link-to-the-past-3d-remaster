// Compile the actual bridge and presenter with the app configuration path.
// Reuse the 01B fixture's GL counters and bounded SDL event producer.
#define main OriginalOverlayProbe
#include "touch-overlay.c"
#undef main

// Only pad enumeration and physical readings are synthetic. Exercise lifecycle
// reconciliation without opening a device or fabricating SDL input identities.
static int attached;
static int Count(void) { return attached; }
static int Id(int i) { return i + 11; }
static SDL_GameController *Controller(int id) {
  static int handle;
  return id == 14 ? NULL : (SDL_GameController *)&handle;
}
#define SDL_NumJoysticks Count
#define SDL_JoystickGetDeviceInstanceID Id
#define SDL_GameControllerFromInstanceID Controller
#define SDL_JoystickIsVirtual(i) ((i) == 2)
#define SDL_GameControllerGetAttached(pad) SDL_TRUE
#define SDL_GameControllerGetButton(pad, b) 0
#define SDL_GameControllerGetAxis(pad, a) 0
#include "android/app/src/main/cpp/touch_session.c"

static TouchSnapshot config;

static void Install(int mode) {
  config.mode = mode;
  TouchSession_Publish(&config);
  assert(!TouchBridge_Peek() && !TouchBridge_TakeTick());
  TouchSession_Frame(true);
  assert(!TouchBridge_Begin(800, 375, 500));
  Present(POCKET_TOUCH_GAMEPLAY && mode == kTouchVisible);
}

static uint64_t Down(float x, float y, int time) {
  uint64_t token = TouchBridge_Begin(800, 375, time);
  TouchPacket p = {.action = kTouchDown, .device = 2, .count = 1, .changed = 1,
                   .points = {{1, x, y}}};
  assert(token && TouchBridge_Post(token, time, &p));
  SDL_Event e;
  assert(SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_USEREVENT, SDL_LASTEVENT) == 1);
  assert(TouchBridge_Event(&e));
  return token;
}

#if POCKET_TOUCH_GAMEPLAY
#include "src/quick_draw.h"
#include "src/types.h"
#include "src/variables.h"

static void NoEquip(uint8 *data, int n) {
  (void)data;
  (void)n;
  assert(!"opening the wheel may not equip");
}

static void RevealQuick(void) {
  TouchSnapshot saved = config;
  config.layout.targets[config.layout.count++] = (TouchTarget){kTouchQD,535,214,56,56};
  memcpy(config.wheel, (float[]){535,214,52,-1}, sizeof(config.wheel));
  config.tap_select = true;
  attached = 2;
  main_module_index = 9;
  link_item_bow = 1;
  QuickDraw_Step(0, NoEquip);
  Install(kTouchVisible);
  SDL_Event e = {.type = SDL_CONTROLLERBUTTONDOWN};
  e.cbutton.which = 11;
  TouchSession_Controller(&e);
  assert(devices.waiting && TouchSession_Hidden(&TouchBridge_View()->stream, devices.since + 300));
  Present(0);
  uint64_t token = Down(535, 214, 200500);
  assert(!devices.hidden && TouchQuick_Held() && !TouchBridge_Peek());
  TouchPacket up = {.action = kTouchUp, .device = 2, .count = 1, .changed = 1, .points = {{1,535,214}}};
  assert(TouchBridge_Post(token, 200550, &up));
  assert(SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_USEREVENT, SDL_LASTEVENT) == 1);
  assert(TouchBridge_Event(&e) && TouchQuick_Modal());
  Present(1);
  TouchBridge_Invalidate(token);
  assert(!TouchBridge_Peek() && !TouchQuick_View() && !TouchBridge_TakeTick());
  attached = 0;
  config = saved;
  Install(kTouchVisible);
  puts("PASS first QD contact reveals and opens after physical auto-hide");
}
#endif


static void Modes(void) {
  for (int from = 0; from < 3; ++from) {
    for (int to = 0; to < 3; ++to) {
      if (to == from) continue;
      Install(from);
      uint64_t stale = 0;
      if (from) {
        stale = Press();
        assert(TouchBridge_Peek() == 1);
      }
      Install(to);
      assert(!TouchBridge_Peek() && TouchBridge_Sample(1) == 1);
      assert(!TouchBridge_Post(stale, 20300, NULL));
    }
  }
  for (int theme = 0; theme < 4; ++theme) {
    config.theme = theme;
    for (int style = 0; style < 2; ++style) {
      config.analog = style;
      for (int mode = 1; mode <= 2; ++mode) {
        Install(mode);
        const TouchInput *input = TouchBridge_View();
        assert(!memcmp(&input->layout, &config.layout, sizeof(config.layout)));
        Down(160, 204, 100000);
        assert(TouchBridge_Sample(1) == 0x91 && !TouchBridge_TakeTick());
        Present(mode == kTouchVisible);
        Install(mode);
        Press();
        assert(TouchBridge_TakeTick() && !TouchBridge_TakeTick());
        Present(mode == kTouchVisible);
        if (mode == kTouchVisible) {
          assert(view.press[4] == 1 && page.theme == theme);
          assert(fabsf(batch.vertices[0].opacity - .41f) < .001f);
          for (int k = 1 + style; k <= 3 + style; k += 2) {
            assert(fabsf(batch.vertices[4 * k].opacity - .2f) < .001f);
            assert(fabsf(batch.vertices[4 * (k + 1)].opacity - .875f) < .001f);
          }
        }
      }
    }
  }
  puts("PASS six mode transitions, four themes, both styles, shared movement, opacity, reduced motion and physical hold");
}

static void ActionDrift(void) {
  TouchSnapshot saved = config;
  const float densities[] = {1, 1.5f, 2, 2.625f, 3.5f};
  for (int i = 0; i < SDL_arraysize(densities); ++i) {
    float d = densities[i];
    config.density = d;
    config.layout = kTouchTestLayout;
    config.layout.width = (int)ceilf(config.layout.width * d);
    config.layout.height = (int)ceilf(config.layout.height * d);
    for (int j = 0; j < config.layout.count; ++j) {
      TouchTarget *t = &config.layout.targets[j];
      t->x *= d;
      t->y *= d;
      t->width *= d;
      t->height *= d;
    }
    Install(kTouchVisible);
    const TouchTarget *b = &config.layout.targets[4];
    int time = 300000;
    uint64_t token = TouchBridge_Begin(config.layout.width, config.layout.height, time);
    for (int edge = 0; edge < 4; ++edge) {
      TouchPacket p = {.device = 2, .count = 1, .changed = 1};
      // Down, approach the limit, leave, then return and lift without rearming.
      const float drift[] = {0, 9.5f, 10, 10.5f, 0, 0};
      for (int step = 0; step < SDL_arraysize(drift); ++step) {
        p.action = step == 0 ? kTouchDown : step == 5 ? kTouchUp : kTouchMove;
        p.points[0] = (TouchPoint){1, b->x, b->y};
        if (drift[step]) {
          int sign = edge % 2 ? 1 : -1;
          if (edge < 2) p.points[0].x += sign * (b->width / 2 + drift[step] * d);
          else p.points[0].y += sign * (b->height / 2 + drift[step] * d);
        }
        assert(TouchBridge_Post(token, ++time, &p));
        SDL_Event event;
        assert(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_USEREVENT, SDL_LASTEVENT) == 1);
        assert(TouchBridge_Event(&event));
        assert(TouchBridge_Peek() == (step <= 2 ? 1 : 0));
        assert(TouchBridge_Sample(1) == 1);  // physical B remains held independently
      }
      assert(!TouchBridge_Sample(0));
    }
  }
  config = saved;
  puts("PASS B drift at 1/1.5/2/2.625/3.5x, four edges, 9.5/10 dp held, 10.5 dp released, physical hold preserved");
}

static void AutoHide(void) {
  config.analog = false;
  attached = 4; // two actual controllers, one virtual and one unopened
  Install(kTouchVisible);
  assert(devices.count == 2 && !devices.waiting);
  SDL_Event e = {0};
  e.type = SDL_CONTROLLERAXISMOTION;
  e.caxis.axis = SDL_CONTROLLER_AXIS_LEFTX;
  e.caxis.which = 11;
  e.caxis.value = 15999;
  TouchSession_Controller(&e);
  assert(!devices.waiting);
  e.caxis.which = 13;
  e.caxis.value = 19000;
  TouchSession_Controller(&e);
  assert(!devices.waiting);
  e.caxis.which = 11;
  e.caxis.value = -16000;
  TouchSession_Controller(&e);
  assert(devices.waiting);
  const TouchStream *s = &TouchBridge_View()->stream;
  assert(!TouchSession_Hidden(s, devices.since + 299));
  assert(TouchSession_Hidden(s, devices.since + 300));
  Present(0);
  uint64_t blank = Down(401, 147, 200500);
  assert(!TouchBridge_Peek() && !TouchBridge_TakeTick() && devices.hidden);
  TouchBridge_Invalidate(blank);
  assert(!TouchBridge_Peek());
  uint64_t hold = Press();
  assert(!devices.waiting && !devices.hidden && TouchBridge_Peek() == 1);
  Present(1);
  TouchSession_Controller(&e);
  assert(!devices.waiting); // axis never returned to neutral
  e.type = SDL_CONTROLLERBUTTONDOWN;
  e.cbutton.which = 12;
  e.cbutton.button = SDL_CONTROLLER_BUTTON_B;
  TouchSession_Controller(&e);
  assert(devices.waiting && !TouchSession_Hidden(s, devices.since + 600));
  TouchBridge_Invalidate(hold);
  assert(!TouchBridge_Peek() && !TouchBridge_TakeTick());
  assert(TouchSession_Hidden(s, devices.since + 601));
  Press();
  TouchSession_Controller(&e);
  assert(!devices.waiting && !devices.hidden); // button repeat
  e.type = SDL_CONTROLLERDEVICEREMAPPED;
  TouchSession_Controller(&e);
  assert(devices.count == 2 && !devices.waiting);
  e.type = SDL_CONTROLLERAXISMOTION;
  e.caxis.axis = SDL_CONTROLLER_AXIS_TRIGGERLEFT;
  e.caxis.which = 11;
  e.caxis.value = 17000;
  TouchSession_Controller(&e);
  assert(devices.waiting);
  attached = 1;
  e.type = SDL_CONTROLLERDEVICEREMOVED;
  TouchSession_Controller(&e);
  assert(devices.count == 1 && devices.waiting);
  attached = 0;
  TouchSession_Controller(&e);
  assert(!devices.count && !devices.hidden && !devices.waiting);
  attached = 1;
  TouchSession_Frame(false);
  assert(!TouchBridge_Peek() && !TouchBridge_TakeTick());
  TouchSession_Frame(true);
  assert(devices.count == 1 && !devices.waiting && !devices.hidden);
  assert(!TouchBridge_Begin(800, 375, 200600));
  Present(1);
  Install(kTouchInvisible);
  TouchSession_Controller(&e);
  assert(!devices.ready && !devices.waiting);
  Install(kTouchDisabled);
  assert(!TouchBridge_View());
  puts("PASS two controllers, drift, duplicate events, virtual exclusion, grace, reveal, trigger, remap, last disconnect and resume");
}

static void Recovery(void) {
  Install(kTouchVisible);
  uint64_t token = Down(681, 307, 200700);
  TouchBridge_Invalidate(token);
  assert(TouchBridge_Sample(0) == 0 && !TouchBridge_TakeTick());
  config.haptics = false;
  Install(kTouchVisible);
  Press();
  assert(!TouchBridge_TakeTick());
  config.layout.width = 1600;
  config.layout.height = 750;
  config.density = 2;
  for (int i = 0; i < 9; ++i) {
    TouchTarget *t = &config.layout.targets[i];
    t->x *= 2;
    t->y *= 2;
    t->width *= 2;
    t->height *= 2;
  }
  config.layout.targets[4].x -= 12;
  Install(kTouchVisible);
  Down(675, 307, 200800);
  assert(TouchBridge_Sample(0) == 1);
  Present(1);
  Vertex *v = &batch.vertices[4 * 7];
  assert(fabsf((v[0].x + v[2].x + 2) * 200 - 675) < .51f);
  assert(fabsf((1 - v[0].opacity) * (1 - v[4].opacity) - .10f) < .001f);
  // Force a wide stock notice and wheel across B. The uncovered draw
  // changes pixels but both protected presentations preserve the clear.
  for (int pass = 0; pass < 3; ++pass) {
    int notice = pass == 0 ? 0 : pass == 1 ? 500 : -1;
    TouchOverlay_Protect(800, 375, 256, 128, false, true, notice, false);
    assert((protected_area[2] > 675) == (pass != 0));
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    Present(1);
    unsigned char px[4];
    glReadPixels(675, 68, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    assert((px[0] || px[1] || px[2]) == (pass == 0));
  }
  TouchOverlay_Protect(800, 375, 256, 224, true, false, -1, false);
  assert(protected_area[0] < 280 && protected_area[2] > 520);
  TouchOverlay_Protect(800, 375, 256, 224, false, true, 0, false);
  puts("PASS label alpha floor and projected Classic and HD notice and wheel protection");
  config.layout.targets[4].width = 94; // 47 dp
  TouchSession_Publish(&config);
  TouchSession_Frame(true);
  assert(!TouchBridge_View() && !TouchBridge_Peek() && !TouchBridge_TakeTick());
  Present(0);
  config.layout = kTouchTestLayout;
  config.density = 1;
  config.theme = 1;
  Install(kTouchVisible);
  Press();
  config.theme = 2;
  TouchSession_Publish(&config);
  TouchSession_Frame(true);
  fail_heap = true;
  Present(0);
  fail_heap = false;
  assert(!TouchBridge_View() && !TouchBridge_Peek());
  TouchSession_Frame(true);
  Present(0);
  Install(kTouchVisible);
  Press();
  puts("PASS cancelled and disabled haptics, 2x surface, moved B, minimum size rejection and explicit artwork recovery");
}

int main(void) {
  assert(!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS));
  es = true;
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
  window = SDL_CreateWindow("session", 0, 0, 800, 375, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
  assert(window);
  SDL_GLContext context = Context();
  config = (TouchSnapshot){.layout = kTouchTestLayout, .density = 1, .opacity = .82f,
      .groups = {.5f,.2f,1,1}, .reduced = true, .auto_hide = true, .haptics = true};
  if (POCKET_TOUCH_GAMEPLAY) {
    ActionDrift();
    Modes();
    AutoHide();
#if POCKET_TOUCH_GAMEPLAY
    RevealQuick();
#endif
    Recovery();
    Budget("configured", kTouchVisible, false, 10000);
  } else {
    for (int i = 0; i < 3; ++i) {
      Install(i);
      assert(!TouchBridge_View() && !TouchBridge_TakeTick() && !devices.ready);
      for (int mask = 0; mask < 4096; ++mask) assert(TouchBridge_Sample(mask) == mask);
    }
    assert(!draws && !uploads);
    puts("PASS gated-off build ignores all three saved modes, 12288 masks unchanged and no draws, uploads or feedback");
  }
  TouchOverlay_Release(true);
  assert(created == deleted && !glGetError());
  SDL_GL_DeleteContext(context);
  SDL_DestroyWindow(window);
  SDL_Quit();
}
