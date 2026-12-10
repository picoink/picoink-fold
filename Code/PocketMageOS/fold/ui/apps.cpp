#include "apps.h"

#include <array>
#include <cstring>
#include <map>
namespace fold {
#ifdef ESP_PLATFORM
static constexpr const char* Binary = "main.app.elf";
#else
static constexpr const char* Binary = "main.app.module";
#endif
Apps::Apps(Store& volume, Module& module, Canvas& canvas)
    : volume_(volume),
      module_(module),
      canvas_(canvas),
      api_{PM_FOLD_ABI,
           Width,
           Height,
           this,
           [](void* p, int x, int y, const char* s, int scale) {
             if (s)
               static_cast<Apps*>(p)->canvas_.text(x, y, s, scale);
           },
           [](void* p, int x, int y, int w, int h, int ink) {
             static_cast<Apps*>(p)->canvas_.rect(x, y, w, h, ink);
           },
           [](void* p, const char* path, void* dst, unsigned cap) {
             std::string data;
             if (!path || !dst || !static_cast<Apps*>(p)->volume_.read(path, data, cap))
               return -1;
             memcpy(dst, data.data(), data.size());
             return int(data.size());
           },
           [](void* p, const char* path, const void* src, unsigned len) {
             if (!path || !src || len > 1024 * 1024)
               return -1;
             return static_cast<Apps*>(p)->volume_.write(path, {static_cast<const char*>(src), len})
                        ? int(len)
                        : -1;
           },
           [](const char* text, unsigned length, int scale) {
             return text ? Canvas::measure(std::string_view(text, length), scale) : 0;
           },
           [](void* p, int focused) { static_cast<Apps*>(p)->focus_ = focused != 0; }} {}
Apps::~Apps() {
  stop();
}
static std::string slotDir(int slot) {
  return "/apps/slot" + std::to_string(slot);
}
std::string Apps::bank(int slot) {
  std::string selected;
  const auto dir = slotDir(slot);
  if (!volume_.read(dir + "/active", selected, 1) || (selected != "a" && selected != "b"))
    return {};
  return dir + "/" + selected;
}
std::string Apps::name(int slot) {
  std::string dir = bank(slot), data;
  ElfAppManifest manifest{};
  if (!dir.empty() && volume_.read(dir + "/app.properties", data, 1024))
    elfManifestParse(data.data(), data.size(), manifest, true);
  return manifest.name;
}
std::string Apps::icon(int slot) {
  std::string dir = bank(slot), data;
  if (!dir.empty())
    volume_.read(dir + "/icon.bin", data, 200);
  return data;
}

static bool octal(const char* field, size_t len, size_t& value) {
  value = 0;
  size_t i = 0;
  while (i < len && field[i] == ' ')
    ++i;
  for (; i < len && field[i] >= '0' && field[i] <= '7'; ++i)
    value = value * 8 + (field[i] - '0');
  for (; i < len; ++i)
    if (field[i] != ' ' && field[i] != 0)
      return false;
  return true;
}
static int foldManifest(const std::string& data, ElfAppManifest& manifest) {
  if (data.size() > 1024 || !elfManifestParse(data.data(), data.size(), manifest, true) ||
      !manifest.name[0])
    return false;
  bool current = false;
  for (size_t pos = 0; pos < data.size();) {
    auto nl = data.find('\n', pos);
    auto line = data.substr(pos, nl - pos);
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (line.rfind("abi=", 0) == 0) {
      if (current || line != "abi=" + std::to_string(PM_FOLD_ABI))
        return 0;
      current = true;
    }
    if (nl == data.npos)
      break;
    pos = nl + 1;
  }
  return current ? PM_FOLD_ABI : 0;
}
bool Apps::install(int slot, const std::string& archive, std::string& msg) {
  std::string tar;
  if (slot < 1 || slot > 4 || !volume_.read(archive, tar, 2 * 1024 * 1024)) {
    msg = "Cannot read application package";
    return false;
  }
  return installBytes(slot, tar, msg);
}
bool Apps::installBytes(int slot, std::string_view tar, std::string& msg) {
  if (slot < 1 || slot > 4)
    return false;
  std::map<std::string, std::string_view> files;
  msg = "Invalid application archive";
  for (size_t offset = 0; offset + 512 <= tar.size();) {
    const char* head = tar.data() + offset;
    if (!head[0])
      break;
    size_t size = 0, checksum = 0, sum = 0;
    for (unsigned i = 0; i < 512; ++i)
      sum += i >= 148 && i < 156 ? 32 : (unsigned char)head[i];
    if (!octal(head + 148, 8, checksum) || sum != checksum || !octal(head + 124, 12, size))
      return false;
    offset += 512;
    if (size > tar.size() - offset)
      return false;
    std::string name(head, strnlen(head, 100));
    if (name == Binary || name == "app.properties" || name == "icon.bin") {
      if ((head[156] && head[156] != '0') ||
          !files.emplace(name, std::string_view(tar).substr(offset, size)).second)
        return false;
    }
    offset += (size + 511) / 512 * 512;
  }
  ElfAppManifest manifest{};
  if (!files.count("app.properties") || files["app.properties"].size() > 1024 ||
      !foldManifest(std::string(files["app.properties"]), manifest)) {
    msg = "Incompatible application. Rebuild with the current Fold SDK.";
    return false;
  }
  if (!files.count(Binary)) {
    msg = std::string("Package is missing ") + Binary;
    return false;
  }
  if (files.count("icon.bin") && files["icon.bin"].size() != 200)
    return false;
  const auto dir = slotDir(slot);
  std::string select = bank(slot) == dir + "/a" ? "b" : "a";
  const auto dest = dir + "/" + select;
  msg = "Cannot install package";
  if (!volume_.mkdir(dir) || !volume_.mkdir(dest))
    return false;
  for (const auto& item : files)
    if (!volume_.write(dest + "/" + item.first, std::string(item.second)))
      return false;
  if (!files.count("icon.bin"))
    volume_.remove(dest + "/icon.bin");
  if (!volume_.write(dir + "/active", select))
    return false;
  msg = "Installed " + std::string(manifest.name);
  return true;
}
bool Apps::uninstall(int slot) {
  if (!volume_.remove(slotDir(slot) + "/active"))
    return false;
  for (auto b : {"/a/", "/b/"})
    for (auto file : {Binary, "icon.bin", "app.properties"})
      volume_.remove(slotDir(slot) + b + file);
  return true;
}
bool Apps::launch(int slot, std::string& msg) {
  stop();
  std::string dir = bank(slot), data;
  if (dir.empty()) {
    msg = "Slot is empty";
    return false;
  }
  api_.abi = volume_.read(dir + "/app.properties", data, 1024) ? foldManifest(data, manifest_) : 0;
  if (!api_.abi) {
    msg = "Incompatible application. Rebuild with the current Fold SDK.";
    return false;
  }
  image_ = dir + "/" + Binary;
  auto physical = volume_.resolve(image_);
  if (physical.empty() || !module_.open(physical, msg))
    return false;
  focus_ = false;
  active_ = true;
  if (!event(PM_FOLD_OPEN)) {
    msg = "Application exited during startup";
    return false;
  }
  return true;
}
bool Apps::event(int e, int key, std::string_view text) {
  if (!active_)
    return false;
  pm_fold_call call{
      &api_, manifest_.name, image_.c_str(),       manifest_.version, manifest_.author, e, key,
      -1,    text.data(),    unsigned(text.size())};
  if (module_.call(call) != 0)
    stop();
  return active_;
}
void Apps::stop() {
  if (!active_)
    return;
  active_ = false;
  pm_fold_call call{&api_,
                    manifest_.name,
                    image_.c_str(),
                    manifest_.version,
                    manifest_.author,
                    PM_FOLD_CLOSE,
                    0,
                    -1,
                    nullptr,
                    0};
  module_.call(call);
  module_.close();
}
}
