#include "fold_input.h"
#include "locale_zh.h"
#include "panel.h"
#include "presenter.h"
#include "sdkconfig.h"
#include "system.h"
#include "uart_batch.h"
extern "C" {
#ifndef CONFIG_FOLD_ORIGINAL_V7
#include "demo_keys.h"
#endif
#include "esp_elf.h"
}
#include <sys/stat.h>

#include <cstdio>
#include <cstring>

#include "driver/uart.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_pthread.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "nvs_flash.h"
using namespace fold;
#ifdef FOLD_DEVICE_ACCEPTANCE
void deviceAcceptance(Module& module);
#endif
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
#ifndef CONFIG_FOLD_ORIGINAL_V7
bool pollBoardKeys(System& os) {
  bool input = false;
  Kd1KeyPress press;
  while (kd1_take_key(&press)) {
    input = true;
    if (press.key == KD1_KEY_LEFT)
      os.key(PM_LEFT);
    else if (press.key == KD1_KEY_RIGHT)
      os.key(PM_RIGHT);
    else if (press.key == KD1_KEY_CENTER)
      os.key(PM_REFRESH);
  }
  return input;
}
#else
bool pollBoardKeys(System&) { return false; }
#endif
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
    fold_panel_update(error.data(), nullptr, true, esp_timer_get_time());
    ESP_LOGE("fold", "Storage mount failed");
    return;
  }
#ifndef CONFIG_FOLD_ORIGINAL_V7
  kd1_keys_init();
#endif
  auto writer = esp_pthread_get_default_config();
  writer.thread_name = "ime-save";
  writer.prio = 1;
  writer.pin_to_core = 1;
  writer.stack_size = 6144;
  ESP_ERROR_CHECK(esp_pthread_set_cfg(&writer));
  Store volume("/storage");
  DeviceModule module;
#ifdef FOLD_DEVICE_ACCEPTANCE
  deviceAcceptance(module);
  return;
#endif
  System os(volume, module);
  Presenter presenter;
  SerialInput decoder([&](int k) { os.key(k); },
                      [&](std::string_view text) { os.commitText(text); });
  const char* lastPage = nullptr;
  for (;;) {
    auto batch = readUartBatch([&](uint8_t byte, int64_t t) { decoder.byte(byte, t / 1000); });
    decoder.poll(batch.received / 1000);
    bool boardInput = pollBoardKeys(os);
    os.tick();
    if (os.pageName() != lastPage) {
      lastPage = os.pageName();
      ESP_LOGI("fold", "Page %s, writing size %d px", lastPage, os.textScale() * 24);
    }
    presenter.poll(os, batch.received, boardInput || batch.bytes != 0);
  }
}
