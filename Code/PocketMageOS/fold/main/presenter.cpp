#include "presenter.h"

#include <cstring>

namespace fold {
constexpr int64_t cleanupIdleUs = 3000000;
constexpr int64_t cleanupIntervalUs = 60000000;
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
    else if (full_ || settle_ || appChange_)
      lastFull_ = now;
  }
  if (failed_ && !os.refresh && !os.appRefresh)
    return;
  if (os.dirty || os.refresh) {
    full_ = os.refresh;
    appChange_ = os.appRefresh && !full_;
    os.paint(full_ || appChange_);
    os.refresh = false;
    rows_ = os.changedRows();
    if (full_ || appChange_)
      rows_.fill(true);
    for (int y = 0; y < Height; ++y)
      if (rows_[y])
        memcpy(pixels_ + y * Stride, os.screen().data() + y * Stride, Stride);
    stamp_ = oldest_ ? oldest_ : now;
    writing_ = os.writingSurface();
    settle_ = false;
    if (!lastKey_)
      lastKey_ = now;
    oldest_ = 0;
    ++published_;
    traceSubmit();
    dispatch();
  } else if (needsSettle_ && lastKey_ && now - lastKey_ >= cleanupIdleUs &&
             now - lastFull_ >= cleanupIntervalUs) {
    settle_ = true;
    stamp_ = now;
    dispatch();
  }
}
}
