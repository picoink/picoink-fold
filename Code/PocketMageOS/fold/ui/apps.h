#pragma once
#include "elf_app_manifest.h"
#include "fold_display.h"
#include "fold_store.h"
#include "platform.h"
namespace fold {
class Apps {
 public:
  Apps(Store& volume, Module& module, Canvas& canvas);
  ~Apps();
  std::string name(int slot);
  std::string icon(int slot);
  bool install(int slot, const std::string& archive, std::string& message);
  bool installBytes(int slot, std::string_view tar, std::string& message);
  bool uninstall(int slot);
  bool launch(int slot, std::string& message);
  bool running() const {
    return active_;
  }
  bool event(int event, int key = 0, std::string_view text = {});
  bool textFocused() const {
    return active_ && focus_;
  }
  void stop();

 private:
  Store& volume_;
  Module& module_;
  Canvas& canvas_;
  pm_fold_api api_;
  ElfAppManifest manifest_{};
  std::string image_;
  bool focus_ = false;
  bool active_ = false;
  std::string bank(int slot);
};
}
