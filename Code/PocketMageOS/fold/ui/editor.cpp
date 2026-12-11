#include "editor.h"
#include "text_caret.h"

#include <algorithm>
#include <cstdlib>

#include "fold_utf8.h"
#include "fold_keyboard.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif
#include "pm_fold.h"
namespace fold {
static constexpr int Margin = 36, Top = 138, Bottom = Height - 138, LinePitch = 32;
namespace {
// Keep room for the renderer, UART, FAT and IME when constructing larger edits.
bool editMemory(size_t bytes, size_t largest) {
#ifdef ESP_PLATFORM
  if (bytes >= 2048) {
    constexpr unsigned ram = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    return heap_caps_get_free_size(ram) > bytes + 256 * 1024 &&
           heap_caps_get_largest_free_block(ram) > largest + 128 &&
           heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL) > 40 * 1024;
  }
#endif
  return true;
}
struct Mark {
  char kind = 0;
  size_t length = 0;
  bool heading() const { return kind == 'H' || kind == 'h'; }
};
Mark marker(std::string_view s) {
  if (s.substr(0, 6) == "- [ ] ")
    return {'t', 6};
  if (s.substr(0, 6) == "- [x] " || s.substr(0, 6) == "- [X] ")
    return {'x', 6};
  if (s.substr(0, 2) == "> ")
    return {'q', 2};
  if (s.substr(0, 2) == "- " || s.substr(0, 2) == "* " || s.substr(0, 2) == "+ ")
    return {'b', 2};
  size_t n = 0;
  while (n < s.size() && s[n] == '#')
    ++n;
  if (n && n <= 6 && n < s.size() && s[n] == ' ')
    return {n == 1 ? 'H' : 'h', n + 1};
  n = 0;
  while (n < s.size() && s[n] >= '0' && s[n] <= '9' && n < 9)
    ++n;
  if (n && s.substr(n, 2) == ". ")
    return {'n', n + 2};
  return {};
}
}
size_t Editor::lineStart(size_t pos) const {
  if (!pos)
    return 0;
  return text_.find_last_of("\r\n", pos - 1) + 1;
}
size_t Editor::lineEnd(size_t pos) const {
  return std::min(text_.size(), text_.find_first_of("\r\n", pos));
}
bool Editor::literal(size_t pos) const {
  while (fenceScan_ <= pos && fenceScan_ < text_.size()) {
    auto start = fenceScan_, end = lineEnd(start);
    std::string_view line(text_.data() + start, end - start);
    size_t i = 0;
    while (i < line.size() && i < 3 && line[i] == ' ')
      ++i;
    line.remove_prefix(i);
    if (line.size() >= 3 && (line[0] == '~' || line[0] == 96)) {
      size_t len = line.find_first_not_of(line[0]);
      len = std::min(len, line.size());
      if (len >= 3) {
        if (fences_.empty() || fences_.back().second.empty())
          fences_.emplace_back(start, std::string(line.substr(0, len)));
        else if (line[0] == fences_.back().second[0] && len >= fences_.back().second.size() &&
                 line.find_first_not_of(" \t", len) == line.npos)
          fences_.emplace_back(start, std::string());
      }
    }
    fenceScan_ = end < text_.size() ? nextCharacter(end) : std::string::npos;
  }
  auto it = std::upper_bound(fences_.begin(), fences_.end(), pos,
                             [](size_t n, const auto& f) { return n < f.first; });
  return it != fences_.begin() && !(--it)->second.empty();
}
void Editor::jump(size_t pos) {
  clearSelection();
  cursor_ = std::min(pos, text_.size());
  while (cursor_ < text_.size() && (static_cast<unsigned char>(text_[cursor_]) & 0xc0) == 0x80)
    --cursor_;
  if (cursor_ && cursor_ < text_.size() && text_[cursor_] == '\n' && text_[cursor_ - 1] == '\r')
    --cursor_;
  layoutDirty_ = true;
  trailingEdge_ = false;
}
bool Editor::find(std::string_view query) {
  if (query.empty())
    return false;
  size_t pos = text_.find(query, cursor_ < text_.size() ? nextCharacter(cursor_) : 0);
  if (pos == text_.npos)
    pos = text_.find(query);
  if (pos == text_.npos)
    return false;
  jump(pos);
  return true;
}
std::vector<uint32_t> Editor::outline() const {
  std::vector<uint32_t> rows;
  for (size_t pos = 0; pos < text_.size();) {
    size_t end = lineEnd(pos);
    std::string_view line(text_.data() + pos, end - pos);
    Mark m = marker(line);
    if (m.heading() && !literal(pos))
      rows.push_back(static_cast<uint32_t>(pos));
    if (end == text_.size())
      break;
    pos = nextCharacter(end);
  }
  return rows;
}
std::string_view Editor::headingTitle(size_t pos, unsigned& level) const {
  auto line = std::string_view(text_).substr(pos, lineEnd(pos) - pos);
  size_t prefix = marker(line).length;
  level = static_cast<unsigned>(prefix - 1);
  return line.substr(prefix);
}
void Editor::open(std::string text) {
  clearSelection();
  error_ = nullptr;
  undo_.clear();
  redo_.clear();
  undoBytes_ = 0;
  fences_.clear();
  fenceScan_ = 0;
  bom_ = text.compare(0, 3, "\xef\xbb\xbf") == 0;
  if (bom_)
    text.erase(0, 3);
  auto newline = text.find('\n');
  crlf_ = newline != text.npos && newline && text[newline - 1] == '\r';
  text_ = std::move(text);
  cursor_ = top_ = topStart_ = 0;
  topBeforeCandidates_ = std::string::npos;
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
  if (markdown) {
    size_t start = lineStart(pos);
    fenceScan_ = std::min(fenceScan_, start);
    auto first = std::lower_bound(fences_.begin(), fences_.end(), start,
                                  [](const auto& f, size_t n) { return f.first < n; });
    fences_.erase(first, fences_.end());
  }
  // A change at the first visible character may reflow the preceding soft line.
  if (pos <= topStart_)
    topStart_ = std::string::npos;
  layoutDirty_ = true;
}
size_t Editor::selectionSize() const {
  return anchor_ == std::string::npos ? 0 : std::max(cursor_, anchor_) - selectionStart();
}
void Editor::clearSelection() {
  mark_ = false;
  anchor_ = std::string::npos;
  layoutDirty_ = true;
}
bool Editor::fail(const char* reason) {
  error_ = reason;
  return false;
}
bool Editor::insert(std::string_view text) {
  error_ = nullptr;
  if (text.empty() || !utf8::valid(text)) return false;
  auto pos = selectionStart();
  return replace(pos, selectionSize(), text, pos + text.size());
}
bool Editor::replace(size_t pos, size_t count, std::string_view value, size_t after) {
  const size_t finalSize = text_.size() - count + value.size();
  if (finalSize + (bom_ ? 3 : 0) > 1024 * 1024)
    return fail("Document is full");
  const size_t bytes = count + value.size();
  if (bytes > UndoLimit) return fail("Select a smaller range");
  const auto growth = finalSize > text_.capacity() ? std::max(finalSize, text_.capacity() * 2) : 0;
  if (!editMemory(bytes + growth, std::max({growth, count, value.size()})))
    return fail("Insufficient editing memory");
  // Prepare the history node and any document growth before publishing the edit.
  std::list<Edit> prepared;
  prepared.push_back({pos, cursor_, after, text_.substr(pos, count), std::string(value)});
  if (growth) text_.reserve(finalSize);
  editingAt(pos);
  text_.replace(pos, count, prepared.back().added);
  redo_.clear();
  while (!undo_.empty() && (undo_.size() >= 128 || undoBytes_ + bytes > UndoLimit)) {
    undoBytes_ -= undo_.front().added.size() + undo_.front().removed.size();
    undo_.pop_front();
  }
  undo_.splice(undo_.end(), prepared);
  undoBytes_ += bytes;
  clearSelection();
  cursor_ = after;
  modified = true;
  trailingEdge_ = false;
  return true;
}
void Editor::history(bool redo) {
  auto& from = redo ? redo_ : undo_;
  if (from.empty())
    return;
  const Edit& entry = from.back();
  editingAt(entry.pos);
  const size_t bytes = entry.added.size() + entry.removed.size();
  if (redo) {
    text_.replace(entry.pos, entry.removed.size(), entry.added);
    undoBytes_ += bytes;
  } else {
    text_.replace(entry.pos, entry.added.size(), entry.removed);
    undoBytes_ -= bytes;
  }
  jump(redo ? entry.after : entry.before);
  auto& to = redo ? undo_ : redo_;
  to.splice(to.end(), from, std::prev(from.end()));
  modified = true;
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
bool Editor::move(int key) {
  if (key == PM_DOC_HOME || key == PM_DOC_END) {
    cursor_ = key == PM_DOC_HOME ? 0 : text_.size();
    trailingEdge_ = false;
    return true;
  }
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
      int step =
          key == PM_PAGE_UP || key == PM_PAGE_DOWN ? (Bottom - Top) / (LinePitch * scale) : 1;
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
  return false;
}
bool Editor::key(int key) {
  layoutDirty_ = true;
  error_ = nullptr;
  const size_t count = selectionSize(), start = selectionStart();
  if (navigationKey(key & ~PM_EXTEND)) {
    bool extend = mark_ || (key & PM_EXTEND);
    key &= ~PM_EXTEND;
    if (extend) {
      if (anchor_ == std::string::npos) anchor_ = cursor_;
    } else {
      clearSelection();
      if (count && (key == PM_LEFT || key == PM_RIGHT)) {
        cursor_ = key == PM_LEFT ? start : start + count;
        trailingEdge_ = false;
        return true;
      }
    }
    return move(key);
  }
  if (key == PM_MARK) {
    mark_ = !mark_;
    if (mark_) anchor_ = cursor_;
    return true;
  }
  if (key == PM_SELECT_ALL) {
    anchor_ = 0;
    mark_ = false;
    cursor_ = text_.size();
    trailingEdge_ = false;
    return true;
  }
  if (key == PM_ESCAPE && selecting()) {
    clearSelection();
    return true;
  }
  if (key == PM_COPY || key == PM_CUT) {
    if (!count) return true;
    if (count > UndoLimit) return fail("Select a smaller range");
    if (!editMemory(count, count)) return fail("Insufficient editing memory");
    std::string selected(text_, start, count);
    if (key == PM_CUT && !replace(start, count, "", start)) return false;
    clipboard_.swap(selected);
    mark_ = false;
    return true;
  }
  if (key == PM_PASTE) return clipboard_.empty() || insert(clipboard_);
  if (count && (key == PM_BACKSPACE || key == PM_DELETE))
    return replace(start, count, "", start);
  if (count && key == PM_ENTER) return insert(crlf_ ? "\r\n" : "\n");
  if (key == PM_REDO || key == PM_UNDO) {
    history(key == PM_REDO);
    return true;
  }
  if (markdown && (key == PM_ENTER || key == PM_CHECK)) {
    size_t start = lineStart(cursor_), end = lineEnd(start);
    std::string_view line(text_.data() + start, end - start);
    Mark m = literal(start) ? Mark{} : marker(line);
    if (key == PM_CHECK) {
      if (m.kind == 'x' || m.kind == 't')
        return replace(start + 3, 1, m.kind == 'x' ? " " : "x", cursor_);
      return false;
    }
    if (m.length && !m.heading() && cursor_ >= start + m.length) {
      if (line.size() == m.length)
        return replace(start, m.length, "", start);
      std::string prefix(line.substr(0, m.length));
      if (m.kind == 'x')
        prefix = "- [ ] ";
      if (m.kind == 'n')
        prefix = std::to_string(std::strtol(prefix.c_str(), nullptr, 10) + 1) + ". ";
      return insert((crlf_ ? "\r\n" : "\n") + prefix);
    }
  }
  if (key == PM_BACKSPACE && cursor_) {
    size_t start = previousCharacter(cursor_);
    return replace(start, cursor_ - start, "", start);
  } else if (key == PM_DELETE && cursor_ < text_.size()) {
    return replace(cursor_, nextCharacter(cursor_) - cursor_, "", cursor_);
  } else if ((key >= 32 && key <= 126) || key == PM_ENTER || key == PM_TAB) {
    if (key == PM_ENTER)
      return insert(crlf_ ? "\r\n" : "\n");
    char c = key == PM_TAB ? ' ' : char(key);
    return insert(std::string_view(&c, 1));
  }
  return false;
}
void Editor::paint(Canvas& canvas, ScreenRows* damage, int bottom, bool showCaret) {
  const int pitch = LinePitch * scale;
  bottom = std::min(Bottom, bottom);
  const size_t count = (bottom - Top) / pitch;
  if (damage && !layoutDirty_ && paintedScale_ == scale && paintedCaret_ == showCaret && visible_.size() == count)
    return;
  const auto begin = selectionStart(), end = begin + selectionSize();
  const size_t selected = current().index;
  size_t top = top_;
  if (paintedScale_ != scale) topBeforeCandidates_ = std::string::npos;
  const size_t fullCount = (Bottom - Top) / pitch;
  if (count < fullCount && topBeforeCandidates_ == std::string::npos) {
    topBeforeCandidates_ = top;
  } else if (count == fullCount && topBeforeCandidates_ != std::string::npos) {
    top = topBeforeCandidates_;
    topBeforeCandidates_ = std::string::npos;
  }
  if (selected < top)
    top = selected;
  if (selected >= top + count)
    top = selected - count + 1;
  auto line = row(top);
  top_ = line.index;
  topStart_ = line.start;
  if (damage && paintedScale_ != scale) {
    canvas.rect(0, Top - 3, Width, bottom - (Top - 3), false);
    std::fill(damage->begin() + Top - 3, damage->begin() + bottom, true);
    visible_.clear();
  }
  if (damage && visible_.size() > count) {
    int y = Top - scale + int(count) * pitch;
    canvas.rect(0, y, Width, bottom - y, false);
    std::fill(damage->begin() + y, damage->begin() + bottom, true);
  }
  visible_.resize(count);
  bool hasLine = true;
  size_t activeStart = markdown ? lineStart(cursor_) : 0,
         activeEnd = markdown ? lineEnd(cursor_) : text_.size();
  for (size_t i = 0; i < count; ++i) {
    std::string_view text;
    size_t caret = std::string::npos;
    if (hasLine) {
      text = std::string_view(text_).substr(line.start, line.end - line.start);
      if (showCaret && line.index == selected)
        caret = cursor_ - line.start;
    }
    size_t hlBegin = 0, hlEnd = 0;
    if (hasLine && begin < end && end > line.start && begin < line.next) {
      hlBegin = std::clamp(begin, line.start, line.end) - line.start;
      hlEnd = std::min(end, line.end) - line.start;
      if (end > line.end && line.next != line.end && line.end < text_.size())
        ++hlEnd; // Draw a short extension for a selected hard newline, including CRLF.
    }
    Mark style;
    if (hlBegin == hlEnd && markdown && hasLine && (line.start < activeStart || line.start > activeEnd) &&
        (!line.start || text_[line.start - 1] == '\n' || text_[line.start - 1] == '\r') &&
        !literal(line.start)) {
      style = marker(text);
      if (style.kind != 'n')
        text.remove_prefix(style.length);
    }
    auto& previous = visible_[i];
    if (!damage || text != previous.text || caret != previous.caret ||
        hlBegin != previous.highlightBegin || hlEnd != previous.highlightEnd ||
        style.kind != previous.style) {
      int baseline = Top + 22 * scale + int(i) * pitch;
      int y = baseline - 23 * scale;
      if (damage) {
        canvas.rect(0, y, Width, pitch, false);
        std::fill_n(damage->begin() + y, pitch, true);
      }
      int x = Margin;
      if (style.kind == 't' || style.kind == 'x') {
        int side = 18 * scale;
        canvas.rect(x, baseline - side, side, side);
        canvas.rect(x + 2, baseline - side + 2, side - 4, side - 4, false);
        if (style.kind == 'x')
          canvas.rect(x + 5, baseline - side + 5, side - 10, side - 10);
        x += 26 * scale;
      } else if (style.kind == 'q' || style.kind == 'b') {
        canvas.rect(x, baseline - 18 * scale, 4 * scale, (style.kind == 'q' ? 23 : 4) * scale);
        x += 16 * scale;
      }
      if (caret == std::string::npos)
        canvas.text(x, baseline, text, scale);
      else
        paintCaretText(canvas, x, baseline, text, caret, scale, Width - x);
      if (style.heading())
        canvas.text(x + scale, baseline, text, scale);
      if (style.kind == 'H')
        canvas.rect(x, baseline + 4 * scale, Canvas::measure(text, scale), scale);
      if (hlBegin < hlEnd) {
        int left = x + Canvas::measure(text.substr(0, hlBegin), scale);
        int right = x + Canvas::measure(text.substr(0, hlEnd), scale);
        if (caret != std::string::npos) {
          if (hlBegin >= caret) left += caretSpan(scale);
          if (hlEnd > caret) right += caretSpan(scale);
        }
        if (hlEnd > text.size()) right += 6 * scale;
        canvas.invertRect(left, baseline - 22 * scale, right - left, 26 * scale);
      }
      previous.highlightBegin = hlBegin;
      previous.highlightEnd = hlEnd;
      previous.style = style.kind;
      previous.text = text;
      previous.caret = caret;
    }
    if (hasLine && line.next != std::string::npos)
      line = scan(line.index + 1, line.next);
    else
      hasLine = false;
  }
  paintedScale_ = scale;
  paintedCaret_ = showCaret;
  layoutDirty_ = false;
}
}
