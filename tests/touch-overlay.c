// Host GL/GLES probe. Inspect private GL handles and geometry without adding
// test entry points to the Android library. The producer is the real JNI ring.
#include "src/touch_overlay.c"
#include <assert.h>
#include <time.h>

static bool es, measure, fail_buffer, fail_heap;
static unsigned allocations, draws, uploads, created, deleted;
static SDL_Window *window;

void *__real_malloc(size_t);
void *__real_calloc(size_t, size_t);
void *__real_realloc(void *, size_t);
void *__wrap_malloc(size_t n) {
  if (measure) allocations++;
  return fail_heap ? NULL : __real_malloc(n);
}
void *__wrap_calloc(size_t n, size_t m) {
  if (measure) allocations++;
  return __real_calloc(n, m);
}
void *__wrap_realloc(void *old, size_t n) {
  if (measure) allocations++;
  return __real_realloc(old, n);
}

static __typeof__(glDrawElements) real_draw;
static __typeof__(glDrawArrays) real_arrays;
static __typeof__(glTexImage2D) real_image;
static __typeof__(glTexSubImage2D) real_subimage;
static __typeof__(glGenBuffers) real_buffers;
static __typeof__(glGenTextures) real_textures;
static __typeof__(glDeleteTextures) real_delete;

static void GL_APIENTRY DrawCount(GLenum mode, GLsizei n, GLenum type, const void *p) {
  assert(n > 0 && n <= 6 * kQuads);
  draws++;
  real_draw(mode, n, type, p);
}
static void GL_APIENTRY Arrays(GLenum mode, GLint first, GLsizei n) {
  draws++;
  real_arrays(mode, first, n);
}
static void GL_APIENTRY UploadCount(GLenum t, GLint l, GLint f, GLsizei w, GLsizei h, GLint b,
                                    GLenum fmt, GLenum type, const void *p) {
  uploads++;
  real_image(t, l, f, w, h, b, fmt, type, p);
}
static void GL_APIENTRY SubImage(GLenum t, GLint l, GLint x, GLint y, GLsizei w, GLsizei h,
                                 GLenum fmt, GLenum type, const void *p) {
  uploads++;
  real_subimage(t, l, x, y, w, h, fmt, type, p);
}
static void GL_APIENTRY Buffers(GLsizei n, GLuint *ids) {
  if (fail_buffer) memset(ids, 0, n * sizeof(*ids));
  else real_buffers(n, ids);
}
static void GL_APIENTRY Textures(GLsizei n, GLuint *ids) {
  assert(created == deleted);  // never two resident atlas pages
  created += n;
  real_textures(n, ids);
}
static void GL_APIENTRY Delete(GLsizei n, const GLuint *ids) {
  deleted += n;
  real_delete(n, ids);
}

static SDL_GLContext Context(void) {
  SDL_GLContext c = SDL_GL_CreateContext(window);
  assert(c && ogl_LoadFunctions() != ogl_LOAD_FAILED);
  if (es && !glEnablei) {
    glEnablei = SDL_GL_GetProcAddress("glEnableiEXT");
    glColorMaski = SDL_GL_GetProcAddress("glColorMaskiEXT");
  }
  real_draw = glDrawElements; glDrawElements = DrawCount;
  real_arrays = glDrawArrays; glDrawArrays = Arrays;
  real_image = glTexImage2D; glTexImage2D = UploadCount;
  real_subimage = glTexSubImage2D; glTexSubImage2D = SubImage;
  real_buffers = glGenBuffers; glGenBuffers = Buffers;
  real_textures = glGenTextures; glGenTextures = Textures;
  real_delete = glDeleteTextures; glDeleteTextures = Delete;
  return c;
}

static void Mode(int mode, int theme) {
  assert(TouchOverlay_Configure(mode, theme, false, .8f));
  TouchBridge_SetActive(true);
  assert((TouchBridge_View() != NULL) == (mode != kTouchDisabled));
}

static uint64_t Press(void) {
  static int64_t t = 20000;
  t += 100;
  uint64_t token = TouchBridge_Begin(800, 375, t);
  TouchPacket p = {.action = kTouchDown, .device = 3, .count = 1, .changed = 11,
                   .points = {{11, 681, 307}}};
  assert(token && TouchBridge_Post(token, t, &p));
  SDL_Event event;
  assert(SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_USEREVENT, SDL_LASTEVENT) == 1);
  assert(TouchBridge_Event(&event));
  assert(TouchBridge_Sample(0x10) == 0x11);
  return token;
}

static void Present(int count) {
  unsigned before = draws;
  assert(!TouchOverlay_Present(es, 800, 375, false));
  assert(draws == before + count && glGetError() == GL_NO_ERROR);
}

static void Ownership(void) {
  Mode(kTouchDisabled, 0);
  assert(!TouchBridge_Begin(800, 375, 1000));
  for (int i = 0; i < 4096; ++i) assert(TouchBridge_Sample(i) == i);
  Present(0);
  Mode(kTouchInvisible, 0);
  assert(!TouchBridge_Begin(800, 375, 1001));
  Present(0);
  Press();
  Present(0);
  assert(TouchBridge_Peek() == 1 && !uploads);
  Mode(kTouchVisible, 0);
  assert(!TouchBridge_Peek() && !TouchBridge_Begin(800, 375, 1002));
  Present(1);
  Press();
  unsigned before = draws;
  assert(!TouchOverlay_Present(es, 800, 375, true) && draws == before);
  assert(!TouchBridge_View() && !TouchBridge_Peek());
  Mode(kTouchVisible, 0);
  Present(1);
  Press();
  const TouchInput *input = TouchBridge_View();
  TouchLayout initial = input->layout;
  for (int theme = 0; theme < 4; theme++) {
    Mode(kTouchVisible, theme);
    Present(1);
    assert(batch.count == 10);  // down chevron is immediate even within a clock tick
    Compose(input, 800, 375, view.last + 45);
    assert(view.press[4] == 1 && batch.count == 10);
    assert(!memcmp(&initial, &input->layout, sizeof(initial)) && TouchBridge_Peek() == 1);
    const int sizes[][2] = {{568,320},{640,360},{800,375},{960,432},{1024,768},{1280,800}};
    for (int j = 0; j < 6; ++j) for (int density = 1; density <= 4; ++density) {
      int w = sizes[j][0] * density, h = sizes[j][1] * density;
      Compose(input, w, h, SDL_GetTicks());
      for (int i = 0; i < initial.count; i++) {
        int index = i + (i > 4);  // extra chevron after B
        Vertex *v = &batch.vertices[index * 4];
        float x = (v[0].x + v[2].x + 2) * .25f * w;
        float y = (2 - v[0].y - v[2].y) * .25f * h;
        assert(fabsf(x - initial.targets[i].x * w / initial.width) <= .51f);
        assert(fabsf(y - initial.targets[i].y * h / initial.height) <= .51f);
      }
    }
  }
  Mode(kTouchDisabled, 0);
  assert(!TouchBridge_Peek() && TouchBridge_Sample(1) == 1);
  Present(0);
  assert(!TouchOverlay_Configure(kTouchVisible, 4, false, 1));
  assert(!TouchOverlay_Configure(kTouchVisible, 0, false, NAN));
  assert(!TouchOverlay_Configure(kTouchVisible, 0, false, 0));
  puts("PASS disabled 4096 masks, invisible hold, diagnostics, theme-independent owners and 864 centers");
}

static void DirtyState(void) {
  Mode(kTouchVisible, 1);
  GLuint fb, vao, buffers[3], tex, sampler;
  void (GL_APIENTRY *gen)(GLsizei, GLuint *) = SDL_GL_GetProcAddress("glGenSamplers");
  void (GL_APIENTRY *bind)(GLuint, GLuint) = SDL_GL_GetProcAddress("glBindSampler");
  void (GL_APIENTRY *drop)(GLsizei, const GLuint *) = SDL_GL_GetProcAddress("glDeleteSamplers");
  assert(gen && bind && drop);
  gen(1, &sampler);
  bind(0, sampler);
  real_textures(1, &tex);
  glBindTexture(GL_TEXTURE_2D, tex);
  glGenFramebuffers(1, &fb);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fb);
  glGenVertexArrays(1, &vao);
  glBindVertexArray(vao);
  glGenBuffers(3, buffers);
  glBindBuffer(GL_ARRAY_BUFFER, buffers[0]);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffers[1]);
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER, buffers[2]);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, 18);
  glPixelStorei(GL_UNPACK_SKIP_PIXELS, 2);
  glPixelStorei(GL_UNPACK_SKIP_ROWS, 3);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 8);
  glViewport(9, 12, 64, 32);
  glScissor(7, 13, 9, 18);
  glBlendEquationSeparate(GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT);
  glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_DST_ALPHA, GL_ZERO);
  glColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_FALSE);
  glEnablei(GL_BLEND, 1);
  for (size_t i = 0; i < SDL_arraysize(kSwitches); ++i) glEnable(kSwitches[i]);
  glActiveTexture(GL_TEXTURE3);
  State a = {0}, b = {0};
  Save(&a);
  Restore(&a, false);
  assert(!glGetError());
  Present(1);
  Save(&b);
  Restore(&b, false);
  assert(!memcmp(&a, &b, sizeof(a)));
  GLint v;
#define SAME(k, e) do { glGetIntegerv(k, &v); assert(v == (GLint)(e)); } while (0)
  SAME(GL_ELEMENT_ARRAY_BUFFER_BINDING, buffers[1]);
  SAME(GL_PIXEL_UNPACK_BUFFER_BINDING, buffers[2]);
  SAME(GL_UNPACK_ROW_LENGTH, 18);
  SAME(GL_UNPACK_SKIP_PIXELS, 2);
  SAME(GL_UNPACK_SKIP_ROWS, 3);
  SAME(GL_UNPACK_ALIGNMENT, 8);
  SAME(GL_READ_FRAMEBUFFER_BINDING, 0);
#undef SAME
  glActiveTexture(GL_TEXTURE0);
  glDeleteFramebuffers(1, &fb);
  real_delete(1, &tex);
  drop(1, &sampler);
  glDeleteVertexArrays(1, &vao);
  glDeleteBuffers(3, buffers);
  glDisable(GL_BLEND);
  glColorMask(1,1,1,1);
  for (size_t i = 0; i < SDL_arraysize(kSwitches); ++i) glDisable(kSwitches[i]);
  glViewport(0,0,800,375);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
  glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
  glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  assert(!glGetError());
  puts("PASS hostile state, distinct draw and read targets, VAO/EBO, unpack, sampler and enables restored");
}

// Analytic bilinear reference at the A target. Compare every RGB value,
// including the transparent apron. The default offscreen target is linear RGBA8.
static int Channel(const unsigned char *rgba, float x, float y, int c, int bg) {
  const TouchAtlasRect *r = &kTouchAtlasRects[kTouchArt_A];
  float u = x / 56 * (r->w - 1), v = y / 56 * (r->h - 1);
  int x0 = (int)u, y0 = (int)v;
  float value = 0;
  for (int i = 0; i < 2; i++) for (int j = 0; j < 2; j++) {
    float wx = i ? u - x0 : 1 - (u - x0), wy = j ? v - y0 : 1 - (v - y0);
    const unsigned char *p = rgba + 4 * ((r->y + y0 + j) * kPage + r->x + x0 + i);
    value += wx * wy * (p[c] * .8f + bg * (1 - p[3] * .8f / 255));
  }
  return (int)lroundf(value);
}

static void Edges(void) {
  static const int colors[][3] = {{0,0,0},{255,255,255},{255,0,255}};
  unsigned char out[56 * 56 * 4];
  int peak = 0;
  for (int theme = 0; theme < 4; ++theme) {
    Mode(kTouchVisible, theme);
    unsigned char *rgba = Decode(theme);
    assert(rgba);
    for (int bg = 0; bg < 3; bg++) {
      const int *c = colors[bg];
      glClearColor(c[0] / 255.f, c[1] / 255.f, c[2] / 255.f, 1);
      glClear(GL_COLOR_BUFFER_BIT);
      Present(1);
      assert(!page.srgb);
      glReadPixels(711, 375 - 249 - 28, 56, 56, GL_RGBA, GL_UNSIGNED_BYTE, out);
      for (int y = 0; y < 56; ++y) for (int x = 0; x < 56; ++x) for (int j = 0; j < 3; ++j) {
        int delta = abs(Channel(rgba, x + .5f, y + .5f, j, c[j]) - out[4*((55-y)*56+x)+j]);
        if (delta > peak) peak = delta;
      }
    }
    assert(LinearPage(rgba));
    stbi_image_free(rgba);
  }
  printf("GL readback display-space peak %d/255 over black, white and saturated magenta\n", peak);
  assert(peak <= 2 && !glGetError());
  puts("PASS four themes, 112896 channels, premultiplied bilinear edges, no neighbor bleed");
}

static void Faults(void) {
  const char *p = getenv("POCKET_TOUCH_ASSETS");
  assert(p);
  char *root = SDL_strdup(p);
  for (int kind = 0; kind < 3; ++kind) {
    TouchOverlay_Release(true);
    Mode(kTouchVisible, 3);
    Present(1);
    Press();
    Mode(kTouchVisible, kind);
    if (!kind) assert(!SDL_setenv("POCKET_TOUCH_ASSETS", "missing-touch-assets", 1));
    fail_heap = kind == 1;
    fail_buffer = kind == 2;
    Present(0);
    fail_heap = fail_buffer = false;
    assert(!SDL_setenv("POCKET_TOUCH_ASSETS", root, 1));
    TouchBridge_SetActive(true);
    assert(view.mode == kTouchDisabled && !TouchBridge_View() && !TouchBridge_Peek());
    assert(!TouchBridge_Begin(800, 375, 30000));
    assert(TouchBridge_Sample(0x100) == 0x100 && created == deleted);
    Present(0);
  }
  SDL_free(root);
  puts("PASS missing page, failed heap and failed GL resource retire ownership without retry");
}

static void Lifetime(void) {
  for (int i = 0; i < 12; i++) {
    Mode(kTouchVisible, i % 4);
    Present(1);
    assert(created == deleted + 1);
    GLuint old[] = {page.vbo, page.ebo, page.vao, page.texture, page.program};
    TouchOverlay_Release(true);
    assert(!glIsBuffer(old[0]) && !glIsBuffer(old[1]) && !glIsVertexArray(old[2]));
    assert(!glIsTexture(old[3]) && !glIsProgram(old[4]));
    assert(created == deleted);
  }
  puts("PASS 12 load and release cycles, zero leaked buffers, programs, arrays or pages");
}

static uint64_t Ns(void) {
  struct timespec t;
  assert(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) == 0);
  return (uint64_t)t.tv_sec * 1000000000u + t.tv_nsec;
}

static int Compare(const void *a, const void *b) {
  uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
  return (x > y) - (x < y);
}

static void Budget(const char *name, int mode, bool show_wheel, int count) {
  static uint64_t sample[10000];
  Mode(kTouchDisabled, 0);
  Mode(mode, 0);
  wheel = show_wheel ? 1 : -1;
  if (mode) {
    Present(mode == kTouchVisible);
    Press();
  }
  for (int i = 0; i < 40; i++) assert(!TouchOverlay_Present(es, 800, 375, false));
  glFinish();
  uploads = allocations = draws = 0;
  measure = true;
  for (int i = 0; i < count; i++) {
    uint64_t start = Ns();
    unsigned error = TouchOverlay_Present(es, 800, 375, false);
    sample[i] = Ns() - start;
    assert(!error);
  }
  measure = false;
  glFinish();
  qsort(sample, count, sizeof(*sample), Compare);
  printf("BUDGET %s %s samples=%d thread_p50_ns=%llu thread_p95_ns=%llu allocations=%u "
         "uploads=%u draws=%u geometry_bytes=%zu gpu_bytes=%zu\n",
         es ? "gles" : "gl", name, count, (unsigned long long)sample[count/2],
         (unsigned long long)sample[count*95/100-1], allocations, uploads, draws,
         2 * sizeof(Batch) + 2 * kIndexBytes, (size_t)kPage*kPage*4+kVertexBytes+kIndexBytes);
  assert(!allocations && !uploads && draws == (mode == kTouchVisible ? (unsigned)count : 0));
}

int main(int argc, char **argv) {
  assert(argc == 3 && (!strcmp(argv[1], "gl") || !strcmp(argv[1], "gles")));
  es = !strcmp(argv[1], "gles");
  int n = atoi(argv[2]);
  assert(n >= 100 && n <= 10000);
  setbuf(stdout, NULL);
  assert(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) == 0);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, es ? SDL_GL_CONTEXT_PROFILE_ES : SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, es ? 0 : 3);
  SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
  window = SDL_CreateWindow("test", 0, 0, 800, 375, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
  assert(window);
  SDL_GLContext first = Context();
  printf("Profile %s · %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
  Ownership();
  DirtyState();
  Edges();
  Faults();
  Lifetime();
  Mode(kTouchVisible, 0);
  Present(1);
  Press();
  Present(1);
  unsigned stale = page.texture;
  SDL_GLContext replacement = Context();
  TouchOverlay_Release(false);
  assert(!TouchBridge_View() && !page.texture && !page.vao && !page.program);
  assert(created == deleted + 1);  // never delete old names in the replacement context
  SDL_GL_DeleteContext(first);
  created = deleted = 0;
  Mode(kTouchVisible, 0);
  assert(!TouchBridge_Peek());
  unsigned old = uploads;
  Present(1);
  assert(uploads == old + 1 && glIsTexture(page.texture));
  printf("PASS replacement rebuilt one page (old name %u, new name %u)\n", stale, page.texture);
  Budget("off", kTouchDisabled, false, n);
  Budget("visible", kTouchVisible, false, n);
  Budget("wheel", kTouchVisible, true, n);
  Budget("hidden", kTouchInvisible, false, n);
  TouchOverlay_Release(true);
  assert(created == deleted && !glGetError());
  SDL_GL_DeleteContext(replacement);
  SDL_DestroyWindow(window);
  SDL_Quit();
  puts("PASS steady-state budgets and final teardown");
}
