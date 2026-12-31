#include <array>
#include <cstdio>
#include <cstdlib>

#include "hd2d/draw_ranges.h"

namespace {

unsigned calls;
GLenum mode;
GLsizei size;
std::array<GLint, 5> first;
std::array<GLsizei, 5> count;

void Require(bool ok, const char *message) {
  if (!ok) {
    std::fprintf(stderr, "FAIL: %s\n", message);
    std::exit(1);
  }
}

void CODEGEN_FUNCPTR Record(GLenum draw_mode, const GLint *draw_first, const GLsizei *draw_count, GLsizei draw_size) {
  Require(draw_size > 0 && draw_size <= static_cast<GLsizei>(first.size()), "nonempty batch within capacity");
  ++calls;
  mode = draw_mode;
  size = draw_size;
  for (GLsizei i = 0; i < size; ++i) {
    first[i] = draw_first[i];
    count[i] = draw_count[i];
  }
}

}  // namespace

decltype(glMultiDrawArrays) glMultiDrawArrays = Record;

int main() {
  const GLint mixed_first[] = {7, 42, 9, 6, 18};
  const GLsizei mixed_count[] = {0, 6, 0, 3, 0};
  hd2d::DrawNonemptyRanges<5>(GL_TRIANGLES, mixed_first, mixed_count);
  Require(calls == 1 && mode == GL_TRIANGLES && size == 2, "batch contains only the live draws");
  Require(first[0] == 42 && count[0] == 6 && first[1] == 6 && count[1] == 3, "range values and order survive compaction");

  const GLint empty_first[] = {5, 12};
  const GLsizei empty_count[] = {0, 0};
  hd2d::DrawNonemptyRanges<2>(GL_TRIANGLES, empty_first, empty_count);
  Require(calls == 1, "all-empty batch does not call OpenGL");

  const GLint full_first[] = {16, 16, 3};
  const GLsizei full_count[] = {2, 4, 6};
  hd2d::DrawNonemptyRanges<3>(GL_LINES, full_first, full_count);
  Require(calls == 2 && mode == GL_LINES && size == 3, "fully populated batch and primitive survive");
  for (int i = 0; i < 3; ++i)
    Require(first[i] == full_first[i] && count[i] == full_count[i], "fully populated pairs are unchanged");

  std::puts("PASS multi-draw range filtering");
}
