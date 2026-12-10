#include "host.h"
#include <array>
#include <dlfcn.h>
#include <memory>
#include <random>
#ifdef __APPLE__
#include <CommonCrypto/CommonDigest.h>
#else
#include <openssl/sha.h>
#endif
namespace fold {
static std::unique_ptr<Store> prefs;
void openPreferences(const std::string &path) {
  prefs = std::make_unique<Store>(path);
}
std::string preference(const char *key) {
  std::string out;
  prefs->read(std::string("/") + key, out, 1024);
  return out;
}
bool setPreference(const char *key, const std::string &s) {
  return prefs->write(std::string("/") + key, s);
}
static std::string hex(const uint8_t *p, size_t size) {
  std::string s;
  constexpr char digits[] = "0123456789abcdef";
  for (size_t i = 0; i < size; ++i) {
    s += digits[p[i] >> 4];
    s += digits[p[i] & 15];
  }
  return s;
}
std::string newSalt() {
  std::random_device rng;
  uint8_t bytes[16];
  for (auto &b : bytes)
    b = uint8_t(rng());
  return hex(bytes, sizeof bytes);
}
std::string sha256(const std::string &value) {
  uint8_t digest[32];
#ifdef __APPLE__
  CC_SHA256(value.data(), value.size(), digest);
#else
  SHA256(reinterpret_cast<const unsigned char *>(value.data()), value.size(),
         digest);
#endif
  return hex(digest, sizeof digest);
}
bool DesktopModule::open(const std::string &path, std::string &error) {
  close();
  library_ = dlopen(path.c_str(), RTLD_LOCAL | RTLD_NOW);
  if (!library_) {
    error = dlerror();
    return false;
  }
  entry_ = reinterpret_cast<decltype(entry_)>(dlsym(library_, "app_main"));
  if (!entry_) {
    error = "Module is missing app_main";
    close();
    return false;
  }
  return true;
}
int DesktopModule::call(pm_fold_call &event) {
  char *args[] = {reinterpret_cast<char *>(&event), nullptr};
  return entry_ ? entry_(1, args) : -1;
}
void DesktopModule::close() {
  entry_ = nullptr;
  if (library_)
    dlclose(library_);
  library_ = nullptr;
}
} // namespace fold
