// Enabled only in the dedicated Fold acceptance build. Use the real board,
// FAT driver, display, and ELF loader in a fresh directory and NVS namespace.
#include <sys/stat.h>
#include <unistd.h>

#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "fold_input.h"
#include "ime_bar.h"
#include "caret_pixels.h"
#include "selection_pixels.h"
#include "nvs.h"
#include "panel.h"
#include "presenter.h"
#include "system.h"
#include "uart_batch.h"
namespace {
using namespace fold;
void heapSample(const char* stage) {
  for (auto sample : {std::pair<const char*, uint32_t>{"internal", MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT},
                      {"dma", MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA}, {"psram", MALLOC_CAP_SPIRAM}}) {
    ESP_LOGI("edit_heap", "%s %s free=%u minimum=%u largest=%u", stage, sample.first,
             unsigned(heap_caps_get_free_size(sample.second)),
             unsigned(heap_caps_get_minimum_free_size(sample.second)),
             unsigned(heap_caps_get_largest_free_block(sample.second)));
  }
}
// Compare the submitted word against its full native glyphs, including spacing.
bool glyphsMatch(const Canvas& screen, std::string_view word, int baseline, int scale, int left = 82) {
  Canvas expected;
  expected.text(left, baseline, word, scale);
  int right = left + Canvas::measure(word, scale);
  bool ink = false;
  int size = scale == PM_FONT_UI32 ? 32 : 24 * scale;
  for (int y = baseline - 7 * size / 8; y < baseline + size / 8; ++y) {
    for (int x = left; x < right; ++x) {
      auto offset = y * Stride + x / 8;
      auto mask = 0x80 >> (x % 8);
      if ((screen.data()[offset] ^ expected.data()[offset]) & mask) return false;
      ink |= (expected.data()[offset] & mask) != 0;
    }
  }
  return ink;
}
bool numberMatches(const Canvas& screen, int value, int x, int y) {
  constexpr int size = 36;
  Canvas digit;
  auto label = std::to_string(value);
  digit.text(x + (size - Canvas::measure(label, PM_FONT_UI32)) / 2, y + 30, label, PM_FONT_UI32);
  for (int row = 0; row < size; ++row) {
    for (int col = 0; col < size; ++col) {
      int dx = 2 * col + 1 - size, dy = 2 * row + 1 - size;
      bool disc = value == 1 && dx * dx + dy * dy <= size * size;
      auto off = (y + row) * Stride + (x + col) / 8;
      auto mask = 0x80 >> ((x + col) % 8);
      if (bool((screen.data()[off] ^ digit.data()[off]) & mask) != disc) return false;
    }
  }
  return true;
}
bool clearFixture(Store& store, const std::string& dir) {
  std::vector<Entry> entries;
  if (!store.list(dir, entries))
    return false;
  for (const auto& e : entries) {
    auto path = dir == "/" ? dir + e.name : dir + "/" + e.name;
    if (e.directory ? !clearFixture(store, path) : !store.remove(path))
      return false;
  }
  return rmdir(store.resolve(dir).c_str()) == 0;
}
bool resetPreferences() {
  nvs_handle_t handle;
  if (nvs_open("FoldTest", NVS_READWRITE, &handle) != ESP_OK)
    return false;
  bool ok = nvs_erase_all(handle) == ESP_OK && nvs_commit(handle) == ESP_OK;
  nvs_close(handle);
  return ok;
}
}
void deviceAcceptance(fold::Module& module) {
  using namespace fold;
  char root[64];
  uint32_t fixture = esp_random();
  nvs_handle_t resume;
  bool restarting = false;
  if (nvs_open("FoldTest", NVS_READONLY, &resume) == ESP_OK) {
    restarting = nvs_get_u32(resume, "imeReboot", &fixture) == ESP_OK;
    nvs_close(resume);
  }
  snprintf(root, sizeof(root), "/storage/test-%08lx", (unsigned long)fixture);
  if (restarting) {
    Store files(root);
    auto first = [&](const char* spelling, const char* expected) {
      Pinyin ime(files);
      std::string commit;
      for (char key : std::string_view(spelling)) ime.key(key, commit);
      return ime.candidate(0) == expected;
    };
    bool learned = first("zenmeya", "怎么样") && first("hh", "很好");
    bool cleaned = clearFixture(files, "/") && resetPreferences();
    ESP_LOGI("acceptance", "%s Learned mixed and initial choices after device restart", learned ? "PASS" : "FAIL");
    ESP_LOGI("acceptance", "%s Fixture cleanup", cleaned ? "PASS" : "FAIL");
    ESP_LOGI("acceptance", "RESULT %s", learned && cleaned ? "PASS" : "FAIL");
    return;
  }
  if (mkdir(root, 0700) != 0 || !resetPreferences()) {
    ESP_LOGE("acceptance", "Fixture initialization failed");
    return;
  }
  ESP_LOGI("acceptance", "Fixture %s", root);
  Store files(root);
  bool ok = true;
  auto verify = [&](bool value, const char* name) {
    ESP_LOGI("acceptance", "%s %s", value ? "PASS" : "FAIL", name);
    ok &= value;
  };
  {
    System os(files, module);
    SerialInput input([&](int key) { os.key(key); },
                      [&](std::string_view text) { os.commitText(text); });
    auto send = [&](std::string_view bytes) {
      for (unsigned char c : bytes)
        input.byte(c, esp_timer_get_time() / 1000);
      input.poll(esp_timer_get_time() / 1000 + 100);
    };
    auto draw = [&](const char* test) {
      auto t = esp_timer_get_time();
      os.tick();
      bool entering = os.appRefresh && !os.refresh;
      os.paint(os.refresh || entering);
      bool drawn = entering ? fold_panel_enter_app(os.screen().data(), t) : fold_panel_update(os.screen().data(), os.changedRows().data(), os.refresh, t);
      os.refresh = false;
      verify(drawn, test);
    };
    auto contents = [&](const char* path) {
      std::string value;
      files.read(path, value);
      return value;
    };
    {
      Canvas chart;
      chart.rect(0, 0, Width, 1);
      chart.rect(0, Height - 1, Width, 1);
      chart.rect(0, 0, 1, Height);
      chart.rect(Width - 1, 0, 1, Height);
      chart.text(16, 65, "1 左上", 2);
      chart.text(Width - 180, 65, "2 右上", 2);
      chart.text(16, Height - 26, "3 左下", 2);
      chart.text(Width - 180, Height - 26, "4 右下", 2);
      chart.text(Width / 2 - 180, Height / 2, FOLD_PANEL_NAME, 3);
      chart.rect(Width / 2 - 150, Height / 2 + 40, 300, 70);
      chart.text(Width / 2 - 130, Height / 2 + 94, "中文 Aa", 2, false);
      verify(fold_panel_update(chart.data(), nullptr, true, esp_timer_get_time()), "Four corners and bottom edge");
      ESP_LOGI("acceptance", "Optical chart on panel");
      vTaskDelay(pdMS_TO_TICKS(10000));
    }
    draw("Welcome full refresh");
    {
      time_t now = time(nullptr);
      struct tm date {};
      gmtime_r(&now, &date);
      char stamp[40]{};
      strftime(stamp, sizeof(stamp), "%Y-%m-%d   %H:%M", &date);
      int x = Width - 56 - Canvas::measure(stamp, PM_FONT_UI32);
      verify(glyphsMatch(os.screen(), std::string_view(stamp, 10), 88, PM_FONT_UI32, x),
             "32 px system date");
    }
    verify(!fold_panel_needs_settle(), "Full refresh has no idle flash");
    {
      const uint8_t* welcome = os.screen().data();
      std::vector<uint8_t> pattern(welcome, welcome + Height * Stride);
      for (auto& byte : pattern)
        byte ^= 0x11;
      // Each scan reverses a quarter of the real panel. Eleven such edits
      // stay differential; the twelfth reaches the production threshold.
      bool threshold = true;
      for (int n = 1; n <= 12 && threshold; ++n) {
        auto target = n % 2 ? pattern.data() : welcome;
        threshold = fold_panel_update(target, nullptr, false, esp_timer_get_time()) &&
                    fold_panel_needs_settle() == (n == 12);
      }
      verify(threshold, "Three screen-equivalents of actual transitions");
      verify(threshold && fold_panel_settle(esp_timer_get_time()) && !fold_panel_needs_settle() &&
                 fold_panel_settle(esp_timer_get_time()),
             "One full cleanup resets transition budget");
    }
    send("\r\r\rtxt\rnihao\x13");
    verify(os.dialog() == "Save document as", "Save shortcut with uncommitted Pinyin");
    os.commitText("保存验收");
    send("\t\r");
    verify(contents("/保存验收.md") == "你好", "Selected Save writes Chinese filename and content");
    os.commitText("𬺓");
    send("\x1b");
    draw("Save and close choice on panel");
    verify(os.dialogFocus() == 0 && os.dialogActions().size() == 3, "Save and close focused");
    send("\r");
    verify(std::string(os.pageName()) == "Home" && contents("/保存验收.md") == "你好𬺓",
           "Exit button durably saves modified named document");
    send("tasks\rnnihao");
    draw("Task form and candidate bar");
    verify(glyphsMatch(os.screen(), "你好", Height - 102, 2), "48 px task candidate glyphs");
    verify(!os.ime().candidates().empty() && os.ime().candidates().front() == "你好",
           "UART decoder to candidates");
    send(" ");
    send("xi'an");
    verify(!os.ime().candidates().empty() && os.ime().candidates().front() == "西安",
           "Explicit syllable boundary");
    send("\x1b");
    send("\t\t\x7f"
         "4\x13");
    draw("Task list");
    verify(!fold_panel_needs_settle() && fold_panel_settle(esp_timer_get_time()),
           "Task navigation stays differential");
    auto tasks = contents("/sys/tasks.txt");
    verify(tasks.rfind("你好|", 0) == 0 && tasks.find("|4|0") != tasks.npos,
           "Task name and priority on FAT");
    send("\x1b");
    send("term\redit /\x07huiyijilu \x07.md\r");
    verify(std::string(os.pageName()) == "TXT" && os.imeEnabled(),
           "Independent command and document modes");
    send("# 会议记录\r- [ ] nihao ");
    for (unsigned char c : std::string("𬺓"))
      send(std::string(1, static_cast<char>(c)));
    send("\x14\x1a\x19\r\x13");
    verify(contents("/会议记录.md") == "# 会议记录\n- [x] 你好𬺓\n- [ ] ",
           "Markdown check, history, continuation and FAT");
    draw("Large centered writing area");
    send("\x0f\r\x06");
    os.commitText("你好");
    send("\r\x0c");
    draw("Outline, search and resized writing");
    os.key(PM_DOC_END);
    std::string lines;
    for (int i = 0; i < 12; ++i) lines += "\n会议 " + std::to_string(i + 1);
    os.commitText(lines);
    draw("Writing at the last visible line");
    std::vector<uint8_t> beforeIme(os.screen().data() + 132 * Stride,
                                   os.screen().data() + Height * Stride);
    send("chongqing");
    draw("Large candidate bar on the panel");
    const std::string modeTag = "Ctrl-G  拼音";
    verify(glyphsMatch(os.screen(), modeTag, Height - 22, PM_FONT_UI32,
                       Width - 56 - Canvas::measure(modeTag, PM_FONT_UI32)),
           "32 px input-mode toolbar under active candidates");
    verify(glyphsMatch(os.screen(), "重庆", Height - 105, 3), "72 px editor candidate glyphs");
    send("\x1b");
    send("zhonghuarenmingongheguo");
    draw("Two rows of sentence candidates");
    const auto& longWords = os.ime().candidates();
    verify(longWords.size() >= 5 && longWords[0] == "中华人民共和国" &&
               glyphsMatch(os.screen(), longWords[0], Height - (Width == 1872 ? 191 : 164), Width == 1872 ? 3 : 2) &&
               glyphsMatch(os.screen(), longWords[2], Height - (Width == 1872 ? 105 : 102), Width == 1872 ? 3 : 2),
           "Complete seven-character choices on both rows");
    verify(numberMatches(os.screen(), 1, 36, Height - (Width == 1872 ? 236 : 200)) && numberMatches(os.screen(), 3, 36, Height - (Width == 1872 ? 150 : 138)),
           "Two-row numbers continue with a plain three below the default one");
    send("\x1b");
    send("shi=");
    draw("Second candidate page");
    verify(os.ime().first() == 5 && glyphsMatch(os.screen(), os.ime().candidates()[5], Height - 105, 3),
           "Second-page default matches visible 72 px glyph");
    verify(numberMatches(os.screen(), 1, 36, Height - 150), "Next page restarts at reversed 32 px one");
    send("\x1b");
    draw("Dismiss candidate bar and restore editor");
    verify(std::equal(beforeIme.begin(), beforeIme.end(), os.screen().data() + 132 * Stride),
           "Cancel restores exact viewport and caret on V7");
    send("h");
    draw("Single-initial candidate bar");
    const auto& singles = os.ime().candidates();
    verify(singles.size() >= 5 && singles[1] == "好" && glyphsMatch(os.screen(), singles[0], Height - 105, 3),
           "Single h offers Chinese characters");
    send("h");
    draw("Double-initial candidate bar");
    verify(os.ime().candidates().size() >= 5 && os.ime().candidates()[1] == "很好",
           "hh offers hen hao on the first page");
    bool numbered = true;
    for (int i = 0; i < 5; ++i)
      numbered &= numberMatches(os.screen(), i + 1, 36 + ((Width - 72 + 24) / 5) * i, Height - 150);
    verify(numbered, "Five 32 px numbers with only the default choice reversed");
    verify(std::equal(beforeIme.begin() + (ImeBar::StatusTop - 132) * Stride, beforeIme.end(),
                      os.screen().data() + ImeBar::StatusTop * Stride) &&
               std::none_of(os.changedRows().begin() + ImeBar::StatusTop, os.changedRows().end(),
                            [](bool dirty) { return dirty; }),
           "Candidate sheet leaves fixed status pixels and damage unchanged");
    send("2hh");
    verify(!os.ime().candidates().empty() && os.ime().candidates()[0] == "很好",
           "Learned hh promotes the selected word");
    send(" henhao ");
    os.key(PM_SAVE);
    auto sample = contents("/会议记录.md");
    verify(sample.size() >= 18 && sample.substr(sample.size() - 18) == "很好很好很好",
           "Abbreviation and full spelling committed in order to FAT");
    os.key(PM_UNDO);
    os.key(PM_SAVE);
    send("\x1b");
    auto install = [&](int offset, bool note) {
      send("loader\r");
      for (int i = 0; i < offset; ++i)
        os.key(PM_DOWN);
      os.key(PM_ENTER);
      os.key(PM_DOWN);
      os.key(PM_ENTER);
      if (note)
        os.key(PM_DOWN);
      os.key(PM_ENTER);
      verify(os.status().find("Installed") != std::string::npos, "Xtensa package installed");
      os.key(PM_ESCAPE);
    };
    install(0, false);
    send("a\r");
    verify(std::string(os.pageName()) == "Application", "Hello ELF launch");
    draw("Hello ELF paint");
    send(" ");
    install(1, true);
    send("b\r");
    verify(std::string(os.pageName()) == "Application", "Chinese ELF launch");
    send("chongqing ");
    send("𬺓");
    send("\x13");
    verify(contents("/应用便笺.txt") == "重庆𬺓", "UTF-8 ELF save");
    send("\x1b");
    send("b\rnihao \x13");
    verify(contents("/应用便笺.txt") == "重庆𬺓你好", "UTF-8 ELF reopen");
    draw("ELF text focus and repaint");
    verify(glyphsMatch(os.screen(), "已保存", Height - 22, PM_FONT_UI32, 56), "ELF save status in footer");
    std::vector<uint8_t> elfFooter(os.screen().data() + ImeBar::StatusTop * Stride,
                                   os.screen().data() + Height * Stride);
    send("hh");
    draw("ELF abbreviation above footer");
    verify(!os.ime().candidates().empty() &&
               std::equal(elfFooter.begin(), elfFooter.end(), os.screen().data() + ImeBar::StatusTop * Stride),
           "ELF save status and input mode survive composition");
    os.key(PM_ESCAPE);  // Cancel preedit, then leave the note.
    os.key(PM_ESCAPE);
    send("txt\r");
    os.commitText("国𬺓W");
    os.key(PM_LEFT);
    os.key(PM_LEFT);
    for (int i = 0; i < 3; ++i) {
      int size = os.textScale();
      draw("Mixed writing with an insertion caret");
      verify(test::caretRowMatches(os.screen(), size, "国", "𬺓W"),
             size == 1 ? "24 px caret gap" : size == 2 ? "48 px caret gap" : "72 px caret gap");
      os.key(PM_RIGHT);
      draw("Move caret across supplementary character");
      verify(test::caretRowMatches(os.screen(), size, "国𬺓", "W"), "Restore glyph after caret moved");
      os.key(PM_EXTEND | PM_LEFT);
      draw("Extend selection over supplementary glyph");
      verify(test::reverseSelectionMatches(os.screen(), size, true), "Black selection with white glyph");
      os.key(PM_ESCAPE);
      draw("Cancel reverse selection");
      verify(test::caretRowMatches(os.screen(), size, "国", "𬺓W"), "Deselect restores original strokes");
      os.key(PM_SIZE);
    }
  }
  {
    setPreference("textScale", "2");
    std::string large(1024 * 1024 - 32 - Editor::UndoLimit, 'A');
    for (size_t i = 79; i < large.size(); i += 80)
      large[i] = '\n';
    bool seeded = files.write("/large.txt", large);
    std::string().swap(large);
    System os(files, module);
    std::string clip(Editor::UndoLimit, 'B');
    for (size_t i = 79; i < clip.size(); i += 80)
      clip[i] = '\n';
    seeded &= files.write("/clip.txt", clip);
    std::string().swap(clip);
    os.commitText("/clip.txt");
    os.key(PM_ENTER);
    os.key(PM_SELECT_ALL);
    os.key(PM_COPY);
    os.key(PM_ESCAPE);
    os.key(PM_ESCAPE);
    os.commitText("/large.txt");
    os.key(PM_ENTER);
    os.key(PM_PASTE);
    for (unsigned cycle = 0; cycle < 4; ++cycle) {
      os.key(PM_UNDO);
      os.key(PM_REDO);
    }
    os.key(PM_SAVE);
    {
      std::string saved;
      verify(files.read("/large.txt", saved) && saved.size() == 1024 * 1024 - 32 &&
                 saved.front() == 'B' && saved[Editor::UndoLimit] == 'A',
             "64 KiB clipboard and undo in near-limit document");
    }
    os.key(PM_SELECT_ALL);
    os.key(PM_CUT);
    verify(os.status() == "Select a smaller range", "Oversized cut rejected");
    os.key(PM_ESCAPE);
    os.key(PM_DOC_HOME);
    for (char c : std::string("nihao"))
      os.key(c);
    os.paint(true);
    verify(seeded && os.textScale() == 2 && std::string(os.pageName()) == "TXT" && !os.ime().candidates().empty() &&
               fold_panel_update(os.screen().data(), nullptr, true, esp_timer_get_time()),
           "Near-limit document, candidates and display");
    heapSample("long-document");
    verify(radioScan(), "Start Wi-Fi with long document and candidate bar");
    RadioUpdate scan;
    auto timeout = radioMillis() + 12000;
    do {
      vTaskDelay(pdMS_TO_TICKS(25));
      scan = radioPoll();
    } while (scan.type == RadioEvent::None && radioMillis() < timeout);
    verify(scan.type == RadioEvent::Scan, "Wi-Fi scan completed while editing");
    heapSample("long-document-wifi");
  }
  {
    setPreference("textScale", "2");
    std::string sample;
    for (int i = 0; i < 36; ++i)
      sample += "会议记录 𬺓 Fold 混排 阅读阅读阅读阅读阅读阅读阅读阅读阅读阅读阅读阅读阅读\n";
    verify(files.write("/mixed.txt", sample), "Benchmark fixture");
    System os(files, module);
    Presenter presenter;
    auto draw = [&](const char* name, auto edit) {
      ESP_LOGI("bench", "case=%s", name);
      auto timestamp = esp_timer_get_time();
      edit();
      os.tick();
      presenter.poll(os, timestamp, true);
      while (presenter.busy()) {
        vTaskDelay(1);
        os.tick();
        presenter.poll(os, esp_timer_get_time(), false);
      }
      return !presenter.failed();
    };
    bool drawn = draw("open", [&] {
      os.commitText("/mixed.txt");
      os.key(PM_ENTER);
      os.key(PM_PAGE_DOWN);
      os.key(PM_PAGE_DOWN);
    });
    for (int trial = 0; drawn && trial < 12; ++trial) {
      for (const char* code : {"nihao", "hh", "zenmy", "zenmeyagn"}) {
        drawn &= draw(code, [&] {
          int64_t start = esp_timer_get_time();
          for (char c : std::string_view(code)) os.key(c);
          auto count = os.ime().candidateCount();
          for (size_t i = 0; i < std::min(count, Pinyin::PageSize); ++i) os.ime().candidate(i);
          ESP_LOGI("ime_bench", "%s ready=%lld us count=%u", code,
                   esp_timer_get_time() - start, unsigned(count));
        });
        drawn &= draw("cancel", [&] { os.key(PM_ESCAPE); });
      }
    }
    for (int i = 0; drawn && i < 12; ++i) {
      drawn = draw("insert", [&] { os.commitText("界"); }) &&
              draw("delete", [&] { os.key(PM_BACKSPACE); }) &&
              draw("split", [&] { os.key(PM_ENTER); }) &&
              draw("join", [&] { os.key(PM_BACKSPACE); });
      if (!drawn)
        break;
      for (char c : std::string("nihao"))
        os.key(c);
      drawn = draw("preedit", [] {}) && draw("commit", [&] { os.key(' '); }) &&
              draw("remove_word", [&] {
                os.key(PM_BACKSPACE);
                os.key(PM_BACKSPACE);
              });
    }
    if (drawn) {
      drawn = draw("ink", [&] { os.commitText("目"); }) &&
              draw("erase", [&] { os.key(PM_BACKSPACE); });
    }
    std::string actual;
    os.key(PM_SAVE);
    verify(drawn && os.textScale() == 2 && files.read("/mixed.txt", actual) && actual == sample,
           "48 px benchmark document restored");
  }
  {
    System os(files, module);
    SerialInput input([&](int key) { os.key(key); },
                      [&](std::string_view text) { os.commitText(text); });
    files.write("/burst.txt", "");
    os.commitText("/burst.txt");
    os.key(PM_ENTER);
    Presenter burst;
    burst.poll(os, esp_timer_get_time(), false);
    while (burst.busy()) {
      vTaskDelay(1);
      burst.poll(os, esp_timer_get_time(), false);
    }
    ESP_LOGI("acceptance", "Burst ready");
    bool end = false;
    unsigned events = 0, duringScan = 0;
    size_t peak = 0;
    auto limit = esp_timer_get_time() + 45000000;
    while ((!end || burst.busy() || os.dirty) && esp_timer_get_time() < limit) {
      auto batch = readUartBatch([&](uint8_t byte, int64_t t) {
        if (byte == 0x1d)
          end = true;
        else if (byte != 0x1e) {
          // Timestamp the actual inserting / selecting byte when its UART batch
          // was received. An optional host separator can arrive in a later batch.
          if ((byte >= 'A' && byte <= 'D') || byte == ' ' || byte == '1') {
            ++events;
            duringScan += burst.busy();
            ESP_LOGI("burst", "event=%u received=%lld", events, t);
          }
          input.byte(byte, t / 1000);
        }
      });
      peak = std::max(peak, batch.bytes);
      input.poll(batch.received / 1000);
      os.tick();
      auto previous = burst.published();
      burst.poll(os, batch.received, batch.bytes != 0);
      if (burst.published() != previous)
        ESP_LOGI("burst", "frame_upto=%u", events);
      if (burst.failed())
        break;
    }
    vTaskDelay(pdMS_TO_TICKS(3200));
    burst.poll(os, esp_timer_get_time(), false);
    verify(!fold_panel_needs_settle() && !burst.busy(), "200 inputs then idle without a cleanup");
    std::string expected, actual;
    for (int i = 0; i < 100; ++i)
      expected += char('A' + i % 4);
    const char* words[] = {"你好", "重庆", "西安"};
    for (int i = 0; i < 100; ++i)
      expected += words[i % 3];
    os.key(PM_SAVE);
    ESP_LOGI("burst", "events=%u while_busy=%u peak_batch=%u", events, duringScan, unsigned(peak));
    verify(end && events == 200 && duringScan && !burst.busy() && !burst.failed() &&
               files.read("/burst.txt", actual) && expected == actual,
           "200 sustained UART targets");
  }
  {
    System os(files, module);
    SerialInput input([&](int key) { os.key(key); },
                      [&](std::string_view text) { os.commitText(text); });
    Pinyin oracle(files);
    std::string expected;
    for (char k : std::string("shi="))
      oracle.key(k, expected);
    if (oracle.candidates().size() > 6 && oracle.first() == 5)
      expected = oracle.candidates()[6];
    ESP_LOGI("acceptance", "UART acceptance ready");
    Presenter presenter;
    size_t peakBacklog = 0;
    bool finished = false;
    auto deadline = esp_timer_get_time() + 45000000;
    while ((!finished || presenter.busy() || os.dirty) && esp_timer_get_time() < deadline) {
      size_t available = 0;
      uart_get_buffered_data_len(UART_NUM_0, &available);
      peakBacklog = std::max(peakBacklog, available);
      uint8_t bytes[256];
      int n = uart_read_bytes(UART_NUM_0, bytes, sizeof(bytes), pdMS_TO_TICKS(15));
      auto received = esp_timer_get_time();
      for (int i = 0; i < n; ++i) {
        if (bytes[i] == 0x1d)
          finished = true;
        else
          input.byte(bytes[i], received / 1000);
      }
      input.poll(received / 1000);
      os.tick();
      presenter.poll(os, received, n > 0);
      if (presenter.failed()) {
        ok = false;
        break;
      }
    }
    std::string data;
    ESP_LOGI("acceptance", "Peak observed UART backlog %u bytes", (unsigned)peakBacklog);
    verify(finished && !presenter.busy() && !expected.empty() && files.read("/usb.md", data) &&
               data == "你好重庆西安𬺓怎么样怎么样怎么呀" + expected,
           "USB writing during A2");
    verify(files.read("/应用便笺.txt", data) && data == "重庆𬺓你好怎么样", "USB to Xtensa ELF");
    verify(files.read("/sys/tasks.txt", data) && data.find("怎么样|") != data.npos, "USB task entry");
  }
  {
    const std::string todo = "- [x] 发送会议纪要𬺓\r\n";
    const std::string bom = "\xef\xbb\xbf";
    verify(files.write("/a.md", bom + todo + "保留") && files.write("/b.md", "目标\n"),
           "Editing fixtures");
    System os(files, module);
    SerialInput input([&](int k) { os.key(k); }, [&](std::string_view text) { os.commitText(text); });
    Presenter presenter;
    bool done = false;
    ESP_LOGI("acceptance", "Keyboard acceptance ready");
    auto limit = esp_timer_get_time() + 30000000;
    while ((!done || presenter.busy() || os.dirty) && esp_timer_get_time() < limit) {
      auto batch = readUartBatch([&](uint8_t byte, int64_t time) {
        if (byte == 0x1d) done = true;
        else input.byte(byte, time / 1000);
      });
      input.poll(batch.received / 1000);
      os.tick();
      presenter.poll(os, batch.received, batch.bytes != 0);
      if (presenter.failed()) break;
    }
    std::string saved;
    verify(done && !presenter.failed() && files.read("/a.md", saved) && saved == bom + "保留",
           "Framed Shift-Down cut preserves BOM and Markdown source");
    verify(files.read("/b.md", saved) && saved == "目标\n" + todo + "怎么样AI会议𬺓",
           "Cross-document paste, mark, cancel, replace, undo, redo and UTF-8");
  }
  // Reopen the decoder on the actual FAT volume with a fresh object.
  auto spell = [](Pinyin& ime, const char* keys) {
    ime.reset();
    std::string commit;
    for (char k : std::string_view(keys)) ime.key(k, commit);
  };
  {
    Pinyin ime(files);
    std::string commit;
    for (int attempt = 1; attempt <= 2; ++attempt) {
      spell(ime, "zenmeya");
      const auto& choices = ime.candidates();
      auto end = choices.begin() + std::min(choices.size(), Pinyin::PageSize);
      auto choice = std::find(choices.begin(), end, "怎么样");
      bool available = choice != end && choices.front() == "怎么呀";
      verify(available, attempt == 1 ? "Literal default and common completion on page one"
                                     : "One correction choice retains literal default");
      if (available) ime.key('1' + int(choice - choices.begin()), commit);
    }
    spell(ime, "zenmeya");
    verify(!ime.candidates().empty() && ime.candidates()[0] == "怎么样", "Repeated completion promoted");
    ime.serviceLearning(UINT64_MAX, true);
  }
  {
    Pinyin ime(files);
    spell(ime, "zenmeya");
    verify(!ime.candidates().empty() && ime.candidates()[0] == "怎么样", "Learned completion reopened from FAT");
    spell(ime, "hh");
    verify(!ime.candidates().empty() && ime.candidates()[0] == "很好", "Prior independent initials preference retained");
  }
  ESP_LOGI("acceptance", "Minimum internal heap: %u bytes",
           unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
  if (ok && nvs_open("FoldTest", NVS_READWRITE, &resume) == ESP_OK) {
    bool ready = nvs_set_u32(resume, "imeReboot", fixture) == ESP_OK && nvs_commit(resume) == ESP_OK;
    nvs_close(resume);
    if (ready) {
      ESP_LOGI("acceptance", "Restarting for persisted learning check");
      esp_restart();
    }
  }
  ok = false;
  verify(clearFixture(files, "/") && resetPreferences(), "Fixture cleanup");
  ESP_LOGI("acceptance", "RESULT %s", ok ? "PASS" : "FAIL");
}
