#include "qualification.h"
#ifdef POCKET_MEASURE
#include "gpu_timer.h"
#include "third_party/gl_core/gl_core_3_1.h"
#include <SDL.h>

enum { kElapsed = 0x88bf, kDisjoint = 0x8fbb, kCounterBits = 0x8864 };
enum { kSlots = 6, kSampleEvery = 4, kMaxAge = 120 };

typedef struct {
  GLuint id;
  unsigned frame;
  uint64_t time_ms;
} TimerSlot;

static struct {
  void (GL_APIENTRY *gen)(GLsizei, GLuint *);
  void (GL_APIENTRY *drop)(GLsizei, const GLuint *);
  GLboolean (GL_APIENTRY *is)(GLuint);
  void (GL_APIENTRY *begin)(GLenum, GLuint);
  void (GL_APIENTRY *end)(GLenum);
  void (GL_APIENTRY *query)(GLenum, GLenum, GLint *);
  void (GL_APIENTRY *available)(GLuint, GLenum, GLuint *);
  void (GL_APIENTRY *result)(GLuint, GLenum, GLuint64 *);
  TimerSlot slots[kSlots];
  unsigned next, count, frame, epoch;
  bool enabled, disjoint, active;
} timer;

static void ForgetPending(bool current) {
  for (unsigned i = 0; i < kSlots; ++i) {
    TimerSlot *s = &timer.slots[i];
    if (current && s->id) timer.drop(1, &s->id);
    *s = (TimerSlot){0};
  }
  if (timer.count) Qual_GpuPending(timer.epoch, 0);
  timer.next = timer.count = 0;
}

void GpuTimer_Release(bool current) {
  ForgetPending(current);
  timer.enabled = timer.active = false;
  timer.frame = timer.epoch = 0;
}

bool GpuTimer_Init(bool gles, int major, int minor) {
  timer.disjoint = gles;
  if (gles ? !SDL_GL_ExtensionSupported("GL_EXT_disjoint_timer_query")
           : !(major > 3 || (major == 3 && minor >= 3) ||
               SDL_GL_ExtensionSupported("GL_ARB_timer_query")))
    return false;
#define LOAD(field, name) timer.field = SDL_GL_GetProcAddress(gles ? name "EXT" : name)
  LOAD(gen, "glGenQueries");
  LOAD(drop, "glDeleteQueries");
  LOAD(is, "glIsQuery");
  LOAD(begin, "glBeginQuery");
  LOAD(end, "glEndQuery");
  LOAD(query, "glGetQueryiv");
  LOAD(available, "glGetQueryObjectuiv");
  LOAD(result, "glGetQueryObjectui64v");
#undef LOAD
  if (!timer.gen || !timer.drop || !timer.is || !timer.begin || !timer.end ||
      !timer.query || !timer.available || !timer.result || (gles && !glGetIntegerv))
    return false;
  GLint bits = 0;
  timer.query(kElapsed, kCounterBits, &bits);
  return timer.enabled = bits >= 32;
}

static bool Disjoint(void) {
  GLint disjoint = 0;
  if (timer.disjoint) glGetIntegerv(kDisjoint, &disjoint);
  return disjoint != 0;
}

void GpuTimer_Begin(unsigned epoch, uint64_t time_ms) {
  if (!timer.enabled || !epoch) return;
  if (timer.epoch != epoch) {
    ForgetPending(true);
    timer.epoch = epoch;
    timer.frame = 0;
  }
  if (++timer.frame % kSampleEvery) return;

  if (Disjoint()) {
    Qual_GpuDiscard(epoch, timer.count);
    ForgetPending(true);
  }

  if (timer.count) {
    TimerSlot *old = &timer.slots[timer.next];
    GLuint ready = 0;
    const bool exists = timer.is(old->id);
    if (exists) timer.available(old->id, GL_QUERY_RESULT_AVAILABLE, &ready);
    if (ready) {
      GLuint64 ns = UINT64_MAX;
      timer.result(old->id, GL_QUERY_RESULT, &ns);
      if (Disjoint()) {
        Qual_GpuDiscard(epoch, timer.count);
        ForgetPending(true);
      } else if (ns != UINT64_MAX) {
        Qual_GpuSample(epoch, old->time_ms, ns);
      } else {
        Qual_GpuDiscard(epoch, 1);
      }
    } else if (!exists || timer.frame - old->frame >= kMaxAge) {
      timer.drop(1, &old->id);
      old->id = 0;
      Qual_GpuDiscard(epoch, 1);
    }
    if (timer.count && (ready || !old->id)) {
      timer.next = (timer.next + 1) % kSlots;
      --timer.count;
      Qual_GpuPending(epoch, timer.count);
    }
  }
  if (timer.count == kSlots) {
    Qual_GpuDiscard(epoch, 1);
    return;
  }
  TimerSlot *s = &timer.slots[(timer.next + timer.count) % kSlots];
  if (!s->id) timer.gen(1, &s->id);
  if (!s->id) {
    Qual_GpuDiscard(epoch, 1);
    return;
  }
  s->time_ms = time_ms;
  s->frame = timer.frame;
  timer.begin(kElapsed, s->id);
  timer.active = true;
}

void GpuTimer_End(bool submitted) {
  if (!timer.active) return;
  timer.end(kElapsed);
  timer.active = false;
  if (submitted) {
    ++timer.count;
    Qual_GpuPending(timer.epoch, timer.count);
  } else {
    TimerSlot *s = &timer.slots[(timer.next + timer.count) % kSlots];
    timer.drop(1, &s->id);
    s->id = 0;
    Qual_GpuDiscard(timer.epoch, 1);
  }
}
#endif
