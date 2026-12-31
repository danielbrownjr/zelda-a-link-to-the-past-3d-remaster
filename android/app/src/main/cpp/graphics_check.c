#include <SDL.h>
#include "lifecycle.h"
#include "src/opengl.h"
#include "hd2d/hd2d.h"
#include "hd2d/scene.h"

static Hd2dScene scene;
static uint16_t tiles[0x8000];
static uint16_t blocks[0x4000];
static uint16_t palette[256];

static void PrepareScene(void) {
  // Original color blocks and a light exercise the shared terrain and compositing passes.
  scene.w = scene.h = 64 + 2 * kHd2dMargin;
  scene.x0 = scene.y0 = -8 * kHd2dMargin;
  scene.view_x = scene.focus_x = 232;
  scene.view_y = scene.focus_y = 232;
  scene.iris = -1;
  scene.brightness = 1;
  scene.valid = true;
  scene.map_version = 1;
  scene.vram = tiles;
  scene.blocks = blocks;
  scene.cgram = scene.full_colours = palette;
  palette[1] = 7 | 20 << 5 | 21 << 10;
  palette[2] = 15 | 11 << 5 | 24 << 10;
  for (int i = 0; i < 8; ++i) {
    tiles[i] = 0xff;
    tiles[16 + i] = 0xff00;
  }
  for (int y = 0; y < scene.h; ++y) {
    for (int x = 0; x < scene.w; ++x) {
      const int index = y * scene.w + x;
      scene.words[index] = (x / 6 + y / 6) & 1;
      scene.from[index] = -1;
    }
  }
  scene.num_lights = 1;
  scene.lights[0] = (Hd2dLight){232, 232, 24, 110, 0.75f, 0.42f, 0.2f};
}

int PocketHyrule_CheckGraphics(void) {
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
    PocketHyrule_LogSdlError("SDL initialization failed");
    return 1;
  }
  struct RendererFuncs renderer;
  OpenGLRenderer_Create(&renderer, true);
  SDL_Window *window = SDL_CreateWindow("Pocket Hyrule graphics check", 0, 0, 0, 0,
                                         SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_ALLOW_HIGHDPI);
  if (!window || !renderer.Initialize(window)) {
    PocketHyrule_LogSdlError("GLES setup failed");
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }

  PrepareScene();
  OpenGLRenderer_SetDiagnosticScene(&scene);
  Hd2d_SetEnabled(true, true);
  PocketLifecycle lifecycle = PocketLifecycle_Start(window);
  bool running = true;
  int result = 0;
  while (running) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
      PocketLifecycle_Event(&lifecycle, &event);
      if (event.type == SDL_QUIT || event.type == SDL_APP_TERMINATING ||
          (event.type == SDL_KEYDOWN &&
           (event.key.keysym.sym == SDLK_ESCAPE || event.key.keysym.sym == SDLK_AC_BACK)) ||
          (event.type == SDL_CONTROLLERBUTTONDOWN && event.cbutton.button == SDL_CONTROLLER_BUTTON_B))
        running = false;
      if (event.type == SDL_CONTROLLERDEVICEADDED && SDL_IsGameController(event.cdevice.which) &&
          !SDL_GameControllerFromPlayerIndex(0))
        SDL_GameControllerOpen(event.cdevice.which);
    }
    if (!running) break;

    const PocketFrameState frame = PocketLifecycle_Frame(&lifecycle, window);
    if (frame == kPocketFrameFailed) {
      result = 1;
      break;
    }
    if (frame == kPocketFrameReady && lifecycle.redraw) {
      uint8_t *pixels;
      int pitch;
      renderer.BeginDraw(256, 224, &pixels, &pitch);
      if (!pixels) {
        PocketHyrule_Log("Could not allocate the diagnostic frame.");
        result = 1;
        break;
      }
      for (int y = 0; y < 224; ++y) {
        uint32_t *row = (uint32_t *)(pixels + y * pitch);
        for (int x = 0; x < 256; ++x) row[x] = ((x / 32) ^ (y / 32)) & 1 ? 0xff38808a : 0xff704b91;
      }
      renderer.EndDraw();
      if (!OpenGLRenderer_ContextLost()) {
        lifecycle.redraw = false;
        if (OpenGLRenderer_DiagnosticRendered()) {
          PocketHyrule_Log("GLES check rendered the synthetic HD-2D scene");
        } else {
          PocketHyrule_Log("HD-2D graphics check failed. The 2D fallback is active.");
          result = 1;
        }
      }
    }
    SDL_Delay(16);
  }
  OpenGLRenderer_SetDiagnosticScene(NULL);
  renderer.Destroy();
  SDL_DestroyWindow(window);
  SDL_Quit();
  return result;
}
