#include "editor.h"

#include <algorithm>

#include "fold_utf8.h"
#include "pm_fold.h"
namespace fold {
static constexpr int Margin = 56, Top = 154, Bottom = Height - 144;
void Editor::open(std::string text) {
  bom_ = text.compare(0, 3, "\xef\xbb\xbf") == 0;
  if (bom_)
    text.erase(0, 3);
  auto newline = text.find('\n');
  crlf_ = newline != text.npos && newline && text[newline - 1] == '\r';
  text_ = std::move(text);
  cursor_ = top_ = topStart_ = 0;
  layoutDirty_ = true;
  trailingEdge_ = false;
  modified = false;
}
size_t Editor::nextCharacter(size_t pos) const {
  return text_.compare(pos, 2, "\r\n") == 0 ? pos + 2 : utf8::next(text_, pos);
}
size_t Editor::previousCharacter(size_t pos) const {
  return pos >= 2 && text_.compare(pos - 2, 2, "\r\n") == 0 ? pos - 2 : utf8::prev(text_, pos);
}
std::string Editor::fileContent() const {
  return bom_ ? "\xef\xbb\xbf" + text_ : text_;
}
void Editor::editingAt(size_t pos) {
  // A change at the first visible character may reflow the preceding soft line.
  if (pos <= topStart_)
    topStart_ = std::string::npos;
  layoutDirty_ = true;
}
bool Editor::insert(std::string_view text) {
  if (text.empty() || !utf8::valid(text) ||
      text.size() > 1024 * 1024 - text_.size() - (bom_ ? 3 : 0))
    return false;
  editingAt(cursor_);
  text_.insert(cursor_, text);
  cursor_ += text.size();
  modified = true;
  trailingEdge_ = false;
  return true;
}
Editor::Line Editor::scan(size_t index, size_t start) const {
  int width = 0;
  for (size_t i = start; i < text_.size();) {
    if (text_[i] == '\n' || text_[i] == '\r')
      return {index, start, i, nextCharacter(i)};
    size_t position = i;
    uint32_t cp;
    utf8::take(text_, i, cp);
    width += Canvas::advance(cp, scale);
    if (width > Width - 2 * Margin)
      return {index, start, position, position};
  }
  return {index, start, text_.size(), std::string::npos};
}
Editor::Line Editor::row(size_t index) const {
  auto line = paintedScale_ == scale && topStart_ != std::string::npos && index >= top_
                  ? scan(top_, topStart_)
                  : scan(0, 0);
  while (line.index < index && line.next != std::string::npos)
    line = scan(line.index + 1, line.next);
  return line;
}
Editor::Line Editor::current() const {
  bool afterTop = cursor_ > topStart_ || (cursor_ == topStart_ && !trailingEdge_);
  auto line = paintedScale_ == scale && afterTop ? scan(top_, topStart_) : scan(0, 0);
  while (line.next <= cursor_ && !(trailingEdge_ && cursor_ == line.end))
    line = scan(line.index + 1, line.next);
  return line;
}
bool Editor::key(int key) {
  layoutDirty_ = true;
  if (key == PM_LEFT) {
    trailingEdge_ = false;
    if (cursor_)
      cursor_ = previousCharacter(cursor_);
    return true;
  }
  if (key == PM_RIGHT) {
    trailingEdge_ = false;
    if (cursor_ < text_.size())
      cursor_ = nextCharacter(cursor_);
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
      int targetX =
          Canvas::measure(std::string_view(text_).substr(here.start, cursor_ - here.start), scale);
      cursor_ = line.start;
      int x = 0;
      while (cursor_ < line.end) {
        size_t end = cursor_;
        uint32_t cp;
        utf8::take(text_, end, cp);
        x += Canvas::advance(cp, scale);
        if (x > targetX)
          break;
        cursor_ = end;
      }
      trailingEdge_ = cursor_ == line.end && line.end == line.next;
    }
    return true;
  }
  if (key == PM_BACKSPACE && cursor_) {
    size_t start = previousCharacter(cursor_);
    editingAt(start);
    text_.erase(start, cursor_ - start);
    cursor_ = start;
  } else if (key == PM_DELETE && cursor_ < text_.size()) {
    editingAt(cursor_);
    text_.erase(cursor_, nextCharacter(cursor_) - cursor_);
  } else if ((key >= 32 && key <= 126) || key == PM_ENTER || key == PM_TAB) {
    if (key == PM_ENTER)
      return insert(crlf_ ? "\r\n" : "\n");
    char c = key == PM_TAB ? ' ' : char(key);
    return insert(std::string_view(&c, 1));
  } else
    return false;
  trailingEdge_ = false;
  modified = true;
  return true;
}
void Editor::paint(Canvas& canvas, ScreenRows* damage) {
  if (damage && !layoutDirty_ && paintedScale_ == scale)
    return;
  const int pitch = 40 * scale;
  const size_t count = (Bottom - Top) / pitch;
  const size_t selected = current().index;
  size_t top = top_;
  if (selected < top)
    top = selected;
  if (selected >= top + count)
    top = selected - count + 1;
  auto line = row(top);
  top_ = line.index;
  topStart_ = line.start;
  if (damage && paintedScale_ != scale) {
    canvas.rect(0, Top - 2, Width, Bottom - (Top - 2), false);
    std::fill(damage->begin() + Top - 2, damage->begin() + Bottom, true);
    visible_.clear();
  }
  visible_.resize(count);
  bool hasLine = true;
  for (size_t i = 0; i < count; ++i) {
    std::string_view text;
    size_t caret = std::string::npos;
    if (hasLine) {
      text = std::string_view(text_).substr(line.start, line.end - line.start);
      if (line.index == selected)
        caret = cursor_ - line.start;
    }
    auto& previous = visible_[i];
    if (!damage || text != previous.text || caret != previous.caret) {
      int baseline = Top + 22 * scale + int(i) * pitch;
      int y = baseline - 23 * scale;
      if (damage) {
        canvas.rect(0, y, Width, pitch, false);
        std::fill_n(damage->begin() + y, pitch, true);
      }
      canvas.text(Margin, baseline, text, scale);
      if (caret != std::string::npos)
        canvas.rect(Margin + Canvas::measure(text.substr(0, caret), scale), y, 2 * scale,
                    28 * scale);
      previous.text = text;
      previous.caret = caret;
    }
    if (hasLine && line.next != std::string::npos)
      line = scan(line.index + 1, line.next);
    else
      hasLine = false;
  }
  paintedScale_ = scale;
  layoutDirty_ = false;
}
}
