#include "ime_bar.h"
#include "fold_utf8.h"
#include "pm_fold.h"
#include <algorithm>
#include <numeric>

namespace fold {
namespace {
constexpr int Margin = 36, Available = Width - 2 * Margin;
constexpr int NumberSize = 36, WordOffset = NumberSize + 10, Gap = 24, Header = 62;
int rowHeight(int scale) { return 24 * scale + 14; }

void paintNumber(Canvas& canvas, int x, int y, int index) {
  if (index == 0) {
    // Mirror scanlines around the half-pixel centre of the default choice's disc.
    for (int row = 0; row < NumberSize / 2; ++row) {
      int dy = NumberSize - 1 - 2 * row;
      int dx = NumberSize - 1;
      while (dx * dx + dy * dy > NumberSize * NumberSize) dx -= 2;
      int left = x + (NumberSize - 1 - dx) / 2;
      canvas.rect(left, y + row, dx + 1, 1);
      canvas.rect(left, y + NumberSize - 1 - row, dx + 1, 1);
    }
  }
  const char digit = static_cast<char>('1' + index);
  int left = x + (NumberSize - Canvas::advance(digit, PM_FONT_UI32)) / 2;
  canvas.text(left, y + (NumberSize - 32) / 2 + 28, {&digit, 1}, PM_FONT_UI32, index != 0);
}

// Keep both ends of a long candidate: competing sentences often differ at the end.
std::string shortenWord(std::string_view word, int pixels, int scale) {
  const int room = pixels - Canvas::measure("...", scale);
  size_t left = 0, right = word.size();
  int used = 0;
  while (left < right) {
    size_t next = utf8::next(word, left);
    int advance = Canvas::measure(word.substr(left, next - left), scale);
    if (used + advance > room * 2 / 3) break;
    used += advance;
    left = next;
  }
  while (right > left) {
    size_t prev = utf8::prev(word, right);
    int advance = Canvas::measure(word.substr(prev, right - prev), scale);
    if (used + advance > room) break;
    used += advance;
    right = prev;
  }
  return std::string(word.substr(0, left)) + "..." + std::string(word.substr(right));
}
}
ImeBar::ImeBar(const Pinyin& ime, int writingScale)
    : ime_(ime), scale_(std::clamp(writingScale, 2, 3)) {
  if (ime.spelling().empty()) return;
  auto total = ime.candidateCount();
  for (size_t i = ime.first(); i < total && count_ < int(words_.size()); ++i) {
    words_[count_++] = ime.candidate(i);
  }
  // Prefer the writing size. For a dense page, 48 px often keeps every
  // candidate legible in full, even when seven-character words fill both rows.
  for (;; --scale_) {
    for (int i = 0; i < count_; ++i) widths_[i] = Canvas::measure(words_[i], scale_);
    auto required = [&](int first, int end) {
      return std::accumulate(widths_.begin() + first, widths_.begin() + end, 0) +
             (WordOffset + Gap) * (end - first) - Gap;
    };
    split_ = count_;
    int best = required(0, count_);
    if (best > Available) {
      for (int cut = 1; cut < count_; ++cut) {
        int widest = std::max(required(0, cut), required(cut, count_));
        if (widest < best) { best = widest; split_ = cut; }
      }
    }
    if (best <= Available || scale_ == 2) break;
  }
  top_ = StatusTop - Header - (split_ < count_ ? 2 : 1) * rowHeight(scale_) - 12;
}
void ImeBar::paintRow(Canvas& canvas, int first, int end, int y) const {
  const int n = end - first;
  if (!n) return;
  // Share space left by short words before shortening any of the longer ones.
  auto sorted = widths_;
  std::sort(sorted.begin() + first, sorted.begin() + end);
  int budget = Available - n * WordOffset - (n - 1) * Gap;
  int cap = 0;
  for (int i = first; i < end; ++i) {
    cap = budget / (end - i);
    if (sorted[i] >= cap) { budget = 0; break; }
    budget -= sorted[i];
  }
  int padding = budget / n;
  int x = Margin, baseline = y + 21 * scale_ + 4;
  for (int i = first; i < end; ++i) {
    int width = std::min(cap, widths_[i]);
    paintNumber(canvas, x, y + 4 + (24 * scale_ - NumberSize) / 2, i);
    if (width == widths_[i])
      canvas.text(x + WordOffset, baseline, words_[i], scale_);
    else
      canvas.text(x + WordOffset, baseline, shortenWord(words_[i], width, scale_), scale_);
    x += WordOffset + width + Gap + padding;
  }
}
void ImeBar::paint(Canvas& canvas, bool chinese) const {
  canvas.rect(0, top_, Width, StatusTop - top_, false);
  canvas.rect(Margin, top_, Available, 2);
  int guideX = Width - Margin;
  if (count_) {
    auto pages = (ime_.candidateCount() + Pinyin::PageSize - 1) / Pinyin::PageSize;
    if (pages > 1) {
      auto page = ime_.first() / Pinyin::PageSize + 1;
      std::string navigation;
      if (page > 1) navigation = chinese ? "- 上页   " : "- Prev   ";
      navigation += std::to_string(page) + "/" + std::to_string(pages);
      if (page < pages) navigation += chinese ? "   = 下页" : "   = Next";
      // Match the native toolbar font. Frequent page-count changes then
      // avoid evicting writing glyphs from the 48/72 px atlas.
      guideX -= Canvas::measure(navigation, PM_FONT_UI32);
      canvas.text(guideX, top_ + 41, navigation, PM_FONT_UI32);
      guideX -= Gap;
    }
    std::string_view hint = chinese ? "空格选首项" : "Space selects first";
    guideX -= Canvas::measure(hint, 2);
    canvas.text(guideX, top_ + 47, hint, 2);
  }
  std::string_view spelling = ime_.spelling(); // ASCII, including typed syllable boundaries.
  const int room = guideX - Margin - Gap;
  if (Canvas::measure(spelling, 2) > room) {
    int left = Canvas::measure(spelling, 2);
    const int limit = room - Canvas::measure("...", 2);
    while (left > limit && !spelling.empty()) {
      left -= Canvas::advance(spelling.front(), 2);
      spelling.remove_prefix(1);
    }
    canvas.text(Margin, top_ + 47, "..." + std::string(spelling), 2);
  } else {
    canvas.text(Margin, top_ + 47, spelling, 2);
  }
  if (!count_) {
    canvas.text(Margin, top_ + Header + 48,
                chinese ? "暂无候选   退格修改，回车输入拼音" : "No candidates   Backspace to edit, Enter to insert spelling", 2);
    return;
  }
  paintRow(canvas, 0, split_, top_ + Header);
  paintRow(canvas, split_, count_, top_ + Header + rowHeight(scale_));
}
}
