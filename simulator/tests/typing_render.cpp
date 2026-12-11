#include "host.h"
#include "ime_bar.h"
#include "../../Code/PocketMageOS/fold/tests/caret_pixels.h"
#include "../../Code/PocketMageOS/fold/tests/selection_pixels.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <unistd.h>

using namespace fold;
namespace fs = std::filesystem;
static void packedGlyphs() {
  fold::Canvas c;
  c.rect(Width - 1, Height - 1, 4, 4);
  if (c.data()[Stride * Height - 1] != 1 || std::count(c.data(), c.data() + Stride * Height, 1) != 1)
    throw std::runtime_error("Last visible pixel is missing or wraps across the edge");
  c.clear();
  c.text(-7, 55, "阅", 2);
  c.text(99, 120, "𬺓", 3);
  c.rect(190, 112, 135, 90);
  c.text(197, 178, "录F", 3, false);
  c.text(1437, 1077, "字", 2);
  c.text(517, 102, "日期 08:39", PM_FONT_UI32);
  c.text(773, 202, "周五W", 1);
  uint64_t hash = 14695981039346656037ull;
  // The golden raster covers the same 1448 x 1072 viewport on both displays.
  for (int y = 0; y < 1072; ++y)
    for (int x = 0; x < 1448 / 8; ++x)
      hash = (hash ^ c.data()[y * Stride + x]) * 1099511628211ull;
  if (hash != 0x6d545cc6b5d5b6c4ull)
    throw std::runtime_error("Scaled glyphs differ from reference raster");
}

static void caretSpacing() {
  const std::string sample = "国𬺓WM";
  for (int scale : {1, 2, 3}) {
    Editor editor;
    editor.scale = scale;
    editor.open(sample);
    Canvas frame;
    ScreenRows rows{};
    auto check = [&](size_t pos) {
      editor.paint(frame, &rows);
      std::string_view line(sample);
      if (!test::caretRowMatches(frame, scale, line.substr(0, pos), line.substr(pos)))
        throw std::runtime_error("Caret or neighbouring glyph changed at a UTF-8 boundary");
    };
    check(0);
    for (size_t pos : {3, 7, 8, 9}) { editor.key(PM_RIGHT); check(pos); }
    for (size_t pos : {8, 7, 3, 0}) { editor.key(PM_LEFT); check(pos); }
    if (editor.fileContent() != sample) throw std::runtime_error("Caret inserted document bytes");

    std::string full;
    for (int i = 0; i < (Width - 72) / (24 * scale); ++i) full += "国";
    editor.open(full + "𬺓");
    frame.clear();
    editor.key(PM_END);
    editor.paint(frame);
    if (editor.position() != full.size() || !test::caretRowMatches(frame, scale, full, ""))
      throw std::runtime_error("Caret changed soft-wrap position or clipped the last glyph");
    editor.key(PM_DOC_END);
    editor.paint(frame, &rows);
    if (!test::caretRowMatches(frame, scale, "𬺓", "", 1))
      throw std::runtime_error("Wrapped-line caret gap lost");
  }
}

static void reverseSelections() {
  for (int scale : {1, 2, 3}) {
    Editor e;
    e.scale = scale;
    e.open("国𬺓W");
    Canvas screen;
    ScreenRows damage{};
    e.key(PM_RIGHT);
    e.key(PM_EXTEND | PM_RIGHT);
    e.paint(screen);
    if (!test::reverseSelectionMatches(screen, scale, false))
      throw std::runtime_error("Forward selection lost white glyphs or the caret gap");
    e.key(PM_ESCAPE);
    e.key(PM_MARK);
    e.key(PM_LEFT);
    e.paint(screen, &damage);
    if (!test::reverseSelectionMatches(screen, scale, true))
      throw std::runtime_error("Backward marked selection lost white glyphs or the caret gap");
    e.key(PM_ESCAPE);
    e.paint(screen, &damage);
    if (!test::caretRowMatches(screen, scale, "国", "𬺓W"))
      throw std::runtime_error("Cancelling left ink in the selected range");

    e.open("国\r\n\r\nW");
    e.key(PM_SELECT_ALL);
    screen.clear();
    e.paint(screen);
    Canvas expected;
    int y = 138;
    expected.rect(36, y, 30 * scale, 26 * scale);
    expected.text(36, y + 22 * scale, "国", scale, false);
    expected.rect(36, y + 32 * scale, 6 * scale, 26 * scale);
    if (std::memcmp(screen.data() + y * Stride, expected.data() + y * Stride, 63 * scale * Stride))
      throw std::runtime_error("Incorrect selected CRLF or blank-line coverage");
  }
}
int main() {
  char temp[] = "/tmp/fold-render-XXXXXX";
  if (!mkdtemp(temp))
    return 1;
  fs::path root(temp);
  try {
    packedGlyphs();
    caretSpacing();
    reverseSelections();
    Canvas clipped;
    clipped.rect(-8, -1, Width + 16, 4);
    clipped.rect(0, 1, Width, 1, false);
    for (int y = 0; y < Height; ++y)
      for (int x = 0; x < Stride; ++x)
        if (clipped.data()[y * Stride + x] != (y == 0 || y == 2 ? 255 : 0))
          throw std::runtime_error("Clipped packed fill overwrote another row");
    fs::create_directory(root / "prefs");
    fs::create_directory(root / "live");
    fs::create_directory(root / "reference");
    openPreferences((root / "prefs").string());
    setPreference("onboarded", "1");
    Store a((root / "live").string()), b((root / "reference").string());
    DesktopModule m1, m2;
    System live(a, m1), reference(b, m2);
    std::vector<uint8_t> previous(Height * Stride);
    auto paint = [&]() {
      auto beforeMinute = std::time(nullptr) / 60;
      live.paint();
      reference.paint(true);
      auto image = live.screen().data();
      // The two clocks may straddle a minute boundary while drawing the header.
      size_t offset =
          beforeMinute == std::time(nullptr) / 60 ? 0 : 132 * Stride;
      if (std::memcmp(image + offset, reference.screen().data() + offset,
                      previous.size() - offset))
        throw std::runtime_error("Incremental and full renders differ");
      auto &rows = live.changedRows();
      for (int y = 0; y < Height; ++y)
        if (!rows[y] && std::memcmp(image + y * Stride,
                                    previous.data() + y * Stride, Stride))
          throw std::runtime_error("Changed pixels outside damage mask");
      std::memcpy(previous.data(), image, previous.size());
      return std::count(rows.begin() + 132, rows.end(), true);
    };
    auto key = [&](int k) {
      live.key(k);
      reference.key(k);
      return paint();
    };
    auto text = [&](std::string_view s) {
      live.commitText(s);
      reference.commitText(s);
      return paint();
    };
    paint();
    key(PM_ENTER);
    text("会议记录 ");
    if (text("𬺓") != 64 || key('n') > 136 + 64 || key('i') != 136)
      throw std::runtime_error(
          "Single edit or pinyin repaint exceeded its band");
    for (char c : std::string("hao "))
      key(c);
    for (char c : std::string("shi=-2"))
      key(c);
    key(PM_ESCAPE); // unsaved changes dialog obscures the text
    key(PM_ESCAPE);
    key(PM_SAVE);
    key(PM_ESCAPE);
    std::string longLine;
    for (int i = 0; i < 56; ++i)
      longLine += "汉";
    for (int i = 0; i < 28; ++i)
      text(longLine + "ABC𬺓\r\n");
    for (int i = 0; i < 3; ++i)
      key(PM_PAGE_UP);
    for (int i = 0; i < 22; ++i)
      key(PM_DOWN);
    key(PM_HOME);
    for (int k : {PM_EXTEND | PM_DOWN, PM_EXTEND | PM_RIGHT, PM_EXTEND | PM_UP,
                  PM_EXTEND | PM_LEFT, PM_EXTEND | PM_PAGE_UP, PM_EXTEND | PM_PAGE_DOWN,
                  int(PM_ESCAPE), int(PM_MARK), int(PM_LEFT), int(PM_ESCAPE)})
      key(k);
    key(PM_RIGHT);
    if (key(PM_EXTEND | PM_LEFT) > 2 * 64)
      throw std::runtime_error("One-character selection redrew unrelated writing rows");
    key(PM_ESCAPE);
    key(PM_BACKSPACE);
    key(PM_DELETE);
    key(PM_END);
    text("跨行");
    for (int i = 0; i < 25; ++i)
      key(PM_UP);
    for (int size = 0; size < 3; ++size) {
      key(PM_SIZE);
      key(PM_DOC_END);
      auto beforeComposition = previous;
      auto checkFooter = [&] {
        if (!std::equal(previous.begin() + ImeBar::StatusTop * Stride, previous.end(),
                        beforeComposition.begin() + ImeBar::StatusTop * Stride) ||
            std::any_of(live.changedRows().begin() + ImeBar::StatusTop, live.changedRows().end(),
                        [](bool changed) { return changed; }))
          throw std::runtime_error("Composition damaged the fixed status bar");
      };
      for (char c : std::string("zhonghuarenmingongheguo")) {
        key(c);
        checkFooter();
      }
      if (live.ime().candidates().front() != "中华人民共和国")
        throw std::runtime_error("Unexpected long sentence candidate");
      key(PM_ESCAPE);
      checkFooter();
      if (!std::equal(beforeComposition.begin() + 132 * Stride, beforeComposition.end(), previous.begin() + 132 * Stride))
        throw std::runtime_error("Closing the candidate bar shifted the original document");
      for (char c : std::string("shi=")) key(c);
      if (live.ime().first() != 5) throw std::runtime_error("Missing second page");
      key('2');
      for (char c : std::string("qqqqqqqqqq")) key(c);
      if (!live.ime().candidates().empty()) throw std::runtime_error("Expected no candidates");
      key(PM_BACKSPACE);
      key(PM_ESCAPE);
    }
    key(PM_SAVE);
    key(PM_ENTER);
    key(PM_ESCAPE);
    // Large text and reopening a document invalidate the retained layout.
    text("settings");
    key(PM_ENTER);
    key(PM_ENTER);
    key(PM_ESCAPE);
    text("/note.md");
    key(PM_ENTER);
    key(PM_END);
    text("大");
    key(PM_DOWN);
    key(PM_BACKSPACE);
    key(PM_PAGE_DOWN);
  } catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    fs::remove_all(root);
    return 1;
  }
  fs::remove_all(root);
}
