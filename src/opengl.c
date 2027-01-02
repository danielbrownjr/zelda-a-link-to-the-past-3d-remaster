#include "third_party/gl_core/gl_core_3_1.h"
#include <SDL.h>
#include <stdio.h>
#include <stdbool.h>
#include <limits.h>
#include <string.h>
#include "types.h"
#include "opengl.h"
#include "qualification.h"
#include "gpu_timer.h"
#ifdef POCKET_TOUCH_PRESENTATION
#include "touch_overlay.h"
#endif
#include "glsl_shader.h"
#include "config.h"
#include "hd2d/hd2d.h"
#include "hd2d/settings.h"
#include "hd2d/states.h"
#ifdef __ANDROID__
#include "graphics_report.h"
#endif

#define CODE(...) #__VA_ARGS__

static SDL_Window *g_window;
static SDL_GLContext g_context;
static unsigned g_vbo;
static uint8 *g_screen_buffer;
static size_t g_screen_buffer_size;
static int g_draw_width, g_draw_height;
static unsigned int g_program, g_VAO;
static GlTextureWithSize g_texture;
static GlslShader *g_glsl_shader;
static bool g_opengl_es;
static int g_swap_interval = -1;
static bool g_was_3d;
static bool g_context_lost;
#ifdef __ANDROID__
static bool g_resume_policy;
static const struct Hd2dScene *g_diagnostic_scene;
static bool g_diagnostic_rendered;
#endif

static void GL_APIENTRY MessageCallback(GLenum source,
                GLenum type,
                GLuint id,
                GLenum severity,
                GLsizei length,
                const GLchar *message,
                const void *userParam) {
  if (type == GL_DEBUG_TYPE_OTHER)
    return;

  fprintf(stderr, "GL CALLBACK: %s type = 0x%x, severity = 0x%x, message = %s\n",
          (type == GL_DEBUG_TYPE_ERROR ? "** GL ERROR **" : ""),
          type, severity, message);
}

static bool ReportGraphicsErrors(const char *operation) {
  bool failed = false;
  GLenum error;
  while ((error = glGetError()) != GL_NO_ERROR) {
    fprintf(stderr, "OpenGL %s (GL 0x%x).\n", operation, error);
#ifdef POCKET_MEASURE
    if (!failed) Qual_Event(error == GL_CONTEXT_LOST ? "context_loss" : "gl_error");
#endif
    failed = true;
    if (error == GL_CONTEXT_LOST) {
      g_context_lost = true;
      break;
    }
  }
  return failed;
}

// Waiting for the screen keeps pictures whole. The main loop still keeps the time: a picture that comes late
// is followed by one left out, and on a faster screen the game is not faster.
static void SwapWindow(int width, int height) {
  if (OpenGLRenderer_ContextLost()) return;
  bool draw_error = ReportGraphicsErrors("frame draw failed");
#ifdef POCKET_TOUCH_PRESENTATION
  // Every successful path has now resolved the game, notices and clean save preview.
  // Keep a failed presentation from leaving a live, unseen virtual controller.
  const bool diagnostic =
#ifdef __ANDROID__
      g_diagnostic_scene != NULL;
#else
      false;
#endif
  if (!draw_error) {
#if defined(POCKET_TOUCH_CONFIG) && POCKET_TOUCH_GAMEPLAY
    TouchOverlay_Protect(width, height, g_draw_width, g_draw_height, g_was_3d,
                         g_config.ignore_aspect_ratio, Hd2d_NoticeSpan(), Hd2d_FpsOn());
#endif
    unsigned error = TouchOverlay_Present(g_opengl_es, width, height, diagnostic);
    if (error) {
      fprintf(stderr, "Touch overlay disabled (GL 0x%x).\n", error);
      if (error == GL_CONTEXT_LOST) g_context_lost = true;
      draw_error = true;
    }
  } else {
    TouchOverlay_Release(!g_context_lost);
  }
#else
  (void)width;
  (void)height;
#endif
#ifdef __ANDROID__
  if (g_diagnostic_scene) g_diagnostic_rendered = g_was_3d && !draw_error;
#else
  (void)draw_error;
#endif
  if (g_context_lost) return;
#ifdef POCKET_MEASURE
  GpuTimer_End(!draw_error);
#endif
  const int wanted = g_config.disable_frame_delay || g_hd2d_prefs.vsync;
  if (wanted != g_swap_interval) {
    const int result = SDL_GL_SetSwapInterval(g_swap_interval = wanted);
#ifdef POCKET_MEASURE
    Qual_SwapPolicy(result == 0 ? SDL_GL_GetSwapInterval() : -1, !g_config.disable_frame_delay);
#ifdef __ANDROID__
    if (g_resume_policy) {
      Qual_Event(result == 0 ? "resume_policy_ok" : "resume_policy_failed");
      g_resume_policy = false;
    }
#endif
#else
    (void)result;
#endif
  }
#ifdef POCKET_MEASURE
  Qual_BeforeSwap();
#endif
  SDL_GL_SwapWindow(g_window);
#ifdef POCKET_MEASURE
  Qual_AfterSwap();
#endif
}

bool OpenGLRenderer_BeforePreview(void) {
  return OpenGLRenderer_ContextLost() || ReportGraphicsErrors("frame draw failed before preview");
}

bool OpenGLRenderer_PreviewError(void) {
  return OpenGLRenderer_ContextLost() || ReportGraphicsErrors("save state preview failed");
}

static bool OpenGLRenderer_InitContext(SDL_Window *window, SDL_GLContext adopted) {
  if (g_context) {
    SDL_SetError("Graphics context is already initialized");
    return false;
  }
  g_window = window;
  g_context_lost = false;
  const char *failure = "OpenGL presentation objects or shaders failed to initialize";
  g_context = adopted ? adopted : SDL_GL_CreateContext(window);
  if (!g_context) {
    fprintf(stderr, "Could not create the %s context: %s (select SDL or SDL-Software in zelda3.ini).\n",
            g_opengl_es ? "OpenGL ES 3.0" : "OpenGL 3.3", SDL_GetError());
    g_window = NULL;
    return false;
  }

  if (ogl_LoadFunctions() == ogl_LOAD_FAILED || !glGetIntegerv || !glGetString || !glGetError) {
    failure = "Could not load OpenGL context functions.";
    fprintf(stderr, "%s\n", failure);
    goto CONTEXT_FAIL;
  }
  GLint major = 0, minor = 0;
  glGetIntegerv(GL_MAJOR_VERSION, &major);
  glGetIntegerv(GL_MINOR_VERSION, &minor);
  const char *version = (const char *)glGetString(GL_VERSION);
#ifdef __ANDROID__
  PocketGraphics_Identify(version, (const char *)glGetString(GL_VENDOR), (const char *)glGetString(GL_RENDERER));
#endif
  if (major < 3 || (!g_opengl_es && major == 3 && minor < 3)) {
    failure = g_opengl_es ? "This device needs OpenGL ES 3.0 or later." : "This renderer requires OpenGL 3.3.";
    fprintf(stderr, "This renderer requires %s. Select SDL or SDL-Software in zelda3.ini.\n",
            g_opengl_es ? "OpenGL ES 3.0" : "OpenGL 3.3");
    goto CONTEXT_FAIL;
  }
  if (!version || (strncmp(version, "OpenGL ES ", 10) == 0) != g_opengl_es) {
    failure = "SDL returned a different OpenGL profile than requested.";
    fprintf(stderr, "%s\n", failure);
    goto CONTEXT_FAIL;
  }
  if (g_opengl_es) {
    const bool floating = SDL_GL_ExtensionSupported("GL_EXT_color_buffer_float");
    if (major == 3 && minor < 2) {
      const bool ext = SDL_GL_ExtensionSupported("GL_EXT_draw_buffers_indexed");
      const bool oes = SDL_GL_ExtensionSupported("GL_OES_draw_buffers_indexed");
      glColorMaski = (void (GL_APIENTRY *)(GLuint, GLboolean, GLboolean, GLboolean, GLboolean))
          (ext ? SDL_GL_GetProcAddress("glColorMaskiEXT") : oes ? SDL_GL_GetProcAddress("glColorMaskiOES") : NULL);
      glEnablei = (void (GL_APIENTRY *)(GLenum, GLuint))
          (ext ? SDL_GL_GetProcAddress("glEnableiEXT") : oes ? SDL_GL_GetProcAddress("glEnableiOES") : NULL);
    }
    GLint attachments = 0, buffers = 0, texture_size = 0;
    glGetIntegerv(GL_MAX_COLOR_ATTACHMENTS, &attachments);
    glGetIntegerv(GL_MAX_DRAW_BUFFERS, &buffers);
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &texture_size);
#ifdef __ANDROID__
    PocketGraphics_Limits(floating, glColorMaski && glEnablei, attachments, buffers, texture_size);
    Qual_Graphics(version, (const char *)glGetString(GL_VENDOR), (const char *)glGetString(GL_RENDERER),
                  floating, glColorMaski && glEnablei, attachments, buffers, texture_size);
#endif
    if (!floating) {
      failure = "HD-2D requires the GL_EXT_color_buffer_float extension.";
      fprintf(stderr, "%s\n", failure);
      goto CONTEXT_FAIL;
    }
    if (!glColorMaski || !glEnablei) {
      failure = "HD-2D requires indexed draw-buffer state (EXT or OES_draw_buffers_indexed).";
      fprintf(stderr, "%s\n", failure);
      goto CONTEXT_FAIL;
    }
    // The scene writes color and lighting data together and uses a 2048px shadow map.
    if (attachments < 2 || buffers < 2 || texture_size < 2048) {
      failure = "HD-2D requires two color targets and 2048-pixel textures.";
      fprintf(stderr, "%s\n", failure);
      goto CONTEXT_FAIL;
    }
  }
  if (!glGenVertexArrays || !glBindFramebuffer || !glCreateProgram || !glCreateShader ||
      !glReadPixels || !glBlitFramebuffer || !glCheckFramebufferStatus ||
      !glTexSubImage2D || !glDrawArrays || !glColorMaski || !glEnablei) {
    failure = "Could not load required OpenGL functions.";
    fprintf(stderr, "%s\n", failure);
    goto CONTEXT_FAIL;
  }

  Hd2d_SetGraphicsProfile(g_opengl_es);
#ifdef __ANDROID__
  SDL_Log("Graphics context: %s | %s", version, glGetString(GL_RENDERER));
#else
  fprintf(stderr, "Graphics context: %s | %s\n", version, glGetString(GL_RENDERER));
#endif
  if (kDebugFlag && !g_opengl_es && glDebugMessageCallback) {
    glEnable(GL_DEBUG_OUTPUT);
    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    glDebugMessageCallback(MessageCallback, 0);
  }

  glGenTextures(1, &g_texture.gl_texture);

  static const float kVertices[] = {
    // positions          // texture coords
    -1.0f,  1.0f, 0.0f,   0.0f, 0.0f, // top left
    -1.0f, -1.0f, 0.0f,   0.0f, 1.0f, // bottom left
     1.0f,  1.0f, 0.0f,   1.0f, 0.0f, // top right
     1.0f, -1.0f, 0.0f,   1.0f, 1.0f,  // bottom right
  };

  // create a vertex buffer object
  glGenBuffers(1, &g_vbo);

  // vertex array object
  glGenVertexArrays(1, &g_VAO);
  if (!g_texture.gl_texture || !g_vbo || !g_VAO || glGetError() != GL_NO_ERROR) {
    fprintf(stderr, "Could not allocate OpenGL presentation objects.\n");
    goto RESOURCE_FAIL;
  }
  // 1. bind Vertex Array Object
  glBindVertexArray(g_VAO);
  // 2. copy our vertices array in a buffer for OpenGL to use
  glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
  glBufferData(GL_ARRAY_BUFFER, sizeof(kVertices), kVertices, GL_STATIC_DRAW);
  if (glGetError() != GL_NO_ERROR) {
    fprintf(stderr, "Could not allocate the OpenGL presentation buffer.\n");
    goto RESOURCE_FAIL;
  }
  // position attribute
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)0);
  glEnableVertexAttribArray(0);
  // texture coord attribute
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void *)(3 * sizeof(float)));
  glEnableVertexAttribArray(1);

  // vertex shader
  const GLchar *vs_code_core = "#version 330 core\n" CODE(
  layout(location = 0) in vec3 aPos;
  layout(location = 1) in vec2 aTexCoord;
  out vec2 TexCoord;
  void main() {
    gl_Position = vec4(aPos, 1.0);
    TexCoord = vec2(aTexCoord.x, aTexCoord.y);
  }
);

  const GLchar *vs_code_es = "#version 300 es\n" CODE(
  layout(location = 0) in vec3 aPos;
  layout(location = 1) in vec2 aTexCoord;
  out vec2 TexCoord;
  void main() {
    gl_Position = vec4(aPos, 1.0);
    TexCoord = vec2(aTexCoord.x, aTexCoord.y);
  }
);

  const GLchar *vs_code = g_opengl_es ? vs_code_es : vs_code_core;
  unsigned int vs = glCreateShader(GL_VERTEX_SHADER);
  if (!vs) {
    fprintf(stderr, "Could not allocate the OpenGL vertex shader.\n");
    goto RESOURCE_FAIL;
  }
  glShaderSource(vs, 1, &vs_code, NULL);
  glCompileShader(vs);

  int success;
  char infolog[512];
  glGetShaderiv(vs, GL_COMPILE_STATUS, &success);
  if (!success) {
    glGetShaderInfoLog(vs, 512, NULL, infolog);
    fprintf(stderr, "2D vertex shader: %s\n", infolog);
    glDeleteShader(vs);
    goto RESOURCE_FAIL;
  }

  // fragment shader
  const GLchar *fs_code_core = "#version 330 core\n" CODE(
  out vec4 FragColor;
  in vec2 TexCoord;
  // texture samplers
  uniform sampler2D texture1;
  void main() {
    FragColor = texture(texture1, TexCoord);
  }
);

  const GLchar *fs_code_es = "#version 300 es\n" CODE(
  precision mediump float;
  out vec4 FragColor;
  in vec2 TexCoord;
  // texture samplers
  uniform sampler2D texture1;
  void main() {
    FragColor = texture(texture1, TexCoord);
  }
);


  const GLchar *fs_code = g_opengl_es ? fs_code_es : fs_code_core;
  unsigned int fs = glCreateShader(GL_FRAGMENT_SHADER);
  if (!fs) {
    fprintf(stderr, "Could not allocate the OpenGL fragment shader.\n");
    glDeleteShader(vs);
    goto RESOURCE_FAIL;
  }
  glShaderSource(fs, 1, &fs_code, NULL);
  glCompileShader(fs);

  glGetShaderiv(fs, GL_COMPILE_STATUS, &success);
  if (!success) {
    glGetShaderInfoLog(fs, 512, NULL, infolog);
    fprintf(stderr, "2D fragment shader: %s\n", infolog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    goto RESOURCE_FAIL;
  }

  // create program
  unsigned int program = g_program = glCreateProgram();
  if (!program) {
    fprintf(stderr, "Could not allocate the OpenGL presentation program.\n");
    glDeleteShader(vs);
    glDeleteShader(fs);
    goto RESOURCE_FAIL;
  }
  glAttachShader(program, vs);
  glAttachShader(program, fs);
  glLinkProgram(program);
  glDeleteShader(vs);
  glDeleteShader(fs);
  glGetProgramiv(program, GL_LINK_STATUS, &success);

  if (!success) {
    glGetProgramInfoLog(program, 512, NULL, infolog);
    fprintf(stderr, "2D shader link: %s\n", infolog);
    goto RESOURCE_FAIL;
  }

  if (g_config.shader)
    g_glsl_shader = GlslShader_CreateFromFile(g_config.shader, g_opengl_es);
  
#ifdef POCKET_MEASURE
  Qual_GpuCapability(GpuTimer_Init(g_opengl_es, major, minor));
#endif
  return true;

RESOURCE_FAIL:
  glDeleteProgram(g_program);
  glDeleteTextures(1, &g_texture.gl_texture);
  glDeleteBuffers(1, &g_vbo);
  glDeleteVertexArrays(1, &g_VAO);
  g_program = g_texture.gl_texture = g_vbo = g_VAO = 0;
CONTEXT_FAIL:
  SDL_GL_DeleteContext(g_context);
  g_context = NULL;
  g_window = NULL;
  SDL_SetError("%s", failure);
  return false;
}

static bool OpenGLRenderer_Init(SDL_Window *window) {
  return OpenGLRenderer_InitContext(window, NULL);
}

static void OpenGLRenderer_Release(bool current) {
#ifdef POCKET_TOUCH_PRESENTATION
  TouchOverlay_Release(current);
#endif
#ifdef POCKET_MEASURE
  GpuTimer_Release(current);
  Qual_GpuCapability(false);
#endif
  Hd2dStates_ReleaseGraphics(current);
  Hd2d_ReleaseGraphics(current);
  if (g_glsl_shader) GlslShader_Destroy(g_glsl_shader, current);
  g_glsl_shader = NULL;
  if (current) {
    glUseProgram(0);
    glDeleteProgram(g_program);
    glDeleteTextures(1, &g_texture.gl_texture);
    glDeleteBuffers(1, &g_vbo);
    glDeleteVertexArrays(1, &g_VAO);
  }
  g_context = NULL;
  g_window = NULL;
  g_program = g_vbo = g_VAO = 0;
  g_texture = (GlTextureWithSize){0};
  free(g_screen_buffer);
  g_screen_buffer = NULL;
  g_screen_buffer_size = 0;
  g_draw_width = g_draw_height = 0;
  g_swap_interval = -1;
#ifdef __ANDROID__
  g_resume_policy = false;
#endif
  g_was_3d = false;
  g_context_lost = false;
}

static void OpenGLRenderer_Destroy(void) {
  if (!g_context) return;
  SDL_GLContext owned = g_context;
  const bool current = !OpenGLRenderer_ContextLost() && (SDL_GL_GetCurrentContext() == owned ||
                       SDL_GL_MakeCurrent(g_window, owned) == 0);
  OpenGLRenderer_Release(current);
  SDL_GL_DeleteContext(owned);
}

bool OpenGLRenderer_RecoverLostContext(SDL_Window *window, bool replaced_by_sdl) {
  SDL_GLContext replacement = NULL;
  if (replaced_by_sdl && SDL_GL_GetCurrentWindow() == window)
    replacement = SDL_GL_GetCurrentContext();
  SDL_GLContext lost = g_context;
#ifdef POCKET_MEASURE
  Qual_Boundary(kQualRecovery);
  const bool same_handle = lost && replacement == lost;
#endif
  if (lost) {
    // SDL may have made a new EGL context current. Its object names can overlap the lost ones.
    OpenGLRenderer_Release(false);
    if (lost != replacement) SDL_GL_DeleteContext(lost);
  }
  const bool recovered = OpenGLRenderer_InitContext(window, replacement);
#ifdef POCKET_MEASURE
  Qual_Event(!recovered ? "context_recovery_failed" : !replacement ? "context_created" :
             same_handle ? "context_readopted" : "context_adopted");
#endif
  return recovered;
}

bool OpenGLRenderer_ContextLost(void) {
  return g_context_lost || Hd2d_GraphicsContextLost();
}

bool OpenGLRenderer_ContextIsCurrent(SDL_Window *window) {
  return g_context && !OpenGLRenderer_ContextLost() && SDL_GL_GetCurrentContext() == g_context &&
         SDL_GL_GetCurrentWindow() == window;
}

#ifdef __ANDROID__
// SDL can bind our existing context to a new EGL surface. Its swap interval
// getter is cached, so reapply the current preference on the first real draw.
// A failed request is reported and retried on the next resume or policy change.
void OpenGLRenderer_ResumePresentation(void) {
  g_swap_interval = -1;
  g_resume_policy = true;
}

void OpenGLRenderer_SetDiagnosticScene(const struct Hd2dScene *scene) {
  g_diagnostic_scene = scene;
}

bool OpenGLRenderer_DiagnosticRendered(void) {
  return g_diagnostic_rendered;
}
#endif

bool OpenGLRenderer_RecreateContext(void) {
  if (!g_context) return false;
  SDL_Window *window = g_window;
  OpenGLRenderer_Destroy();
  return OpenGLRenderer_Init(window);
}

static void SkippedPresentation(void) {
#ifdef POCKET_TOUCH_PRESENTATION
  TouchOverlay_Suspend();
#endif
}

static void OpenGLRenderer_BeginDraw(int width, int height, uint8 **pixels, int *pitch) {
  *pixels = NULL;
  *pitch = 0;
  if (!g_context || width <= 0 || height <= 0 || width > INT_MAX / 4 ||
      (size_t)height > SIZE_MAX / 4 / (size_t)width) {
    SkippedPresentation();
    return;
  }
  const size_t size = (size_t)width * height;
  if (size > g_screen_buffer_size) {
    uint8 *buffer = realloc(g_screen_buffer, size * 4);
    if (!buffer) {
      SkippedPresentation();
      fprintf(stderr, "Could not allocate the 2D frame buffer.\n");
      return;
    }
    g_screen_buffer = buffer;
    g_screen_buffer_size = size;
  }

  g_draw_width = width;
  g_draw_height = height;
  *pixels = g_screen_buffer;
  *pitch = width * 4;
}

// The pictures of the save states, where the picture of the game lies flat in the window.
static void ShowStates(int window_h, int x, int y, int w, int h) {
  const int top = window_h - y - h;
  Hd2dStates_Frame(window_h, x, top, w, h, x, top, (float)w / g_draw_width, (float)h / g_draw_height);
}

static void OpenGLRenderer_SubmitDraw(void) {
#ifdef __ANDROID__
  g_diagnostic_rendered = false;
#endif
  int drawable_width, drawable_height;

  SDL_GL_GetDrawableSize(g_window, &drawable_width, &drawable_height);
  if (drawable_width <= 0 || drawable_height <= 0) {
    SkippedPresentation();
    return;
  }
  
  int viewport_width = drawable_width, viewport_height = drawable_height;

  if (!g_config.ignore_aspect_ratio) {
    if (viewport_width * g_draw_height < viewport_height * g_draw_width)
      viewport_height = viewport_width * g_draw_height / g_draw_width;  // limit height
    else
      viewport_width = viewport_height * g_draw_width / g_draw_height;  // limit width
  }

  int viewport_x = (drawable_width - viewport_width) >> 1;
  int viewport_y = (drawable_height - viewport_height) >> 1;

  Hd2d_CountPicture();
  Hd2d_DrawNotice((unsigned *)g_screen_buffer, g_draw_width, g_draw_height, 16);
  if (!g_was_3d && g_draw_height > 40)
    Hd2d_DrawFps((unsigned *)g_screen_buffer, g_draw_width, 4, g_draw_height - 19, 16);
  ReportGraphicsErrors("error pending before frame upload");
  if (g_context_lost) return;
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, g_texture.gl_texture);
  const GLenum format = g_opengl_es ? GL_RGBA : GL_BGRA;
  const GLenum type = g_opengl_es ? GL_UNSIGNED_BYTE : GL_UNSIGNED_INT_8_8_8_8_REV;
  if (g_draw_width == g_texture.width && g_draw_height == g_texture.height) {
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, g_draw_width, g_draw_height, format, type, g_screen_buffer);
  } else {
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, g_draw_width, g_draw_height, 0, format, type, g_screen_buffer);
    if (g_opengl_es) {
      // The PPU writes BGRA bytes. GLES samples them as RGBA without requiring BGRA uploads.
      glTexParameteri(GL_TEXTURE_2D, 0x8e42 /* GL_TEXTURE_SWIZZLE_R */, GL_BLUE);
      glTexParameteri(GL_TEXTURE_2D, 0x8e44 /* GL_TEXTURE_SWIZZLE_B */, GL_RED);
    }
    g_texture.width = g_draw_width;
    g_texture.height = g_draw_height;
  }

  if (ReportGraphicsErrors("frame upload failed")) {
    SkippedPresentation();
    g_texture.width = g_texture.height = 0;
    return;
  }
  int filter = g_config.linear_filtering ? GL_LINEAR : GL_NEAREST;
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);

#ifdef __ANDROID__
  if (g_diagnostic_scene)
    g_was_3d = Hd2d_DrawDiagnosticScene(g_diagnostic_scene, g_texture.gl_texture, g_draw_width, g_draw_height,
                                      drawable_width, drawable_height);
  else
#endif
    g_was_3d = Hd2d_Draw(g_texture.gl_texture, g_draw_width, g_draw_height, 0, drawable_width, drawable_height);
  if (OpenGLRenderer_ContextLost()) return;
#ifdef __ANDROID__
  // A flat presentation can also be intentional. Report the path, not a presumed fault.
  static int previous_path;
  const int path = g_was_3d ? 1 : 2;
  if (!Qual_Enabled()) previous_path = 0;
  else if (path != previous_path) {
    Qual_Event(g_was_3d ? "hd2d_path" : "flat_path");
    previous_path = path;
  }
#endif
  if (g_was_3d) {
    // The menu lies in the middle, each of its pixels as large as a whole number of pixels of the window.
    int dot = drawable_height / 224 > 1 ? drawable_height / 224 : 1;
    Hd2dStates_Frame(drawable_height, 0, 0, drawable_width, drawable_height, (drawable_width - 256 * dot) / 2, (drawable_height - 224 * dot) / 2, dot, dot);
    SwapWindow(drawable_width, drawable_height);
    return;
  }

#ifdef __ANDROID__
  if (!g_diagnostic_scene)
#endif
  if (g_glsl_shader == NULL && Hd2d_DrawFlat(g_texture.gl_texture, g_draw_height, 0, drawable_width, drawable_height, viewport_x, viewport_y, viewport_width, viewport_height)) {
    ShowStates(drawable_height, viewport_x, viewport_y, viewport_width, viewport_height);
    SwapWindow(drawable_width, drawable_height);
    return;
  }
  if (OpenGLRenderer_ContextLost()) return;

  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, g_texture.gl_texture);
  glBindVertexArray(g_VAO);
  glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);

  if (g_glsl_shader) {
    if (GlslShader_Render(g_glsl_shader, &g_texture, viewport_x, viewport_y, viewport_width, viewport_height)) {
      ShowStates(drawable_height, viewport_x, viewport_y, viewport_width, viewport_height);
      SwapWindow(drawable_width, drawable_height);
      return;
    }
    GlslShader_Destroy(g_glsl_shader, true);
    g_glsl_shader = NULL;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_texture.gl_texture);
  }
  glViewport(viewport_x, viewport_y, viewport_width, viewport_height);
  glUseProgram(g_program);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

  ShowStates(drawable_height, viewport_x, viewport_y, viewport_width, viewport_height);
  SwapWindow(drawable_width, drawable_height);
}

static void OpenGLRenderer_EndDraw(void) {
#ifdef POCKET_MEASURE
  const unsigned epoch = Qual_TimerEpoch();
  if (epoch && g_context && !OpenGLRenderer_ContextLost())
    GpuTimer_Begin(epoch, Qual_SessionMillis());
#endif
  OpenGLRenderer_SubmitDraw();
#ifdef POCKET_MEASURE
  if (epoch) {
    if (OpenGLRenderer_ContextLost()) GpuTimer_Release(false);
    else GpuTimer_End(false);
  }
#endif
}

static const struct RendererFuncs kOpenGLRendererFuncs = {
  &OpenGLRenderer_Init,
  &OpenGLRenderer_Destroy,
  &OpenGLRenderer_BeginDraw,
  &OpenGLRenderer_EndDraw,
};

void OpenGLRenderer_Create(struct RendererFuncs *funcs, bool use_opengl_es) {
  g_opengl_es = use_opengl_es;
  if (!g_opengl_es) {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
  } else {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
  }
  *funcs = kOpenGLRendererFuncs;
}

