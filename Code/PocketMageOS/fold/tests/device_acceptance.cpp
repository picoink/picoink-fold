// Enabled only in the dedicated Fold acceptance build. Use the real board,
// FAT driver, display, and ELF loader in a fresh directory and NVS namespace.
#include <sys/stat.h>
#include <unistd.h>

#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "fold_input.h"
#include "nvs.h"
#include "panel.h"
#include "system.h"
namespace {
using namespace fold;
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
  snprintf(root, sizeof(root), "/storage/test-%08lx", (unsigned long)esp_random());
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
      os.paint(os.refresh);
      bool drawn = fold_panel_update(os.screen().data(), os.changedRows().data(), os.refresh, t);
      os.refresh = false;
      verify(drawn, test);
    };
    auto contents = [&](const char* path) {
      std::string value;
      files.read(path, value);
      return value;
    };
    draw("Welcome full A2");
    send("\r\r\rtasks\rnnihao");
    draw("Task form and candidate bar");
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
  }
  {
    System os(files, module);
    SerialInput input([&](int key) { os.key(key); },
                      [&](std::string_view text) { os.commitText(text); });
    ESP_LOGI("acceptance", "UART acceptance ready");
    bool finished = false;
    auto deadline = esp_timer_get_time() + 45000000;
    while (!finished && esp_timer_get_time() < deadline) {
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
      if (os.dirty || os.refresh) {
        os.paint(os.refresh);
        ok &= fold_panel_update(os.screen().data(), os.changedRows().data(), os.refresh, received);
        os.refresh = false;
      }
    }
    std::string data;
    verify(finished && files.read("/usb.md", data) && data == "你好重庆西安𬺓",
           "USB writing during A2");
    verify(files.read("/应用便笺.txt", data) && data == "重庆𬺓你好西安", "USB to Xtensa ELF");
    verify(files.read("/sys/tasks.txt", data) && data.find("重庆|") != data.npos, "USB task entry");
  }
  bool cleaned = clearFixture(files, "/") && resetPreferences();
  verify(cleaned, "Fixture cleanup");
  ESP_LOGI("acceptance", "Minimum internal heap: %u bytes",
           unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
  ESP_LOGI("acceptance", "RESULT %s", ok ? "PASS" : "FAIL");
}
