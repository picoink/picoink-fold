#include <cstdio>

#include "esp_random.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "platform.h"
namespace fold {
#ifdef FOLD_DEVICE_ACCEPTANCE
static constexpr auto PrefNamespace = "FoldTest";
#else
static constexpr auto PrefNamespace = "PocketMageFold";
#endif
std::string preference(const char* key) {
  nvs_handle_t h;
  if (nvs_open(PrefNamespace, NVS_READONLY, &h) != ESP_OK)
    return {};
  size_t size = 0;
  std::string out;
  if (nvs_get_str(h, key, nullptr, &size) == ESP_OK && size > 0 && size <= 1024) {
    out.resize(size);
    if (nvs_get_str(h, key, out.data(), &size) == ESP_OK)
      out.resize(size - 1);
    else
      out.clear();
  }
  nvs_close(h);
  return out;
}
bool setPreference(const char* key, const std::string& value) {
  nvs_handle_t h;
  if (nvs_open(PrefNamespace, NVS_READWRITE, &h) != ESP_OK)
    return false;
  bool ok = nvs_set_str(h, key, value.c_str()) == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  return ok;
}
static std::string hex(const unsigned char* bytes, size_t count) {
  std::string out;
  constexpr char digits[] = "0123456789abcdef";
  for (size_t i = 0; i < count; ++i) {
    out += digits[bytes[i] >> 4];
    out += digits[bytes[i] & 15];
  }
  return out;
}
std::string newSalt() {
  uint8_t bytes[16];
  esp_fill_random(bytes, sizeof bytes);
  return hex(bytes, sizeof bytes);
}
std::string sha256(const std::string& value) {
  uint8_t digest[32];
  if (mbedtls_sha256(reinterpret_cast<const uint8_t*>(value.data()), value.size(), digest, 0) != 0)
    return {};
  return hex(digest, sizeof digest);
}
}
