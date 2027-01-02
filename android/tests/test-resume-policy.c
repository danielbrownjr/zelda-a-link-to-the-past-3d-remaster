// Drive the production swap gate against a simulated Android surface.
// As in SDL_EGL_GetSwapInterval, the getter caches the last successful request
// even when the same GL context returns on a different EGLSurface.
#include "src/opengl.c"
#include "lifecycle.h"
#include <assert.h>

Config g_config;
Hd2dPrefs g_hd2d_prefs;
static Uint32 now = 200;
static int size = 480, surface_interval = 1, cached_interval, sets, swaps, success, failures;
static int policy = -1;
static bool current = true, reject, manual;

Uint32 SDL_GetTicks(void) { return now; }
Uint32 SDL_GetWindowFlags(SDL_Window *w) { assert(w == g_window); return SDL_WINDOW_INPUT_FOCUS; }
void SDL_GL_GetDrawableSize(SDL_Window *w, int *x, int *y) {
  assert(w == g_window);
  *x = *y = size;
}
SDL_GLContext SDL_GL_GetCurrentContext(void) { return current ? g_context : NULL; }
SDL_Window *SDL_GL_GetCurrentWindow(void) { return current ? g_window : NULL; }
int SDL_GL_SetSwapInterval(int n) {
  assert(current && size);
  ++sets;
  if (reject) return -1;
  surface_interval = cached_interval = n;
  return 0;
}
int SDL_GL_GetSwapInterval(void) { return cached_interval; }
void SDL_GL_SwapWindow(SDL_Window *w) {
  assert(w == g_window && current && size);
  ++swaps;
}
static GLenum GL_APIENTRY NoError(void) { return GL_NO_ERROR; }
GLenum (GL_APIENTRY *_ptrc_glGetError)(void) = NoError;
bool Hd2d_GraphicsContextLost(void) { return false; }
bool __wrap_OpenGLRenderer_RecoverLostContext(SDL_Window *w, bool replace) {
  (void)w;
  (void)replace;
  assert(false);  // The context must survive all these cases.
  return false;
}
void PocketHyrule_Log(const char *msg) { assert(*msg); }
void PocketHyrule_LogSdlError(const char *msg) { (void)msg; assert(false); }
void GpuTimer_End(bool submitted) { assert(submitted); }
void Qual_Event(const char *name) {
  if (!strcmp(name, "resume_policy_ok")) ++success;
  if (!strcmp(name, "resume_policy_failed")) ++failures;
}
void Qual_Boundary(QualPhase phase) { (void)phase; }
void Qual_SwapPolicy(int interval, bool limit) { policy = interval; manual = limit; }
void Qual_BeforeSwap(void) {}
void Qual_AfterSwap(void) {}

static void Event(PocketLifecycle *s, Uint32 type, Uint8 detail) {
  SDL_Event e = {.window = {.type = type, .event = detail}};
  PocketLifecycle_Event(s, &e);
}

static void InterruptedStart(Uint32 event) {
  PocketLifecycle s = PocketLifecycle_Start(g_window);
  Uint32 deadline = now;
  int skipped = 0;
  const int before = sets, accepted = success;
  g_swap_interval = -1;  // No swap before the interruption.
  if (event == SDL_WINDOWEVENT) {
    Event(&s, SDL_WINDOWEVENT, SDL_WINDOWEVENT_FOCUS_LOST);
    now += 99;
    Event(&s, SDL_WINDOWEVENT, SDL_WINDOWEVENT_FOCUS_GAINED);
  } else if (event == SDL_APP_DIDENTERBACKGROUND) {
    Event(&s, event, 0);
    now += 99;
    Event(&s, SDL_APP_DIDENTERFOREGROUND, 0);
  } else {
    // A surface can also start suspended without an SDL lifecycle event.
    size = 0;
    now += 40;
    assert(PocketLifecycle_Frame(&s, g_window, &deadline, &skipped) == kPocketFrameSuspended);
    assert(now - deadline == 40 && sets == before);
    size = 480;
    current = false;
    now += 50;
    assert(PocketLifecycle_Frame(&s, g_window, &deadline, &skipped) == kPocketFrameSuspended);
    assert(now - deadline == 90 && sets == before);
    current = true;
    now += 9;
  }
  assert(PocketLifecycle_Frame(&s, g_window, &deadline, &skipped) == kPocketFrameReady);
  assert(now == deadline && !skipped && sets == before);
  SwapWindow(800, 375);
  now += 10;
  assert(PocketLifecycle_Frame(&s, g_window, &deadline, &skipped) == kPocketFrameReady);
  SwapWindow(800, 375);
  assert(deadline == now - 10 && sets == before + 1 && success == accepted + 1);
}

int main(void) {
  static int window, context;
  g_window = (SDL_Window *)&window;
  g_context = &context;
  PocketLifecycle s = PocketLifecycle_Start(g_window);
  Uint32 deadline = now;
  int skipped = 0;
  assert(PocketLifecycle_Frame(&s, g_window, &deadline, &skipped) == kPocketFrameReady);
  g_hd2d_prefs.vsync = 0;
  SwapWindow(800, 375);
  SwapWindow(800, 375);
  assert(sets == 1 && swaps == 2 && surface_interval == 0 && manual && !success);

  Event(&s, SDL_APP_DIDENTERBACKGROUND, 0);
  assert(PocketLifecycle_Frame(&s, g_window, &deadline, &skipped) == kPocketFrameSuspended);
  // SDL's thread blocked. The EGL surface was replaced, preserving the GL context.
  surface_interval = 1;
  now += 4000;
  current = false;
  size = 0;
  Event(&s, SDL_APP_DIDENTERFOREGROUND, 0);
  assert(PocketLifecycle_Frame(&s, g_window, &deadline, &skipped) == kPocketFrameSuspended);
  size = 720;
  assert(PocketLifecycle_Frame(&s, g_window, &deadline, &skipped) == kPocketFrameSuspended);
  assert(sets == 1 && SDL_GL_GetSwapInterval() == 0 && surface_interval == 1);
  current = true;
  assert(PocketLifecycle_Frame(&s, g_window, &deadline, &skipped) == kPocketFrameReady);
  SwapWindow(800, 375);
  assert(surface_interval == 0 && sets == 2 && policy == 0 && success == 1);
  assert(now == deadline && !skipped);
  puts("PASS same GL context, new surface, stale SDL interval 0, surface 1 restored to 0");

  // A lifecycle edge can be coalesced in a single SDL event drain.
  Event(&s, SDL_APP_DIDENTERBACKGROUND, 0);
  Event(&s, SDL_APP_DIDENTERFOREGROUND, 0);
  now += 350;
  skipped = 2;
  g_hd2d_prefs.vsync = 1;
  assert(PocketLifecycle_Frame(&s, g_window, &deadline, &skipped) == kPocketFrameReady);
  SwapWindow(800, 375);
  assert(now == deadline && skipped == 0 && policy == 1 && sets == 3 && success == 2);
  now += 10;
  Event(&s, SDL_WINDOWEVENT, SDL_WINDOWEVENT_FOCUS_GAINED);
  assert(PocketLifecycle_Frame(&s, g_window, &deadline, &skipped) == kPocketFrameReady);
  SwapWindow(800, 375);
  assert(sets == 3 && deadline == now - 10 && swaps == 5);
  puts("PASS coalesced background and foreground, current preference, duplicate focus ignored");

  Event(&s, SDL_WINDOWEVENT, SDL_WINDOWEVENT_FOCUS_LOST);
  Event(&s, SDL_WINDOWEVENT, SDL_WINDOWEVENT_FOCUS_GAINED);
  reject = true;
  assert(PocketLifecycle_Frame(&s, g_window, NULL, NULL) == kPocketFrameReady);
  for (int i = 0; i < 32; ++i) SwapWindow(800, 375);
  assert(sets == 4 && failures == 1 && success == 2 && policy == -1 && swaps == 37);
  reject = false;
  Event(&s, SDL_WINDOWEVENT, SDL_WINDOWEVENT_FOCUS_LOST);
  Event(&s, SDL_WINDOWEVENT, SDL_WINDOWEVENT_FOCUS_GAINED);
  assert(PocketLifecycle_Frame(&s, g_window, NULL, NULL) == kPocketFrameReady);
  SwapWindow(800, 375);
  assert(sets == 5 && success == 3 && policy == 1 && manual);
  g_config.disable_frame_delay = true;
  g_hd2d_prefs.vsync = 0;
  Event(&s, SDL_APP_DIDENTERBACKGROUND, 0);
  Event(&s, SDL_APP_DIDENTERFOREGROUND, 0);
  assert(PocketLifecycle_Frame(&s, g_window, &deadline, &skipped) == kPocketFrameReady);
  SwapWindow(800, 375);
  assert(sets == 6 && policy == 1 && !manual && !g_hd2d_prefs.vsync && success == 4);
  puts("PASS failure reported once, no retry storm, retry on resume, limiter settings intact");

  g_config.disable_frame_delay = false;
  InterruptedStart(SDL_APP_DIDENTERBACKGROUND);
  InterruptedStart(SDL_WINDOWEVENT);
  InterruptedStart(0);
  puts("PASS 99 ms before first frame, background, focus or unavailable surface, one rebase and swap request");
}
