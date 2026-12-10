#pragma once
#include "system.h"
#include <filesystem>
namespace fold {
void advanceRadio(uint64_t ms);
void simulateDrop();
void window(System &os, const std::filesystem::path &out);
void screenshot(const Canvas &frame, const std::filesystem::path &path);
void openPreferences(const std::string &path);
class DesktopModule final : public Module {
  void *library_ = nullptr;
  int (*entry_)(int, char **) = nullptr;

public:
  bool open(const std::string &, std::string &) override;
  int call(pm_fold_call &event) override;
  void close() override;
};
} // namespace fold
