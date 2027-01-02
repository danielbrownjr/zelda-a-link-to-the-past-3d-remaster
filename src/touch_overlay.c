// Final presentation only. Desktop builds opt in solely in ROM-free fixtures.
#ifdef POCKET_TOUCH_PRESENTATION
#include "touch_overlay.h"
#include "android/touch-art/atlas.h"
#include "third_party/gl_core/gl_core_3_1.h"
#include "third_party/stb/stb_image.h"
#include <SDL.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__ANDROID__) || defined(POCKET_TOUCH_BRIDGE_FIXTURE)
#include "android/app/src/main/cpp/touch_bridge.h"
#define USE_BRIDGE 1
#ifdef POCKET_TOUCH_CONFIG
#include "android/app/src/main/cpp/touch_session.h"
#if POCKET_TOUCH_GAMEPLAY
#include "touch_quick.h"
#include "hd2d/first_start.h"
#define TOUCH_LIVE_WHEEL 1
#endif
#endif
#endif

typedef struct {
  float x, y, u, v;
  float opacity, light;
} Vertex;
#ifdef TOUCH_LIVE_WHEEL
// Up to 120 item glyphs, 15 control glyphs, 20 slot/label quads,
// two arrows, 12 accents, wheel and the movement control.
enum { kQuads = 192 };
#else
enum { kQuads = 64 };
#endif
enum { kSamplerBinding = 0x8919, kPage = 1024 };
typedef struct {
  Vertex vertices[4 * kQuads];
  unsigned count;
  float width, height, opacity;
} Batch;

static Batch batch;
static struct {
  GLuint texture, program, vao, vbo, ebo;
  int theme;
  bool srgb;
#ifdef POCKET_TOUCH_CONFIG
  GLint protected_area;
#endif
  void (GL_APIENTRY *bind_sampler)(GLuint, GLuint);
  void (GL_APIENTRY *disable_i)(GLenum, GLuint);
  void (GL_APIENTRY *blend_i)(GLuint, GLenum, GLenum, GLenum, GLenum);
  void (GL_APIENTRY *equation_i)(GLuint, GLenum, GLenum);
} page;
static struct {
  int mode, theme;
  bool analog;
  float opacity;
  unsigned submissions;
  uint32_t last;
  float press[kTouchMaxTargets];
} view = {
#if defined(USE_BRIDGE) && POCKET_TOUCH_TEST_LAYOUT && !defined(POCKET_TOUCH_CONFIG)
  .mode = kTouchVisible,
#endif
  .theme = kTouchRoyal, .opacity = .88f
};
static int wheel = -1;
#if !defined(USE_BRIDGE)
static TouchInput fixture;
static bool test_diagnostic;
TouchInput *TouchOverlay_TestInput(void) { return &fixture; }
void TouchOverlay_TestDiagnostic(bool active) { test_diagnostic = active; }
void TouchOverlay_TestWheel(int sector) { wheel = (unsigned)sector < 8 ? sector : -1; }
#endif

enum { kVertexBytes = sizeof(batch.vertices), kIndexBytes = kQuads * 6 * sizeof(uint16_t) };
_Static_assert(2 * sizeof(Batch) + 2 * kIndexBytes <= 65536, "overlay geometry budget");
_Static_assert(kPage * kPage * 4 + kVertexBytes + kIndexBytes <= 4608 * 1024, "overlay GPU budget");

unsigned TouchOverlay_Submissions(void) { return view.submissions; }

static void ResetPressed(void) {
  memset(view.press, 0, sizeof(view.press));
  view.last = 0;
}

bool TouchOverlay_Configure(int mode, int theme, bool analog, float opacity) {
  bool valid = (unsigned)mode <= kTouchInvisible && (unsigned)theme < kTouchThemeCount &&
               opacity >= .05f && opacity <= 1;
#ifdef USE_BRIDGE
  if (!POCKET_TOUCH_ACTIVE && mode != kTouchDisabled) valid = false;
#endif
  if (!valid) mode = kTouchDisabled;
  if (view.mode != mode || !valid) {
#ifdef USE_BRIDGE
    TouchBridge_SetEnabled(mode != kTouchDisabled);
#else
    TouchInput_Configure(&fixture, mode == kTouchDisabled ? NULL : &kTouchTestLayout);
#endif
    ResetPressed();
    wheel = -1;
  }
  view.mode = mode;
  if (valid) {
    view.theme = theme;
    view.analog = analog;
    view.opacity = opacity;
  }
  return valid;
}

static void DropPage(bool current) {
  if (current) {
    if (page.program) glDeleteProgram(page.program);
    if (page.texture) glDeleteTextures(1, &page.texture);
    if (page.vao) glDeleteVertexArrays(1, &page.vao);
    if (page.vbo) glDeleteBuffers(1, &page.vbo);
    if (page.ebo) glDeleteBuffers(1, &page.ebo);
  }
  memset(&page, 0, sizeof(page));
}

void TouchOverlay_Release(bool current) {
  DropPage(current);
  TouchOverlay_Suspend();
}

void TouchOverlay_Suspend(void) {
  ResetPressed();
  wheel = -1;
#ifdef USE_BRIDGE
  TouchBridge_SetActive(false);
#else
  TouchInput_Cancel(&fixture);
#endif
}

// The package and source SHA-256 comparison is enforced by verify-apk.py.
// These inexpensive integrity checks reject an incomplete or mismatched page.
static uint32_t Check(const unsigned char *p, size_t size) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < size; i++) h = (h ^ p[i]) * 16777619u;
  return h;
}

static unsigned char *Decode(int theme) {
  const char *root = "touch";
#ifndef __ANDROID__
  root = getenv("POCKET_TOUCH_ASSETS");
  if (!root) return NULL;
#endif
  char path[1024];
  int len = snprintf(path, sizeof(path), "%s/%s.png", root, kTouchAtlasNames[theme]);
  if (len < 0 || (size_t)len >= sizeof(path)) return NULL;
  SDL_RWops *file = SDL_RWFromFile(path, "rb");
  if (!file) return NULL;
  size_t n = kTouchAtlasBytes[theme];
  unsigned char *bytes = n <= 1024 * 1024 && SDL_RWsize(file) == (Sint64)n ? malloc(n) : NULL;
  bool read = bytes && SDL_RWread(file, bytes, 1, n) == n;
  SDL_RWclose(file);
  int w, h, channels;
  unsigned char *pixels = NULL;
  if (read && Check(bytes, n) == kTouchAtlasFileFNV[theme] &&
      stbi_info_from_memory(bytes, (int)n, &w, &h, &channels) && w == kPage && h == kPage && channels == 4) {
    pixels = stbi_load_from_memory(bytes, (int)n, &w, &h, &channels, 4);
    if (pixels && Check(pixels, kPage * kPage * 4) != kTouchAtlasFNV[theme]) {
      stbi_image_free(pixels);
      pixels = NULL;
    }
  }
  free(bytes);
  return pixels;
}

// GLES converts writes to an sRGB surface automatically. Core GL converts
// only when FRAMEBUFFER_SRGB is enabled. Never change the game's transfer mode.
// Unassociate display RGB, decode, premultiply in linear light and encode once
// for the sRGB texture unit. The lookup table exists only during preparation.
static bool LinearPage(unsigned char *pixels) {
  unsigned char *lut = malloc(256 * 256);
  if (!lut) return false;
  for (int a = 0; a < 256; ++a) {
    for (int c = 0; c <= a; ++c) {
      double v = a ? (double)c / a : 0;
      double f = (v <= .04045 ? v / 12.92 : pow((v + .055) / 1.055, 2.4)) * a / 255;
      double s = f <= .0031308 ? 12.92 * f : 1.055 * pow(f, 1 / 2.4) - .055;
      lut[a * 256 + c] = (unsigned char)lround(255 * s);
    }
  }
  for (int i = 0; i < kPage * kPage * 4; i += 4) {
    int a = pixels[i + 3];
    for (int c = 0; c < 3; ++c) {
      if (pixels[i + c] > a) { free(lut); return false; }
      pixels[i + c] = lut[a * 256 + pixels[i + c]];
    }
  }
  free(lut);
  return true;
}

static GLuint Compile(GLenum kind, bool es, const char *body) {
  GLuint shader = glCreateShader(kind);
  if (!shader) return 0;
  const char *parts[] = {es ? "#version 300 es\nprecision highp float;\n" : "#version 330 core\n", body};
  glShaderSource(shader, 2, parts, NULL);
  glCompileShader(shader);
  GLint ok = 0;
  glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
  if (ok) return shader;
  glDeleteShader(shader);
  return 0;
}

#ifdef POCKET_TOUCH_CONFIG
// Transient stock UI stays above configurable artwork. Coordinates are in
// framebuffer pixels, bottom origin. The scissor and input plane stay intact.
static float protected_area[8];

void TouchOverlay_Protect(int w, int h, int source_w, int source_h, bool hd,
                          bool stretch, int notice, bool fps) {
  memset(protected_area, 0, sizeof(protected_area));
  if (w <= 0 || h <= 0 || source_w <= 0 || source_h <= 0) return;
  float x = (float)w / source_w, y = (float)h / source_h;
  if (hd) {
    source_w = 256;
    source_h = 224;
    x = y = h < 224 ? 1 : h / 224;
  } else if (!stretch) x = y = fminf(x, y);
  float cx = w * .5f, bottom = (h - source_h * y) * .5f;
  if (notice) {
    bool wheel_open = notice < 0;
    float half = (wheel_open ? 121 : notice * .5f) * x + 2;
    protected_area[0] = cx - half;
    protected_area[2] = cx + half;
    protected_area[1] = wheel_open ? h * .5f - 101 * y - 2 : bottom + 7 * y - 2;
    protected_area[3] = wheel_open ? h * .5f + 32 * y + 2 : bottom + 26 * y + 2;
  }
  if (fps) {
    protected_area[4] = cx - source_w * x * .5f - 2;
    protected_area[5] = bottom;
    protected_area[6] = protected_area[4] + 154 * x + 4;
    protected_area[7] = bottom + 24 * y + 2;
  }
}
#endif

static bool Program(bool es) {
  GLuint vs = Compile(GL_VERTEX_SHADER, es,
    "layout(location=0) in vec4 corner; layout(location=1) in vec2 tint;"
    "out vec2 uv; out vec2 shade;"
    "void main(){gl_Position=vec4(corner.xy,0.,1.);uv=corner.zw;shade=tint;}");
  GLuint fs = Compile(GL_FRAGMENT_SHADER, es,
    "uniform sampler2D atlas; in vec2 uv; in vec2 shade; out vec4 result;"
#ifdef POCKET_TOUCH_CONFIG
    "uniform vec4 keep[2];"
    "bool insideRect(vec4 r){vec2 p=gl_FragCoord.xy;"
    "return all(greaterThanEqual(p,r.xy)) && all(lessThan(p,r.zw));}"
    "void main(){if(insideRect(keep[0]) || insideRect(keep[1])) discard;"
#else
    "void main(){"
#endif
    "vec4 p=texture(atlas,uv);result=vec4(p.rgb*shade.y,p.a)*shade.x;}");
  GLint ok = 0;
  if (vs && fs && (page.program = glCreateProgram()) != 0) {
    glAttachShader(page.program, vs);
    glAttachShader(page.program, fs);
    glLinkProgram(page.program);
    glGetProgramiv(page.program, GL_LINK_STATUS, &ok);
#ifdef POCKET_TOUCH_CONFIG
    if (ok) {
      page.protected_area = glGetUniformLocation(page.program, "keep[0]");
      if (page.protected_area < 0) ok = 0;
    }
#endif
  }
  if (vs) glDeleteShader(vs);
  if (fs) glDeleteShader(fs);
  return ok != 0;
}

#ifdef TOUCH_LIVE_WHEEL
// The final strip of the verified 1024 page is unused. Stamp the existing
// notice font at 3x here, once per page, before transfer conversion. No
// text textures, runtime glyph cache or per-frame allocations.
static TouchAtlasRect Glyph(char c) {
  return (TouchAtlasRect){2 + (c - '-') * 18, 962, 15, 21};
}

static const TouchAtlasRect kPlate = {850, 962, 72, 40};

static void StampLabels(unsigned char *rgba) {
  for (char c = '-'; c <= 'Z'; ++c) {
    char text[2] = {c, 0};
    unsigned glyph[7 * 5] = {0};
    Hd2dText(glyph, 5, 0, 0, text, 1);
    TouchAtlasRect r = Glyph(c);
    for (int y = 0; y < r.h; ++y)
      for (int x = 0; x < r.w; ++x)
        if (glyph[y / 3 * 5 + x / 3])
          memset(rgba + 4 * ((r.y + y) * kPage + r.x + x), 255, 4);
  }
  // A neutral, bevel-cut field behind the lettering. Invert it on selection.
  for (int y = 0; y < kPlate.h; ++y) {
    int inset = y < 5 ? 5 - y : y >= 35 ? y - 34 : 0;
    memset(rgba + 4 * ((kPlate.y + y) * kPage + kPlate.x + inset),
           255, 4 * (kPlate.w - 2 * inset));
  }
}
#endif

static bool Upload(bool es) {
  unsigned char *pixels = Decode(page.theme);
  if (!pixels) return false;
#ifdef TOUCH_LIVE_WHEEL
  StampLabels(pixels);
#endif
  GLint encoding = GL_LINEAR;
  glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, es ? GL_BACK : GL_BACK_LEFT,
                                       GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING, &encoding);
  page.srgb = encoding == GL_SRGB && (es || glIsEnabled(GL_FRAMEBUFFER_SRGB));
  if (page.srgb && !LinearPage(pixels)) {
    stbi_image_free(pixels);
    return false;
  }
  glGenTextures(1, &page.texture);
  if (!page.texture) { stbi_image_free(pixels); return false; }
  glBindTexture(GL_TEXTURE_2D, page.texture);
  GLint pbo, row, x, y, alignment;
  glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &pbo);
  glGetIntegerv(GL_UNPACK_ROW_LENGTH, &row);
  glGetIntegerv(GL_UNPACK_SKIP_PIXELS, &x);
  glGetIntegerv(GL_UNPACK_SKIP_ROWS, &y);
  glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
  glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
  glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, page.srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8,
               kPage, kPage, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
  stbi_image_free(pixels);
  glPixelStorei(GL_UNPACK_ALIGNMENT, alignment);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, row);
  glPixelStorei(GL_UNPACK_SKIP_PIXELS, x);
  glPixelStorei(GL_UNPACK_SKIP_ROWS, y);
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER, pbo);
  return true;
}

// The engine also writes lighting into attachment one. Only change index zero.
// On GL 3.3 without indexed blending, equations and factors are global.
static bool LoadFunctions(bool es) {
  GLint major, minor;
  glGetIntegerv(GL_MAJOR_VERSION, &major);
  glGetIntegerv(GL_MINOR_VERSION, &minor);
  bool core = es ? major > 3 || (major == 3 && minor >= 2) : major >= 4;
  const char *suffix = "";
  if (es && !core) {
    if (SDL_GL_ExtensionSupported("GL_EXT_draw_buffers_indexed")) suffix = "EXT";
    else if (SDL_GL_ExtensionSupported("GL_OES_draw_buffers_indexed")) suffix = "OES";
    else return false;
  }
  page.bind_sampler = SDL_GL_GetProcAddress("glBindSampler");
  char name[64];
  snprintf(name, sizeof(name), "glDisablei%s", suffix);
  page.disable_i = SDL_GL_GetProcAddress(name);
  if (!page.bind_sampler || !page.disable_i || !glEnablei || !glColorMaski) return false;
  if (es || core || SDL_GL_ExtensionSupported("GL_ARB_draw_buffers_blend")) {
    if (!es && !core) suffix = "ARB";
    snprintf(name, sizeof(name), "glBlendFuncSeparatei%s", suffix);
    page.blend_i = SDL_GL_GetProcAddress(name);
    snprintf(name, sizeof(name), "glBlendEquationSeparatei%s", suffix);
    page.equation_i = SDL_GL_GetProcAddress(name);
    if (!page.blend_i || !page.equation_i) return false;
  }
  return true;
}

static bool Prepare(bool es) {
  int theme = view.theme;
#ifdef TOUCH_LIVE_WHEEL
  // In Invisible mode the only drawable is transient item UI.
  if (view.mode == kTouchInvisible) theme = kTouchClear;
#endif
  if (page.texture && page.theme == theme) return true;
  DropPage(true);
  page.theme = theme;
  if (!LoadFunctions(es) || !Upload(es) || !Program(es)) return false;
  glGenVertexArrays(1, &page.vao);
  glGenBuffers(1, &page.vbo);
  glGenBuffers(1, &page.ebo);
  if (!page.vao || !page.vbo || !page.ebo) return false;
  uint16_t indices[kQuads * 6];
  for (int i = 0; i < kQuads; i++) {
    static const int corners[] = {0, 1, 2, 0, 2, 3};
    for (int j = 0; j < 6; j++) indices[i * 6 + j] = 4 * i + corners[j];
  }
  glBindVertexArray(page.vao);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, page.ebo);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);
  glBindBuffer(GL_ARRAY_BUFFER, page.vbo);
  glBufferData(GL_ARRAY_BUFFER, kVertexBytes, NULL, GL_DYNAMIC_DRAW);
  glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), NULL);
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)offsetof(Vertex, opacity));
  glEnableVertexAttribArray(0);
  glEnableVertexAttribArray(1);
  return true;
}

static const GLenum kSwitches[] = {
  GL_SCISSOR_TEST, GL_STENCIL_TEST, GL_DEPTH_TEST, GL_CULL_FACE,
  GL_RASTERIZER_DISCARD, GL_SAMPLE_ALPHA_TO_COVERAGE, GL_SAMPLE_COVERAGE
};

typedef struct {
  GLint viewport[4], clip[4], program, vao, vbo, fb, active, tex, sampler;
  GLint src, dst, src_alpha, dst_alpha, rgb, alpha;
  GLboolean flags[SDL_arraysize(kSwitches)], blend, mask[4];
} State;

static void Save(State *s) {
  glGetIntegerv(GL_CURRENT_PROGRAM, &s->program);
  glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &s->vao);
  glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &s->vbo);
  glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &s->fb);
  glGetIntegerv(GL_VIEWPORT, s->viewport);
  glGetIntegerv(GL_SCISSOR_BOX, s->clip);
  glGetIntegerv(GL_BLEND_SRC_RGB, &s->src);
  glGetIntegerv(GL_BLEND_DST_RGB, &s->dst);
  glGetIntegerv(GL_BLEND_SRC_ALPHA, &s->src_alpha);
  glGetIntegerv(GL_BLEND_DST_ALPHA, &s->dst_alpha);
  glGetIntegerv(GL_BLEND_EQUATION_RGB, &s->rgb);
  glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &s->alpha);
  glGetBooleanv(GL_COLOR_WRITEMASK, s->mask);
  s->blend = glIsEnabled(GL_BLEND);
  for (unsigned i = 0; i < SDL_arraysize(kSwitches); i++) s->flags[i] = glIsEnabled(kSwitches[i]);
  glGetIntegerv(GL_ACTIVE_TEXTURE, &s->active);
  glActiveTexture(GL_TEXTURE0);
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &s->tex);
  glGetIntegerv(kSamplerBinding, &s->sampler);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
}

static void Blend(GLint src, GLint dst, GLint sa, GLint da, GLint rgb, GLint alpha) {
  if (page.blend_i) {
    page.blend_i(0, src, dst, sa, da);
    page.equation_i(0, rgb, alpha);
  } else {
    glBlendFuncSeparate(src, dst, sa, da);
    glBlendEquationSeparate(rgb, alpha);
  }
}

static void Restore(const State *s, bool drew) {
  if (drew) {
    glViewport(s->viewport[0], s->viewport[1], s->viewport[2], s->viewport[3]);
    glScissor(s->clip[0], s->clip[1], s->clip[2], s->clip[3]);
    for (unsigned i = 0; i < SDL_arraysize(kSwitches); i++) {
      if (s->flags[i]) glEnable(kSwitches[i]); else glDisable(kSwitches[i]);
    }
    if (!s->blend) page.disable_i(GL_BLEND, 0);
    Blend(s->src, s->dst, s->src_alpha, s->dst_alpha, s->rgb, s->alpha);
    glColorMaski(0, s->mask[0], s->mask[1], s->mask[2], s->mask[3]);
    page.bind_sampler(0, s->sampler);
    glUseProgram(s->program);
  }
  glBindVertexArray(s->vao);  // element binding is part of the VAO
  glBindBuffer(GL_ARRAY_BUFFER, s->vbo);
  glBindTexture(GL_TEXTURE_2D, s->tex);
  glActiveTexture(s->active);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s->fb);
}

// Coordinates are physical drawable pixels, origin at top left. A negative
// extent mirrors the accent, never the target or the letters.
static void Sprite(const TouchAtlasRect *a, float x, float y, float w, float h, float angle, float light) {
  if (batch.count == kQuads) return;
  const float u[] = {(a->x + .5f) / kPage, (a->x + a->w - .5f) / kPage};
  const float v[] = {(a->y + .5f) / kPage, (a->y + a->h - .5f) / kPage};
  float c = angle ? cosf(angle) : 1, s = angle ? sinf(angle) : 0;
  for (int i = 0; i < 4; ++i) {
    int r = i == 1 || i == 2, b = i >= 2;
    float dx = (r - .5f) * w, dy = (b - .5f) * h;
    batch.vertices[batch.count * 4 + i] = (Vertex){
      2 * (x + c * dx - s * dy) / batch.width - 1, 1 - 2 * (y + s * dx + c * dy) / batch.height,
      u[r], v[b], batch.opacity, light
    };
  }
  batch.count++;
}

static void Quad(int part, float x, float y, float w, float h, float angle, float light) {
  Sprite(&kTouchAtlasRects[part], x, y, w, h, angle, light);
}

static void Artwork(int part, float x, float y, float w, float h, float light) {
  const TouchAtlasRect *a = &kTouchAtlasRects[part];
  float scale = fminf(w / a->w, h / a->h);
  Quad(part, x, y, a->w * scale, a->h * scale, 0, light);
}

#ifdef POCKET_TOUCH_CONFIG
// Reuse a clipped copy of the face in the same batch. For opaque lettering
// the two over operations give a combined alpha of at least 90%.
static void ProtectLabel(int group) {
  if (batch.opacity >= .9f || !batch.count || batch.count == kQuads) return;
  float x = group == kTouchQD ? .28f : group == 1 ? .31f : group == 2 ? .175f : .09f;
  float y = group == 1 ? .17f : .22f;
  Vertex *src = &batch.vertices[(batch.count - 1) * 4];
  Vertex *dst = src + 4;
  for (int i = 0; i < 4; ++i) {
    Vertex a = src[i], b = src[(i + 2) % 4];
    dst[i] = (Vertex){
      (a.x + b.x) / 2 + x * (a.x - b.x), (a.y + b.y) / 2 + y * (a.y - b.y),
      (a.u + b.u) / 2 + x * (a.u - b.u), (a.v + b.v) / 2 + y * (a.v - b.v),
      (.90f - batch.opacity) / (1 - batch.opacity), a.light
    };
  }
  ++batch.count;
}
#endif

static void Unavailable(int part, float x, float y, float w, float h) {
  Artwork(part, x, y, w, h, .58f);
#ifdef TOUCH_LIVE_WHEEL
  if (part == kTouchArt_QD) ProtectLabel(kTouchQD);
#endif
  Artwork(kTouchArt_Mark, x + w * .32f, y + h * .24f, h * .40f, h * .40f, 1);
}

// Preview-only wheel. No command, item selection or ownership path.
static void Wheel(float scale) {
  float x = batch.width / 2, y = batch.height * .47f;
  Artwork(kTouchArt_Wheel, x, y, 222 * scale, 222 * scale, 1);
  for (int i = 0; i < 8; ++i) {
    float angle = i * .78539816f;
    float cx = x + 78 * scale * sinf(angle), cy = y - 78 * scale * cosf(angle);
    Artwork(kTouchArt_Slot, cx, cy, 50 * scale, 24 * scale, wheel == i ? 1 : .72f);
    if (i != wheel) continue;
    for (int sx = -1; sx <= 1; sx += 2)
      for (int sy = -1; sy <= 1; sy += 2)
        Quad(kTouchArt_Corner, cx + sx * 22 * scale, cy + sy * 10 * scale,
             -sx * 14 * scale, -sy * 14 * scale, 0, 1);
  }
  Artwork(kTouchArt_QD, x, y, 56 * scale, 56 * scale, 1);
  Artwork(kTouchArt_Prev, x - 142 * scale, y, 46 * scale, 32 * scale, 1);
  Artwork(kTouchArt_Next, x + 142 * scale, y, 46 * scale, 32 * scale, 1);
  Unavailable(kTouchArt_LT, x - 186 * scale, y - 62 * scale, 70 * scale, 32 * scale);
  Unavailable(kTouchArt_RT, x + 186 * scale, y - 62 * scale, 70 * scale, 32 * scale);
}

#ifdef TOUCH_LIVE_WHEEL
static float LetterScale(float pitch) {
  // Six 5x7 letters and five gaps fit between both rims. Keep strokes
  // pixel-aligned whenever the surface has at least 48 pixels per cell.
  return fmaxf(1, roundf(pitch / 48));
}

static void Label(float x, float y, float pitch, const char *text, int n, float ink) {
  float step = LetterScale(pitch);
  float unit = fminf(step, .74f * pitch / (n * 6 - 1));
  float w = 5 * unit, h = 7 * fminf(step, .028f * pitch);
  x -= (n - 1) * 3 * unit;
  for (int i = 0; i < n; ++i, x += 6 * unit) {
    if (text[i] < '-' || text[i] > 'Z') continue;
    TouchAtlasRect glyph = Glyph(text[i]);
    Sprite(&glyph, roundf(x - w / 2) + w / 2, roundf(y - h / 2) + h / 2, w, h, 0, ink);
  }
}

static void Tile(float x, float y, float pitch, const char *text, bool selected, bool enabled) {
  float p = pitch;
  Quad(kTouchArt_Slot, x, y, p, p * .86f, 0, enabled ? 1 : .52f);
  if (!text[0]) {
    Artwork(kTouchArt_Mark, x, y, p * .29f, p * .29f, 1);
    return;
  }
  int n = (int)strlen(text);
  int first = n;
  if (n > 6) {
    // Prefer a word break, including the second space in "4 GOOD BEE".
    const char *space = strrchr(text, ' ');
    first = space ? (int)(space - text) : n / 2;
  }
  int second = first + (text[first] == ' ');
  int longest = first > n - second ? first : n - second;
  float width = fminf(.80f * p, .08f * p + (longest * 6 - 1) * LetterScale(p));
  batch.opacity = selected || page.theme == kTouchClear ? 1 : .80f;
  Sprite(&kPlate, x, y, width, p * (first == n ? .265f : .48f), 0, selected ? 1 : .025f);
  batch.opacity = 1;
  float ink = selected ? .01f : enabled ? 1 : .55f;
  Label(x, first == n ? y : y - .115f * p, p, text, first, ink);
  if (second < n) Label(x, y + .115f * p, p, text + second, n - second, ink);
  if (selected) {
    for (int sx = -1; sx <= 1; sx += 2)
      for (int sy = -1; sy <= 1; sy += 2)
        Quad(kTouchArt_Corner, x + sx * .39f * p, y + sy * .35f * p,
             -sx * .19f * p, -sy * .19f * p, 0, 1);
  }
}

static void ItemWheel(const TouchQuickView *q, float sx, float sy) {
  static const int offsets[8][2] = {{0,-1},{1,-1},{1,0},{1,1},{0,1},{-1,1},{-1,0},{-1,-1}};
  const float *wheel = TouchSession_Current()->wheel;
  float cx = wheel[0] * sx, cy = wheel[1] * sy;
  float dx = wheel[2] * sx, dy = wheel[2] * sy, p = fminf(dx, dy);
  batch.opacity = 1;
  Quad(kTouchArt_Wheel, cx, cy, 3 * dx, 3 * dy, 0, 1);
  for (int i = 0; i < 8; i++) {
    float x = cx + offsets[i][0] * dx, y = cy + offsets[i][1] * dy;
    Tile(x, y, p, q->labels[i], i == q->hot, q->labels[i][0] != 0);
  }
  int pages = (q->count + 7) / 8;
  char center[] = "CANCEL 1/1";
  center[7] += q->page;
  center[9] += pages - 1;
  Tile(cx, cy, p, pages ? center : "CANCEL EMPTY", q->pressed == kWheelCancel, true);
  float rail = cx + 2 * dx * wheel[3];
  for (int i = -1; i <= 1; i += 2) {
    int part = i < 0 ? kTouchArt_Prev : kTouchArt_Next;
    bool down = q->pressed == (i < 0 ? kWheelPrev : kWheelNext);
    Artwork(part, rail, cy + i * dy, p, p, pages <= 1 ? .5f : 1);
    if (pages <= 1)
      Artwork(kTouchArt_Mark, rail, cy + i * dy, p * .41f, p * .41f, 1);
    else if (down)
      Artwork(kTouchArt_Press, rail, cy + i * dy - .34f * p, p * .44f, p * .15f, 1);
  }
  // The gesture uses a short press for swapping. The tap wheel is
  // the only state where the rail is a second route to the recent item.
  bool swap = q->latched && q->swap;
  Tile(rail, cy, p, "SWAP", swap && q->pressed == kWheelSwap, swap);
  if (!swap) Artwork(kTouchArt_Mark, rail, cy + .28f * p, .31f * p, .31f * p, 1);
}
#endif

static void Compose(const TouchInput *input, int width, int height, uint32_t now) {
  static const int parts[] = {kTouchArt_Select, kTouchArt_Start, kTouchArt_A, kTouchArt_B,
                             kTouchArt_X, kTouchArt_Y, kTouchArt_L, kTouchArt_R};
  const TouchStream *s = &input->stream;
  const TouchLayout *layout = &input->layout;
  float sx = (float)width / layout->width, sy = (float)height / layout->height;
  uint32_t elapsed = view.last ? now - view.last : 45;
  view.last = now;
  batch.count = 0;
  batch.width = width;
  batch.height = height;
  batch.opacity = view.opacity;
#ifdef TOUCH_LIVE_WHEEL
  const TouchQuickView *quick = TouchQuick_View();
  if (!quick && view.mode == kTouchInvisible) return;  // epoch retired during preparation
#endif
  for (int i = 0; i < layout->count; i++) {
    const TouchTarget *t = &layout->targets[i];
#ifdef POCKET_TOUCH_CONFIG
#ifdef TOUCH_LIVE_WHEEL
    if (quick && (view.mode == kTouchInvisible || t->control != kTouchMovement)) {
      view.press[i] = 0;
      continue;
    }
#endif
    int group = !i ? 0 : i < 3 ? 1 : (i < 7 || t->control == kTouchQD) ? 2 : 3;
    batch.opacity = fmaxf(.20f, view.opacity * TouchSession_Current()->groups[group]);
#endif
    float x = roundf(t->x * sx), y = roundf(t->y * sy);
    float w = t->width * sx, h = t->height * sy;
    if (t->control == kTouchMovement) {
      float d = fminf(w, h);
      float angle = s->sector * .78539816f;
      float dx = s->movement ? sinf(angle) * d : 0, dy = s->movement ? -cosf(angle) * d : 0;
      Artwork(view.analog ? kTouchArt_StickBase : kTouchArt_Dpad, x, y, d, d, 1);
      if (view.analog)
        Artwork(kTouchArt_StickCap, x + .24f * dx, y + .24f * dy, .48f * d, .48f * d, 1);
      if (s->movement)
        Quad(kTouchArt_Accent, x + .34f * dx, y + .34f * dy, .22f * d, .22f * d, angle, 1);
      continue;
    }
    bool down = false;
    for (int j = 0; j < s->count; j++) down |= s->contacts[j].target == i;
    int part;
    if (t->control == kTouchQD) {
#ifdef TOUCH_LIVE_WHEEL
      if (!TouchQuick_Available()) {
        view.press[i] = 0;
        Unavailable(kTouchArt_QD, x, y, w, h);
        continue;
      }
      part = kTouchArt_QD;
      down = TouchQuick_Held();
#else
      continue;
#endif
    } else {
      part = parts[t->control - 4];
    }
    float p = view.press[i];
    p = down ? fminf(1, p + elapsed / 45.f) : fmaxf(0, p - elapsed / 75.f);
    bool immediate = view.theme == kTouchClear;
#ifdef POCKET_TOUCH_CONFIG
    immediate |= TouchSession_Current()->reduced;
#endif
    if (immediate) p = down ? 1 : 0;
    view.press[i] = p;
    float scale = 1 - .06f * p;
    Artwork(part, x, y, w * scale, h * scale, 1 - .16f * p);
#ifdef POCKET_TOUCH_CONFIG
    ProtectLabel(t->control == kTouchQD ? kTouchQD : group);
#endif
    if (down) {
      float d = .48f * fminf(w, h);
      Artwork(kTouchArt_Press, x, y - h * .33f, d, d / 3, 1);
    }
  }
#ifdef TOUCH_LIVE_WHEEL
  if (quick) ItemWheel(quick, sx, sy);
#endif
  if (wheel >= 0) Wheel(fminf(sx, sy));
}

static void Draw(int width, int height) {
  glViewport(0, 0, width, height);
  glScissor(0, 0, width, height);
  glEnable(GL_SCISSOR_TEST);
  for (unsigned i = 1; i < SDL_arraysize(kSwitches); i++) glDisable(kSwitches[i]);
  glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  glEnablei(GL_BLEND, 0);
  Blend(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_FUNC_ADD, GL_FUNC_ADD);
  glUseProgram(page.program);
#ifdef POCKET_TOUCH_CONFIG
  glUniform4fv(page.protected_area, 2, protected_area);
#endif
  page.bind_sampler(0, 0);
  glBindTexture(GL_TEXTURE_2D, page.texture);
  glBindVertexArray(page.vao);
  glBindBuffer(GL_ARRAY_BUFFER, page.vbo);
  glBufferSubData(GL_ARRAY_BUFFER, 0, batch.count * 4 * sizeof(Vertex), batch.vertices);
  glDrawElements(GL_TRIANGLES, batch.count * 6, GL_UNSIGNED_SHORT, NULL);
}

unsigned TouchOverlay_Present(bool es, int width, int height, bool diagnostic) {
  if (view.mode == kTouchDisabled) return GL_NO_ERROR;
#ifdef USE_BRIDGE
  const TouchInput *input = TouchBridge_View();
#else
  const TouchInput *input = &fixture;
  diagnostic |= test_diagnostic;
#endif
  if (diagnostic || width <= 0 || height <= 0) {
    TouchOverlay_Suspend();
    return GL_NO_ERROR;
  }
  if (!input || !input->layout.count) {
    ResetPressed();
    return GL_NO_ERROR;
  }
  bool transient = false;
#ifdef TOUCH_LIVE_WHEEL
  transient = TouchQuick_Modal();
#endif
  if (view.mode == kTouchInvisible && !transient) {
#ifdef USE_BRIDGE
    TouchBridge_Presented();
#endif
    return GL_NO_ERROR;
  }
#ifdef POCKET_TOUCH_CONFIG
  if (!transient && TouchSession_Hidden(&input->stream, SDL_GetTicks())) {
    ResetPressed();
    TouchBridge_Presented();
    return GL_NO_ERROR;
  }
#endif
  State state;
  Save(&state);
  bool prepared = Prepare(es);
  GLenum error = glGetError();
  if (prepared && !error) {
    Compose(input, width, height, SDL_GetTicks());
    if (batch.count) Draw(width, height);
    error = glGetError();
  }
  if (error != GL_CONTEXT_LOST) {
    Restore(&state, prepared);
    GLenum restore = glGetError();
    if (!error || restore == GL_CONTEXT_LOST) error = restore;
  }
  if (!prepared || error) {
    // Explicit reconfiguration is required after a failure. No per-frame retry.
    TouchOverlay_Configure(kTouchDisabled, kTouchRoyal, false, 1);
    DropPage(error != GL_CONTEXT_LOST);
    if (!error) SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Touch artwork unavailable. Touch disabled.");
    return error;
  }
#ifdef USE_BRIDGE
  TouchBridge_Presented();
#endif
  if (batch.count) view.submissions++;
  return GL_NO_ERROR;
}
#endif
