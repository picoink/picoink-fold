#include "presenter.h"

#include <cstring>

namespace fold {
constexpr int64_t idleUs = 1200000;
void Presenter::poll(System& os, int64_t now, bool input) {
  if (input)
    lastKey_ = now;
  if ((os.dirty || os.refresh) && !oldest_)
    oldest_ = now;
  if (busy_) {
    if (!takeResult())
      return;
    busy_ = false;
    failed_ = !ok_;
    if (failed_)
      reportFailure();
  }
  if (failed_ && !os.refresh)
    return;
  if (os.dirty || os.refresh) {
    full_ = os.refresh;
    os.paint(full_);
    os.refresh = false;
    rows_ = os.changedRows();
    if (full_)
      rows_.fill(true);
    for (int y = 0; y < Height; ++y)
      if (rows_[y])
        memcpy(pixels_ + y * Stride, os.screen().data() + y * Stride, Stride);
    stamp_ = oldest_ ? oldest_ : now;
    writing_ = os.writingSurface();
    pageChanged_ = os.pageName() != lastPage_;
    lastPage_ = os.pageName();
    settle_ = false;
    if (!lastKey_)
      lastKey_ = now;
    oldest_ = 0;
    ++published_;
    traceSubmit();
    dispatch();
  } else if (needsSettle_ && lastKey_ && now - lastKey_ >= idleUs) {
    settle_ = true;
    stamp_ = now;
    dispatch();
  }
}
}
