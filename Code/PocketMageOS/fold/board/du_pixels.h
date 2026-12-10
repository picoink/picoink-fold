#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// A set source bit denotes ink. Each ED060KD1 DU byte contains the new
// four-bit gray level in the high nibble and the previous level in the low.
static inline uint32_t fold_du_levels(unsigned four_pixels) {
  static const uint32_t levels[16] = {0x0f0f0f0f, 0x000f0f0f, 0x0f000f0f, 0x00000f0f,
                                      0x0f0f000f, 0x000f000f, 0x0f00000f, 0x0000000f,
                                      0x0f0f0f00, 0x000f0f00, 0x0f000f00, 0x00000f00,
                                      0x0f0f0000, 0x000f0000, 0x0f000000, 0x00000000};
  return levels[four_pixels];
}
static inline bool fold_du_row(const uint8_t* image, const uint8_t* shown, uint32_t* out,
                               size_t bytes) {
  if (!memcmp(image, shown, bytes))
    return false;
  for (size_t i = 0; i < bytes; ++i) {
    unsigned next = image[i], prev = shown[i];
    *out++ = (fold_du_levels(next >> 4) << 4) | fold_du_levels(prev >> 4);
    *out++ = (fold_du_levels(next & 15) << 4) | fold_du_levels(prev & 15);
  }
  return true;
}
