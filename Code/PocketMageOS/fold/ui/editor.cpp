#include "editor.h"

#include <algorithm>

#include "pm_fold.h"
namespace fold {
static constexpr int Margin = 56, Top = 154, Bottom = Height - 100;
void Editor::open(std::string text) {
  text_ = std::move(text);
  cursor_ = top_ = 0;
  trailingEdge_ = false;
  modified = false;
}
Editor::Line Editor::scan(size_t index, size_t start) const {
  int width = 0;
  for (size_t i = start; i < text_.size(); ++i) {
    if (text_[i] == '\n')
      return {index, start, i, i + 1};
    width += Canvas::advance(text_[i], scale);
    if (width > Width - 2 * Margin)
      return {index, start, i, i};
  }
  return {index, start, text_.size(), std::string::npos};
}
Editor::Line Editor::row(size_t index) const {
  auto line = scan(0, 0);
  while (line.index < index && line.next != std::string::npos)
    line = scan(line.index + 1, line.next);
  return line;
}
Editor::Line Editor::current() const {
  auto line = scan(0, 0);
  while (line.next <= cursor_ && !(trailingEdge_ && cursor_ == line.end))
    line = scan(line.index + 1, line.next);
  return line;
}
bool Editor::key(int key) {
  if (key == PM_LEFT) {
    trailingEdge_ = false;
    if (cursor_)
      --cursor_;
    return true;
  }
  if (key == PM_RIGHT) {
    trailingEdge_ = false;
    if (cursor_ < text_.size())
      ++cursor_;
    return true;
  }
  if (key == PM_UP || key == PM_DOWN || key == PM_PAGE_UP || key == PM_PAGE_DOWN ||
      key == PM_HOME || key == PM_END) {
    auto here = current();
    trailingEdge_ = key == PM_END;
    if (key == PM_HOME)
      cursor_ = here.start;
    else if (key == PM_END)
      cursor_ = here.end;
    else {
      int step = key == PM_PAGE_UP || key == PM_PAGE_DOWN ? (Bottom - Top) / (40 * scale) : 1;
      int target =
          std::max(0, int(here.index) + (key == PM_DOWN || key == PM_PAGE_DOWN ? step : -step));
      const auto line = row(target);
      cursor_ = std::min(line.end, line.start + cursor_ - here.start);
      trailingEdge_ = cursor_ == line.end && line.end == line.next;
    }
    return true;
  }
  if (key == PM_BACKSPACE && cursor_)
    text_.erase(--cursor_, 1);
  else if (key == PM_DELETE && cursor_ < text_.size())
    text_.erase(cursor_, 1);
  else if ((key >= 32 && key <= 126) || key == PM_ENTER || key == PM_TAB) {
    if (text_.size() >= 1024 * 1024)
      return false;
    text_.insert(cursor_++, 1, key == PM_ENTER ? '\n' : key == PM_TAB ? ' ' : char(key));
  } else
    return false;
  trailingEdge_ = false;
  modified = true;
  return true;
}
void Editor::paint(Canvas& canvas) {
  auto selected = current().index;
  int pitch = 40 * scale;
  size_t count = (Bottom - Top) / pitch;
  if (selected < top_)
    top_ = selected;
  if (selected >= top_ + count)
    top_ = selected - count + 1;
  auto line = row(top_);
  for (size_t i = top_; i < top_ + count; ++i) {
    std::string_view text(text_.data() + line.start, line.end - line.start);
    int y = Top + 22 * scale + int(i - top_) * pitch;
    canvas.text(Margin, y, text, scale);
    if (selected == i) {
      auto prefix = text.substr(0, cursor_ - line.start);
      canvas.rect(Margin + Canvas::measure(prefix, scale), y - 23 * scale, 2 * scale, 28 * scale);
    }
    if (line.next == std::string::npos)
      break;
    line = scan(line.index + 1, line.next);
  }
}
}
