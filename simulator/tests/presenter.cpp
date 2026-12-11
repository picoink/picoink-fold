#include "presenter.h"
#include "fold_input.h"
#include "host.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <unistd.h>

using namespace fold;
namespace fs = std::filesystem;
namespace {
bool completed, result = true, needsSettle, settling;
unsigned submits, failures, entries;
std::vector<uint8_t> bitmap;
const uint8_t *flight;
void check(bool ok, const char *reason) {
  if (!ok)
    throw std::runtime_error(reason);
}
} // namespace
// Deterministic scan boundaries. The scheduler and document renderer are the
// same ones used on the board. Check ownership before releasing each scan.
namespace fold {
Presenter::Presenter() : pixels_(new uint8_t[Height * Stride]{}) {}
Presenter::~Presenter() { delete[] pixels_; }
void Presenter::dispatch() {
  busy_ = true;
  settling = settle_;
  ++submits;
  if (appChange_ && !settle_) ++entries;
  flight = pixels_;
  bitmap.assign(pixels_, pixels_ + Height * Stride);
}
bool Presenter::takeResult() {
  check(!memcmp(flight, bitmap.data(), bitmap.size()),
        "in-flight bitmap changed");
  if (!completed)
    return false;
  completed = false;
  ok_ = result;
  needsSettle_ = needsSettle;
  return true;
}
void Presenter::traceSubmit() {}
void Presenter::reportFailure() { ++failures; }
} // namespace fold
int main() {
  char root[] = "/tmp/fold-schedule-XXXXXX";
  if (!mkdtemp(root))
    return 1;
  try {
    for (auto name : {"a", "b", "prefs"})
      fs::create_directory(fs::path(root) / name);
    openPreferences((fs::path(root) / "prefs").string());
    setPreference("onboarded", "1");
    Store a((fs::path(root) / "a").string()),
        b((fs::path(root) / "b").string());
    DesktopModule m1, m2;
    System os(a, m1), reference(b, m2);
    Presenter p;
    int64_t now = 1000;
    auto poll = [&](bool key) { p.poll(os, now += 1000, key); };
    auto finish = [&] {
      completed = true;
      poll(false);
    };
    auto key = [&](int k) {
      os.key(k);
      reference.key(k);
      reference.paint();
      poll(true);
    };
    auto text = [&](std::string_view t) {
      os.commitText(t);
      reference.commitText(t);
      reference.paint();
      poll(true);
    };
    auto verify = [&] {
      reference.paint(true);
      // Exclude only the wall clock header around a minute boundary.
      check(!memcmp(bitmap.data() + 132 * Stride,
                    reference.screen().data() + 132 * Stride,
                    (Height - 132) * Stride),
            "latest document, cursor or candidates differ");
    };
    poll(false);
    key(PM_ENTER);
    for (char c : std::string("shi="))
      key(c);
    check(reference.ime().first() == 5 &&
              reference.ime().candidates().size() > 6,
          "second page missing");
    key('2');
    for (char c : std::string("nihao niha"))
      key(c);
    key(PM_BACKSPACE);
    check(os.ime().spelling() == "nih", "busy scan dropped composition keys");
    check(submits == 1, "stale targets queued");
    finish();
    verify();
    check(entries == 1, "entering TXT must condition the screen once");
    key(PM_ESCAPE);
    text("𬺓\n跨行");
    key(PM_LEFT);
    key(PM_DELETE);
    finish();
    verify();
    finish();
    check(entries == 1, "editing scheduled another app-entry cleanup");
    unsigned quiet = submits;
    now += 65000000;
    poll(false);
    check(submits == quiet, "ordinary idle typing started a quality scan");
    key(PM_REFRESH);
    finish();
    needsSettle = true;
    text("累计");
    finish();
    quiet = submits;
    now += 50000000;
    poll(false);
    check(submits == quiet, "whole-screen recovery ignored minimum interval");
    now += 11000000;
    text("继续");
    finish();
    quiet = submits;
    now += 2800000;
    poll(false);
    check(submits == quiet, "typing pause was too short for cleanup");
    now += 300000;
    poll(false);
    check(settling && p.busy(), "over-threshold idle cleanup never started");
    text("新");
    needsSettle = false;
    finish();
    check(!settling, "obsolete idle target bitmap");
    verify();
    result = false;
    finish();
    check(p.failed() && failures == 1, "fault hidden");
    unsigned before = submits;
    text("输入保留");
    check(submits == before, "unverified baseline reused");
    result = true;
    key(PM_REFRESH);
    finish();
    check(!p.failed(), "full recovery failed");
    verify();
  } catch (const std::exception &e) {
    fprintf(stderr, "%s\n", e.what());
    fs::remove_all(root);
    return 1;
  }
  fs::remove_all(root);
}
