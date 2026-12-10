#include "a2_frame.h"
#include "frame_tail.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
void check(bool condition, int line) {
  if (!condition) {
    std::fprintf(stderr, "Failed A2 check at line %d\n", line);
    std::exit(1);
  }
}
#define CHECK(c) check((c), __LINE__)
using Image = std::array<uint8_t, 5>;
Image shown{}, desired{};
std::array<uint8_t, 4 * shown.size()> pairs{};
bool dirty[shown.size()]{};
FoldA2Frame frame{
    8,    static_cast<int>(shown.size()), shown.data(), pairs.data(), dirty,
    false};
std::vector<FoldA2Pass> scans;
std::vector<FoldScanResult> outcomes;
unsigned begins = 0, ends = 0;
bool powered = false, cleaned = false, powerAvailable = true;
bool begin(bool clear) {
  CHECK(!powered);
  if (!powerAvailable)
    return false;
  powered = true;
  cleaned = clear;
  ++begins;
  return true;
}
FoldScanResult scan(const FoldA2Frame *f, FoldA2Pass pass) {
  CHECK(powered && cleaned == (pass == FOLD_A2_FULL));
  for (int y = 0; y < f->height; ++y) {
    if (!f->dirty[y])
      continue;
    for (int x = 0; x < f->width; ++x) {
      int mask = 128 >> x;
      unsigned oldWhite = pass == FOLD_A2_EDIT ? !(shown[y] & mask) : 1;
      unsigned expected = pass == FOLD_A2_REPAIR_WHITE
                              ? 0
                              : 2 * oldWhite + !(desired[y] & mask);
      if (pass == FOLD_A2_SETTLE) {
        unsigned code = (f->pairs[4 * y + x / 2] >> (4 * (x % 2))) & 15;
        CHECK(code == ((shown[y] & mask) ? 0u : 3u));
        continue;
      }
      CHECK(((f->pairs[4 * y + x / 2] >> (4 * (x % 2))) & 15u) == expected);
    }
  }
  CHECK(scans.size() < outcomes.size());
  scans.push_back(pass);
  return outcomes[scans.size() - 1];
}
void end() {
  CHECK(powered);
  powered = false;
  ++ends;
}
const FoldPanelIo io{begin, scan, end};
bool update(bool full, std::initializer_list<FoldScanResult> results,
            const bool *rows = nullptr) {
  outcomes = results;
  scans.clear();
  bool ok = fold_a2_present(&frame, desired.data(), rows, full, &io);
  CHECK(!powered && begins == ends && scans.size() == outcomes.size());
  return ok;
}
} // namespace
int main() {
  EpdLcdFrameTrace tail{};
  tail.segments = 2;
  tail.descriptor_rows = 1072;
  tail.final_rows = 1068;
  auto reconciled = epd_lcd_reconcile_tail(tail, 1072, 4);
  CHECK(reconciled.final_rows == 1072 && !reconciled.sequence_errors);
  tail.final_rows = 1064;
  CHECK(epd_lcd_reconcile_tail(tail, 1072, 4).final_rows == 1064);
  tail.final_rows = 1068;
  tail.descriptor_rows = 1068;
  CHECK(epd_lcd_reconcile_tail(tail, 1072, 4).sequence_errors);
  tail.descriptor_rows = 1072;
  tail.sequence_errors = 1;
  CHECK(epd_lcd_reconcile_tail(tail, 1072, 4).final_rows == 1068);
  tail.segments = 1;
  tail.sequence_errors = 0;
  CHECK(epd_lcd_reconcile_tail(tail, 1072, 4).sequence_errors);

  // No differential pulses before a verified white baseline.
  CHECK(!update(false, {}));
  CHECK(update(true, {FOLD_SCAN_OK}));
  CHECK(scans.front() == FOLD_A2_FULL);
  powerAvailable = false;
  desired[0] = 1;
  CHECK(!update(false, {}));
  CHECK(!frame.synchronized && shown[0] == 0);
  CHECK(!update(true, {}));
  powerAvailable = true;
  CHECK(!update(false, {}));
  desired[0] = 0;
  CHECK(update(true, {FOLD_SCAN_OK}));
  CHECK(update(false, {}));
  bool rows[] = {false, true, false, false, false};
  for (unsigned old = 0; old <= 255; ++old) {
    for (unsigned next = 0; next <= 255; ++next) {
      shown[1] = old;
      desired[1] = next;
      if (old == next)
        CHECK(update(false, {}, rows));
      else
        CHECK(update(false, {FOLD_SCAN_OK}, rows));
      CHECK(shown == desired);
    }
  }
  desired[1] = 0;
  desired[4] = 0x80;
  // Repair and commit only the rows in this update. A later edit still sees
  // row 4.
  CHECK(update(false, {FOLD_SCAN_UNDERRUN, FOLD_SCAN_OK, FOLD_SCAN_OK}, rows));
  CHECK((scans == std::vector<FoldA2Pass>{FOLD_A2_EDIT, FOLD_A2_REPAIR_WHITE,
                                          FOLD_A2_REPAIR_TEXT}));
  CHECK(dirty[1] && !dirty[4] && shown[1] == 0 && shown[4] == 0);
  CHECK(update(false, {FOLD_SCAN_OK}));
  const Image previous = shown;
  for (auto failure :
       {std::vector<FoldScanResult>{FOLD_SCAN_FAILED},
        std::vector<FoldScanResult>{FOLD_SCAN_UNDERRUN, FOLD_SCAN_FAILED},
        std::vector<FoldScanResult>{FOLD_SCAN_UNDERRUN, FOLD_SCAN_OK,
                                    FOLD_SCAN_UNDERRUN}}) {
    desired[0] = 0xa5;
    outcomes = failure;
    scans.clear();
    CHECK(!fold_a2_present(&frame, desired.data(), nullptr, false, &io));
    CHECK(scans.size() == failure.size() && !powered && shown == previous);
    CHECK(!update(
        false, {})); // No automatic retry while the optical state is unknown.
    CHECK(!update(true, {FOLD_SCAN_FAILED}));
    CHECK(shown == previous);
    desired = previous;
    CHECK(update(true, {FOLD_SCAN_OK}));
    CHECK(shown == previous);
  }
  bool qualityRows[5]{};
  frame.quality_rows = qualityRows;
  desired[2] ^= 0xc0;
  CHECK(update(false, {FOLD_SCAN_OK}) && frame.needs_settle && qualityRows[2]);
  desired[4] ^= 0x81;
  CHECK(update(false, {FOLD_SCAN_OK}) && qualityRows[2] && qualityRows[4]);
  outcomes = {FOLD_SCAN_OK};
  scans.clear();
  CHECK(fold_a2_settle(&frame, &io, true));
  CHECK(scans == std::vector<FoldA2Pass>{FOLD_A2_SETTLE});
  CHECK(!frame.needs_settle && shown == desired && !qualityRows[2] &&
        !qualityRows[4]);
  desired[4] ^= 0x55; // New input during conditioning.
  CHECK(update(false, {FOLD_SCAN_OK}) && shown == desired);
  outcomes = {FOLD_SCAN_UNDERRUN, FOLD_SCAN_OK, FOLD_SCAN_OK};
  scans.clear();
  CHECK(fold_a2_settle(&frame, &io, true) && shown == desired);
  desired[1] ^= 0x20;
  CHECK(update(false, {FOLD_SCAN_OK}));
  outcomes = {FOLD_SCAN_FAILED};
  scans.clear();
  auto beforeSettle = shown;
  CHECK(!fold_a2_settle(&frame, &io, true) && shown == beforeSettle);
  CHECK(!update(false, {}));
  CHECK(update(true, {FOLD_SCAN_OK}));
  CHECK(std::all_of(qualityRows, qualityRows + 5,
                    [](bool pending) { return pending; }));
  outcomes = {FOLD_SCAN_OK, FOLD_SCAN_OK};
  scans.clear();
  CHECK(fold_a2_settle(&frame, &io, false));
  CHECK(!frame.needs_settle && shown == desired);
}
