#pragma once
#include <string>

#include "fold_display.h"
namespace fold {
class Editor {
 public:
  void open(std::string text);
  bool key(int key);
  void paint(Canvas& canvas);
  const std::string& content() const {
    return text_;
  }
  bool modified = false;
  int scale = 1;

 private:
  struct Line {
    size_t index, start, end, next;
  };
  Line scan(size_t index, size_t start) const;
  Line row(size_t index) const;
  Line current() const;
  bool trailingEdge_ = false;
  std::string text_;
  size_t cursor_ = 0, top_ = 0;
};
}
