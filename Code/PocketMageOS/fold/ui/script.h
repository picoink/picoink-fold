#pragma once
#include <optional>

#include "fold_display.h"
#include "fold_store.h"
struct WRState;
struct WRContext;
namespace fold {
class Script {
 public:
  ~Script();
  void run(Store& store, const std::string& source, std::string& output, bool chinese);
  void tick();
  void stop();
  bool running() const {
    return state_ != nullptr;
  }
  const Canvas* frame() const {
    return visible_ ? &*visible_ : nullptr;
  }
  unsigned revision = 0;
  int lastKey = 0;

 private:
  std::optional<Canvas> drawing_, visible_;
  Canvas& drawing() {
    return drawing_ ? *drawing_ : drawing_.emplace();
  }
  void finish();
  WRState* state_ = nullptr;
  WRContext* context_ = nullptr;
};
}
