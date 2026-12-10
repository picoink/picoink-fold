#pragma once
#include <array>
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
  void paint(Canvas& canvas, ScreenRows* damage = nullptr);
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
  std::string text_;
  size_t cursor_ = 0, top_ = 0, topStart_ = 0;
  int paintedScale_ = 0;
  bool layoutDirty_ = true;
  struct VisibleRow {
    std::string text;
    size_t caret = std::string::npos;
    char style = 0;
  };
  std::vector<VisibleRow> visible_;
  void editingAt(size_t pos);
  struct Edit {
    size_t pos, before, after;
    std::string removed, added;
  };
  std::vector<Edit> undo_, redo_;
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
