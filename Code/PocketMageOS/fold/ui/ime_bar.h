#pragma once
#include <array>
#include "fold_display.h"
#include "pinyin.h"

namespace fold {
// The same geometry reserves writing space and paints the system candidate bar.
class ImeBar {
 public:
  static constexpr int StatusTop = Height - 74;
  static constexpr int IdleTop = Height - 136;
  ImeBar(const Pinyin& ime, int writingScale);
  int top() const { return top_; }
  void paint(Canvas& canvas, bool chinese) const;

 private:
  const Pinyin& ime_;
  std::array<std::string_view, Pinyin::PageSize> words_{};
  std::array<int, Pinyin::PageSize> widths_{};
  int count_ = 0, split_ = 0, scale_, top_ = IdleTop;
  void paintRow(Canvas& canvas, int first, int end, int y) const;
};
}
