#include "src/gpu_timer.h"
#include "src/qualification.h"
#include "third_party/gl_core/gl_core_3_1.h"
#include <SDL.h>
#include <assert.h>
#include <string.h>

static bool ext, missing, ready, disjoint, lost;
static int bits = 64;
static unsigned names, allocated, active, waits, samples, discarded, deleted, pending;
static bool live[1024];

static void GL_APIENTRY Gen(GLsizei n, GLuint *id) {
  assert(n == 1 && names + 1 < sizeof(live));
  *id = ++names;
  live[*id] = true;
  allocated++;
  assert(allocated <= 6);
}

static void GL_APIENTRY Drop(GLsizei n, const GLuint *id) {
  assert(n == 1 && live[*id]);
  live[*id] = false;
  allocated--;
  deleted++;
}

static GLboolean GL_APIENTRY Is(GLuint id) { return live[id] && !lost; }
static void GL_APIENTRY Begin(GLenum target, GLuint id) {
  assert(target == 0x88bf && live[id] && !active);
  active = id;
}
static void GL_APIENTRY End(GLenum target) {
  assert(target == 0x88bf && active);
  active = 0;
}
static void GL_APIENTRY Query(GLenum target, GLenum pname, GLint *data) {
  assert(target == 0x88bf && pname == 0x8864);
  *data = bits;
}
static void GL_APIENTRY Available(GLuint id, GLenum pname, GLuint *data) {
  assert(pname == GL_QUERY_RESULT_AVAILABLE && live[id] && !lost);
  *data = ready;
}
static void GL_APIENTRY Result(GLuint id, GLenum pname, GLuint64 *data) {
  assert(pname == GL_QUERY_RESULT && live[id] && ready);
  waits++;
  *data = 1234567;
}
static void GL_APIENTRY Integer(GLenum pname, GLint *data) {
  assert(pname == 0x8fbb);
  *data = disjoint;
  disjoint = false;
}
void (GL_APIENTRY *_ptrc_glGetIntegerv)(GLenum, GLint *) = Integer;

SDL_bool SDLCALL SDL_GL_ExtensionSupported(const char *name) {
  assert(!strcmp(name, "GL_EXT_disjoint_timer_query") || !strcmp(name, "GL_ARB_timer_query"));
  return ext ? SDL_TRUE : SDL_FALSE;
}
void *SDLCALL SDL_GL_GetProcAddress(const char *name) {
#define PROC(gl, stub) if (!strcmp(name, "gl" gl) || !strcmp(name, "gl" gl "EXT")) return (void *)stub
  PROC("GenQueries", Gen);
  PROC("DeleteQueries", Drop);
  PROC("IsQuery", Is);
  PROC("BeginQuery", Begin);
  PROC("EndQuery", End);
  PROC("GetQueryiv", Query);
  PROC("GetQueryObjectuiv", Available);
  PROC("GetQueryObjectui64v", missing ? NULL : Result);
#undef PROC
  assert(false);
  return NULL;
}
void Qual_GpuSample(unsigned epoch, uint64_t time_ms, uint64_t ns) {
  assert(epoch == 1 && time_ms >= 1 && ns == 1234567);
  samples++;
}
void Qual_GpuDiscard(unsigned epoch, unsigned count) {
  assert(epoch == 1 || epoch == 2);
  discarded += count;
}
void Qual_GpuPending(unsigned epoch, unsigned count) {
  assert((epoch == 1 || epoch == 2) && count <= 6);
  pending = count;
}

static void Frame(unsigned epoch, unsigned n) {
  for (unsigned i = 0; i < n; ++i) {
    GpuTimer_Begin(epoch, i + 1);
    GpuTimer_End(true);
  }
}

int main(void) {
  assert(!GpuTimer_Init(true, 3, 2));
  assert(!GpuTimer_Init(false, 3, 2));
  missing = true;
  assert(!GpuTimer_Init(false, 3, 3));
  missing = false;
  bits = 0;
  assert(!GpuTimer_Init(false, 3, 3));
  bits = 64;
  assert(GpuTimer_Init(false, 3, 3));
  Frame(0, 64);
  assert(!allocated && !waits);
  Frame(1, 3);
  assert(!allocated && !pending);
  Frame(1, 1);
  assert(allocated == 1 && pending == 1 && !waits);
  Frame(1, 40);
  assert(allocated == 6 && pending == 6 && discarded > 0 && !waits && !samples);
  Frame(1, 128);
  assert(allocated <= 6 && deleted > 0 && !waits);
  ready = true;
  Frame(1, 4);
  assert(samples == 1 && waits == 1);
  lost = true;
  Frame(1, 4);
  assert(samples == 1 && deleted > 1);
  lost = false;
  unsigned deletion_before_loss = deleted;
  GpuTimer_Release(false);
  assert(deleted == deletion_before_loss && !pending);
  memset(live, 0, sizeof(live));
  allocated = 0;

  ext = true;
  assert(GpuTimer_Init(true, 3, 0));
  Frame(1, 4);
  disjoint = true;
  Frame(1, 4);
  assert(samples == 1 && waits == 1 && allocated == 1 && pending == 1);
  Frame(1, 4);
  assert(samples == 2 && waits == 2);
  Frame(2, 3);
  assert(allocated == 0 && samples == 2 && !pending);
  GpuTimer_Begin(2, 4);
  GpuTimer_End(false);
  assert(!allocated && !active && samples == 2 && !pending);
  GpuTimer_Release(true);
  for (int i = 0; i < 10; ++i) {
    assert(GpuTimer_Init(true, 3, 0));
    Frame(2, 4);
    assert(pending == 1 && samples == 2);
    GpuTimer_Release(true);
    assert(!pending && !allocated);
  }
  return 0;
}
