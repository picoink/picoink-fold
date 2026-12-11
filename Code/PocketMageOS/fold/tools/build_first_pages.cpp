// Host-only asset generator. Use the firmware decoder so cached pages share
// its segmentation, scoring and tie breaks, including composed sentences.
#include "pinyin.h"
#include <iostream>

namespace fold { uint64_t radioMillis() { return 0; } }
int main(int argc, char** argv) {
  if (argc != 2) return 1;
  fold::Store empty(argv[1]);
  fold::Pinyin ime(empty);
  std::string spelling, commit;
  while (std::getline(std::cin, spelling)) {
    ime.reset();
    for (char key : spelling) ime.key(key, commit);
    const auto& words = ime.candidates();
    std::cout << spelling << '\t' << words.size();
    for (size_t i = 0; i < std::min(ime.PageSize, words.size()); ++i)
      std::cout << '\t' << int(ime.directChoice(i)) << words[i];
    std::cout << '\n';
  }
}
