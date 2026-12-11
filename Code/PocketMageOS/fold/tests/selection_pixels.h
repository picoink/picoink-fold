#pragma once
#include <cstring>
#include "fold_display.h"

namespace fold::test {
// The document is 国𬺓W. Select the middle character with the caret at either end.
inline bool reverseSelectionMatches(const Canvas& screen, int scale, bool caretAtStart) {
  Canvas expected;
  const int x = 36, baseline = 138 + 22 * scale;
  const int start = x + 24 * scale;
  const int left = start + (caretAtStart ? 6 * scale : 0);
  const int caret = start + (caretAtStart ? 0 : 24 * scale);
  expected.text(x, baseline, "国", scale);
  expected.rect(left, baseline - 22 * scale, 24 * scale, 26 * scale);
  expected.text(left, baseline, "𬺓", scale, false);
  expected.rect(caret + 2 * scale, baseline - 23 * scale, 2 * scale, 28 * scale);
  expected.text(start + 30 * scale, baseline, "W", scale);
  int offset = (138 - scale) * Stride;
  return std::memcmp(screen.data() + offset, expected.data() + offset, 32 * scale * Stride) == 0;
}
}
