// Compare the firmware's cheap first-page path against exhaustive decoding.
#include "pinyin.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <unistd.h>

using namespace fold;
int main() {
  char dir[] = "/tmp/fold-pinyin-pages-XXXXXX";
  if (!mkdtemp(dir)) return 1;
  bool ok = true;
  {
    Store store(dir);
    store.mkdir("/sys");
    Pinyin visible(store), exhaustive(store);
    auto check = [&](const std::string& code) {
      visible.reset();
      exhaustive.reset();
      std::string commit;
      for (char k : code) {
        visible.key(k, commit);
        exhaustive.key(k, commit);
      }
      const auto& expected = exhaustive.candidates();
      if (visible.candidateCount() != expected.size()) return false;
      // Compare the first item of the next page as well as every item shown.
      for (size_t i = 0; i < std::min(expected.size(), Pinyin::PageSize + 1); ++i)
        if (visible.candidate(i) != expected[i]) return false;
      return true;
    };
    for (char a = 'a'; a <= 'z'; ++a) {
      if (!check({a})) ok = false;
      for (char b = 'a'; b <= 'z'; ++b) {
        if (!check({a,b})) {
          std::fprintf(stderr, "Incorrect cached page for %c%c\n", a, b);
          ok = false;
        }
      }
    }
    for (const std::string code : {"hh", "zmy", "nihao", "zenmeya", "zenmy"}) {
      for (int key : {'2', '1', '2', '5'}) {
        if (!check(code)) ok = false;
        std::string a, b;
        visible.key(key, a);
        exhaustive.key(key, b);
        if (a != b) ok = false;
      }
    }
  }
  std::filesystem::remove_all(dir);
  return ok ? 0 : 1;
}
