#pragma once
#include <algorithm>
#include <array>
#include <list>
#include <string>
#include <vector>

#include "fold_display.h"
namespace fold {
using ScreenRows = std::array<bool, Height>;

class Editor {
 public:
  void open(std::string text);
  bool insert(std::string_view text);
  std::string fileContent() const;
  bool key(int key);
  // Pass damage only when the canvas still contains the preceding editor frame.
  void paint(Canvas& canvas, ScreenRows* damage = nullptr, int bottom = Height - 138,
             bool showCaret = true);
  const std::string& content() const {
    return text_;
  }
  bool modified = false;
  int scale = 1;
  bool markdown = false;
  size_t position() const {
    return cursor_;
  }
  void jump(size_t pos);
  bool selecting() const { return mark_ || (anchor_ != std::string::npos && anchor_ != cursor_); }
  bool marking() const { return mark_; }
  const char* error() const { return error_; }
  static constexpr size_t UndoLimit = 64 * 1024;
  bool find(std::string_view query);
  std::vector<uint32_t> outline() const;
  std::string_view headingTitle(size_t offset, unsigned& level) const;

 private:
  struct Line {
    size_t index, start, end, next;
  };
  Line scan(size_t index, size_t start) const;
  Line row(size_t index) const;
  Line current() const;
  size_t nextCharacter(size_t pos) const;
  size_t previousCharacter(size_t pos) const;
  bool bom_ = false, crlf_ = false;
  bool trailingEdge_ = false;
  std::string text_, clipboard_;
  size_t anchor_ = std::string::npos;
  bool mark_ = false;
  const char* error_ = nullptr;
  size_t selectionStart() const { return std::min(cursor_, anchor_); }
  size_t selectionSize() const;
  void clearSelection();
  bool fail(const char* reason);
  bool move(int key);
  size_t cursor_ = 0, top_ = 0, topStart_ = 0;
  size_t topBeforeCandidates_ = std::string::npos;
  int paintedScale_ = 0;
  bool paintedCaret_ = true;
  bool layoutDirty_ = true;
  struct VisibleRow {
    std::string text;
    size_t caret = std::string::npos;
    size_t highlightBegin = 0, highlightEnd = 0;
    char style = 0;
  };
  std::vector<VisibleRow> visible_;
  void editingAt(size_t pos);
  struct Edit {
    size_t pos, before, after;
    std::string removed, added;
  };
  std::list<Edit> undo_, redo_;
  size_t undoBytes_ = 0;
  bool replace(size_t pos, size_t count, std::string_view value, size_t after);
  void history(bool redo);
  size_t lineStart(size_t pos) const;
  size_t lineEnd(size_t pos) const;
  // Lazy index of fenced regions. Invalidate from the changed logical line.
  mutable std::vector<std::pair<size_t, std::string>> fences_;
  mutable size_t fenceScan_ = 0;
  bool literal(size_t pos) const;
};
}
