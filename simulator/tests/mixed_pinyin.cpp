#include "pinyin.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <unistd.h>

using namespace fold;
int main() {
  char dir[] = "/tmp/fold-mixed-ime-XXXXXX";
  if (!mkdtemp(dir)) return 1;
  bool ok = true;
  {
    Store store(dir);
    Pinyin ime(store);
    auto words = [&](std::string_view keys) {
      ime.reset();
      std::string committed;
      for (char c : keys) ime.key(c, committed);
      return ime.candidates();
    };
    auto contains = [&](std::string_view keys, std::string_view word, bool expected) {
      const auto list = words(keys);
      if ((std::find(list.begin(), list.end(), word) != list.end()) != expected) {
        std::fprintf(stderr, "Unexpected match for %.*s -> %.*s\n", int(keys.size()), keys.data(),
                     int(word.size()), word.data());
        ok = false;
      }
    };
    contains("chsng", "长", true);
    contains("chabgtyan", "长团", true);
    contains("chpng", "长", false);
    contains("yagn", "样", true);
    contains("yaang", "样", true);
    contains("yangg", "样", true);
    contains("chaang", "长", true);
    contains("chhaang", "长", false);
    contains("lon", "龙", true);
    contains("zh'g", "中国", true);
    contains("z'enmy", "怎么样", false);
    for (auto entry : {std::array<const char*, 3>{"p", "普", "欧"},
                       {"pu", "普", "欧"}, {"pua", "普安", "欧安"}}) {
      const auto list = words(entry[0]);
      auto normal = std::find(list.begin(), list.end(), entry[1]);
      auto typo = std::find(list.begin(), list.end(), entry[2]);
      if (normal >= typo || typo == list.end()) {
        std::fprintf(stderr, "Short code lost normal-before-correction order: %s\n", entry[0]);
        ok = false;
      }
    }
  }
  std::filesystem::remove_all(dir);
  return ok ? 0 : 1;
}
