#ifndef HD2D_DRAW_RANGES_H_
#define HD2D_DRAW_RANGES_H_

#include "third_party/gl_core/gl_core_3_1.h"

namespace hd2d {

// Zero counts are legal, but some drivers misrender batches containing them.
// Keep the remaining draws in one batch and in their original order.
template <GLsizei Ranges>
void DrawNonemptyRanges(GLenum mode, const GLint *first, const GLsizei *count) {
  GLint kept_first[Ranges];
  GLsizei kept_count[Ranges];
  GLsizei kept = 0;
  for (GLsizei i = 0; i < Ranges; ++i) {
    if (count[i] == 0) continue;
    kept_first[kept] = first[i];
    kept_count[kept] = count[i];
    ++kept;
  }
  if (kept) glMultiDrawArrays(mode, kept_first, kept_count, kept);
}

}  // namespace hd2d

#endif
