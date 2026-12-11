#pragma once
#include <cstring>
#include "fold_display.h"

namespace fold::test {
// Compare an entire writing row, including untouched glyphs and the white on both sides.
inline bool caretRowMatches(const Canvas& screen, int scale, std::string_view before,
                            std::string_view after, int row = 0) {
  Canvas expected;
  int top = 138 + row * 32 * scale;
  int baseline = top + 22 * scale;
  int edge = 36 + Canvas::measure(before, scale);
  expected.text(36, baseline, before, scale);
  expected.rect(edge + 2 * scale, top - scale, 2 * scale, 28 * scale);
  expected.text(edge + 6 * scale, baseline, after, scale);
  int offset = (top - scale) * Stride;
  return std::memcmp(screen.data() + offset, expected.data() + offset, 32 * scale * Stride) == 0;
}
}
