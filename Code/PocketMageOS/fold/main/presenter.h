#pragma once
#include "system.h"
struct QueueDefinition;

namespace fold {
// One immutable scan buffer. While it is owned by the panel, the UI retains
// the latest document and the renderer's last published layout.
class Presenter {
 public:
  Presenter();
  ~Presenter();
  Presenter(const Presenter&) = delete;
  Presenter& operator=(const Presenter&) = delete;
  void poll(System& os, int64_t now, bool input);
  unsigned published() const {
    return published_;
  }
  bool failed() const {
    return failed_;
  }
  bool busy() const {
    return busy_;
  }

 private:
  static void worker(void* instance);
  void dispatch();
  bool takeResult();
  void reportFailure();
  void traceSubmit();
  QueueDefinition *ready_, *done_;
  uint8_t* pixels_;
  unsigned published_ = 0;
  ScreenRows rows_{};
  bool busy_ = false, stop_ = false, settle_ = false, full_ = false;
  bool writing_ = false, pageChanged_ = false;
  const char* lastPage_ = nullptr;
  bool ok_ = true, failed_ = false, needsSettle_ = false;
  int64_t oldest_ = 0, lastKey_ = 0, stamp_ = 0;
};
}
