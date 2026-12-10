#include "a2_frame.h"

#include <stddef.h>
#include <string.h>

// Spread four MSB-first white bits across four consecutive low-nibble-first pixels.
static const uint16_t lanes[] = {
    0x0000, 0x1000, 0x0100, 0x1100, 0x0010, 0x1010, 0x0110, 0x1110,
    0x0001, 0x1001, 0x0101, 0x1101, 0x0011, 0x1011, 0x0111, 0x1111,
};

static bool encode(const uint8_t* target, const uint8_t* shown, uint8_t* out, size_t bytes) {
  if (shown && memcmp(target, shown, bytes) == 0)
    return false;
  unsigned changes = 0;
  for (size_t i = 0; i < bytes; ++i) {
    unsigned old = shown ? shown[i] : 0;
    changes |= old ^ target[i];
    unsigned old_white = old ^ 255, new_white = target[i] ^ 255;
    uint16_t left = (lanes[old_white >> 4] << 1) | lanes[new_white >> 4];
    uint16_t right = (lanes[old_white & 15] << 1) | lanes[new_white & 15];
    *out++ = (uint8_t)left;
    *out++ = (uint8_t)(left >> 8);
    *out++ = (uint8_t)right;
    *out++ = (uint8_t)(right >> 8);
  }
  return changes != 0;
}

bool fold_a2_present(FoldA2Frame* f, const uint8_t* image, const bool* damage, bool full,
                     const FoldPanelIo* io) {
  if (!full && !f->synchronized)
    return false;
  size_t stride = f->width / 8;
  bool any = false;
  for (int y = 0; y < f->height; ++y) {
    size_t pos = y * stride;
    f->dirty[y] = (full || !damage || damage[y]) &&
                  encode(image + pos, full ? NULL : f->shown + pos, f->pairs + pos * 4, stride);
    any |= f->dirty[y];
  }
  if (!any && !full)
    return true;

  if (!io->begin(full)) {
    f->synchronized = false;
    return false;
  }
  FoldScanResult result = io->scan(f, full ? FOLD_A2_FULL : FOLD_A2_EDIT);
  if (!full && result == FOLD_SCAN_UNDERRUN) {
    // The FIFO sent neutral pixels on a verified transport. Only previously
    // driven rows can be uncertain. INIT first establishes white in these rows.
    for (int y = 0; y < f->height; ++y)
      if (f->dirty[y])
        memset(f->pairs + y * stride * 4, 0, stride * 4);
    result = io->scan(f, FOLD_A2_REPAIR_WHITE);
    if (result == FOLD_SCAN_OK) {
      for (int y = 0; y < f->height; ++y)
        if (f->dirty[y])
          encode(image + y * stride, NULL, f->pairs + y * stride * 4, stride);
      result = io->scan(f, FOLD_A2_REPAIR_TEXT);
    }
  }
  io->end();
  f->synchronized = result == FOLD_SCAN_OK;
  if (f->synchronized) {
    for (int y = 0; y < f->height; ++y)
      if (full || f->dirty[y])
        memcpy(f->shown + y * stride, image + y * stride, stride);
  }
  return f->synchronized;
}
