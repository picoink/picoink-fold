#include "du_pixels.h"

int main() {
  for (unsigned old = 0; old < 256; ++old) {
    for (unsigned next = 0; next < 256; ++next) {
      uint8_t a = old, b = next;
      uint32_t words[2] = {};
      if (fold_du_row(&b, &a, words, 1) != (a != b))
        return 1;
      if (a == b)
        continue;
      const auto *pixels = reinterpret_cast<const uint8_t *>(words);
      for (int x = 0; x < 8; ++x) {
        int mask = 128 >> x;
        if (pixels[x] != ((old & mask ? 0 : 15) | (next & mask ? 0 : 240)))
          return 1;
      }
    }
  }
}
