#include "ime_bar.h"
#include "fold_utf8.h"
#include <algorithm>
#include <numeric>

namespace fold {
namespace {
constexpr int Margin = 36, Available = Width - 2 * Margin;
constexpr int Badge = 46, WordOffset = Badge + 12, Gap = 24, Header = 62;
int rowHeight(int scale) { return 24 * scale + 14; }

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
  const auto& candidates = ime.candidates();
  for (size_t i = ime.first(); i < candidates.size() && count_ < int(words_.size()); ++i) {
    words_[count_++] = candidates[i];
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
    int boxY = y + (rowHeight(scale_) - Badge) / 2;
    canvas.rect(x, boxY, Badge, Badge);
    if (i) canvas.rect(x + 2, boxY + 2, Badge - 4, Badge - 4, false);
    auto number = std::to_string(i + 1);
    canvas.text(x + (Badge - Canvas::measure(number, 2)) / 2, boxY + 36, number, 2, i != 0);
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
  std::string guide;
  if (count_) {
    guide = chinese ? "空格选首项" : "Space selects first";
    auto pages = (ime_.candidates().size() + Pinyin::PageSize - 1) / Pinyin::PageSize;
    if (pages > 1) {
      auto page = ime_.first() / Pinyin::PageSize + 1;
      guide += "    ";
      if (page > 1) guide += chinese ? "- 上页   " : "- Prev   ";
      guide += std::to_string(page) + "/" + std::to_string(pages);
      if (page < pages) guide += chinese ? "   = 下页" : "   = Next";
    }
  }
  const int guideX = Width - Margin - Canvas::measure(guide, 2);
  canvas.text(guideX, top_ + 47, guide, 2);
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
