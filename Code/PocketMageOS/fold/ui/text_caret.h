#pragma once
#include "fold_display.h"
#include "fold_utf8.h"

namespace fold {
constexpr int caretGap(int scale) { return 2 * scale; }
constexpr int caretSpan(int scale) { return 2 * caretGap(scale) + 2 * scale; }

// Keep the gap in the rendered row. The stored text and its wrap positions stay stable.
inline void paintCaretText(Canvas& canvas, int x, int baseline, std::string_view text,
                           size_t caret, int scale, int width) {
  const int room = width - caretSpan(scale);
  size_t first = caret, last = caret;
  int before = 0;
  while (first) {
    size_t prev = utf8::prev(text, first);
    int advance = Canvas::measure(text.substr(prev, first - prev), scale);
    if (before + advance > room) break;
    before += advance;
    first = prev;
  }
  int used = before;
  while (last < text.size()) {
    size_t next = last;
    uint32_t cp;
    utf8::take(text, next, cp);
    int advance = Canvas::advance(cp, scale);
    if (used + advance > room) break;
    used += advance;
    last = next;
  }
  canvas.text(x, baseline, text.substr(first, caret - first), scale);
  int edge = x + before;
  canvas.rect(edge + caretGap(scale), baseline - 23 * scale, 2 * scale, 28 * scale);
  canvas.text(edge + caretSpan(scale), baseline, text.substr(caret, last - caret), scale);
}
}
