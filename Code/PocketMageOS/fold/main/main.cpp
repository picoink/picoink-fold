#include "fold_input.h"
#include "locale_zh.h"
#include "panel.h"
#include "system.h"
extern "C" {
#include "demo_keys.h"
#include "esp_elf.h"
}
#include <sys/stat.h>

#include <cstdio>
#include <cstring>

#include "driver/uart.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "nvs_flash.h"
using namespace fold;
namespace {
class DeviceModule final : public Module {
  esp_elf_t elf_{};
  bool ready_ = false;

 public:
  bool open(const std::string& path, std::string& error) override {
    close();
    struct stat file;
    if (stat(path.c_str(), &file) || file.st_size < 52 || file.st_size > 2 * 1024 * 1024) {
      error = "Invalid ELF image size";
      return false;
    }
    std::vector<uint8_t> image(file.st_size);
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
      error = "Cannot read installed ELF";
      return false;
    }
    bool ok = fread(image.data(), 1, image.size(), f) == image.size();
    fclose(f);
    if (!ok || memcmp(image.data(), "\177ELF\1\1", 6) || image[18] != 94 || image[19] != 0) {
      error = "Expected a little-endian Xtensa ELF";
      return false;
    }
    ready_ = esp_elf_init(&elf_) == 0;
    if (!ready_ || esp_elf_relocate(&elf_, image.data(), image.size()) != 0) {
      close();
      error = "ELF relocation failed";
      return false;
    }
    return true;
  }
  int call(pm_fold_call& call) override {
    char* args[] = {reinterpret_cast<char*>(&call), nullptr};
    call.result = -1;
    const int status = esp_elf_request(&elf_, 0, 1, args);
    return status == 0 ? call.result : status;
  }
  void close() override {
    if (ready_)
      esp_elf_deinit(&elf_);
    ready_ = false;
  }
};
bool erased(const esp_partition_t* partition) {
  uint8_t block[1024];
  for (size_t offset = 0; offset < partition->size; offset += sizeof block) {
    if (esp_partition_read(partition, offset, block, sizeof block) != ESP_OK)
      return false;
    for (auto byte : block)
      if (byte != 0xff)
        return false;
  }
  return true;
}
bool mountFiles() {
  const auto* partition =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, "storage");
  if (!partition)
    return false;
  esp_vfs_fat_mount_config_t config{};
  config.format_if_mount_failed = erased(partition);
  config.max_files = 8;
  config.allocation_unit_size = 4096;
  static wl_handle_t handle = WL_INVALID_HANDLE;
  return esp_vfs_fat_spiflash_mount_rw_wl("/storage", "storage", &config, &handle) == ESP_OK;
}
}
extern "C" void app_main() {
  setenv("TZ", "UTC", 1);
  tzset();
  ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, 16384, 0, 0, nullptr, 0));
  fold_panel_init();
  if (nvs_flash_init() != ESP_OK || !mountFiles()) {
    Canvas error;
    bool zh = preference("language") != "en";
    error.text(56, 130, localized("Storage unavailable", zh), 2);
    error.text(56, 220, localized("Check the Fold partition table and existing volume.", zh));
    fold_panel_update(error.data(), true);
    ESP_LOGE("fold", "Storage mount failed");
    return;
  }
  kd1_keys_init();
  Store volume("/storage");
  DeviceModule module;
  System os(volume, module);
  SerialInput decoder([&](int k) { os.key(k); },
                      [&](std::string_view text) { os.commitText(text); });
  const char* lastPage = nullptr;
  int64_t lastInput = esp_timer_get_time(), retryAt = 0;
  for (;;) {
    uint8_t chunk[512];
    int n = uart_read_bytes(UART_NUM_0, chunk, 1, pdMS_TO_TICKS(15));
    uint64_t now = esp_timer_get_time() / 1000;
    if (n > 0) {
      lastInput = esp_timer_get_time();
      // Consume the current backlog as one editing batch. Bytes arriving
      // during the panel scan stay in UART0's interrupt-driven ring.
      size_t backlog = 0;
      uart_get_buffered_data_len(UART_NUM_0, &backlog);
      for (;;) {
        for (int i = 0; i < n; ++i)
          decoder.byte(chunk[i], now);
        if (!backlog)
          break;
        n = uart_read_bytes(UART_NUM_0, chunk, std::min(backlog, sizeof chunk), 0);
        if (n <= 0)
          break;
        backlog -= n;
      }
    }
    decoder.poll(now);
    Kd1KeyPress press;
    while (kd1_take_key(&press)) {
      lastInput = esp_timer_get_time();
      os.key(press.key == KD1_KEY_CENTER ? PM_REFRESH
             : press.key == KD1_KEY_LEFT ? PM_LEFT
                                         : PM_RIGHT);
    }
    os.tick();
    if (os.pageName() != lastPage) {
      lastPage = os.pageName();
      ESP_LOGI("fold", "Page %s", lastPage);
    }
    size_t pending = 0;
    uart_get_buffered_data_len(UART_NUM_0, &pending);
    bool idle =
        fold_panel_partials() >= 30 && !pending && esp_timer_get_time() - lastInput >= 2000000;
    if (!os.dirty && !os.refresh && !idle && !retryAt)
      continue;
    if (retryAt && esp_timer_get_time() < retryAt)
      continue;
    os.paint();
    bool ok = fold_panel_update(os.screen().data(), os.refresh || idle || retryAt != 0);
    os.refresh = false;
    retryAt = ok ? 0 : esp_timer_get_time() + 250000;
  }
}
