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

// INIT establishes white even when the preceding verified transport reported
// neutral lines. Only rows that could have received pulses are restored.
static FoldScanResult restore_rows(FoldA2Frame* f, const uint8_t* image, const FoldPanelIo* io) {
  size_t stride = f->width / 8;
  for (int y = 0; y < f->height; ++y)
    if (f->dirty[y])
      memset(f->pairs + y * stride * 4, 0, stride * 4);
  FoldScanResult result = io->scan(f, FOLD_A2_REPAIR_WHITE);
  if (result != FOLD_SCAN_OK)
    return result;
  for (int y = 0; y < f->height; ++y)
    if (f->dirty[y])
      encode(image + y * stride, NULL, f->pairs + y * stride * 4, stride);
  return io->scan(f, FOLD_A2_REPAIR_TEXT);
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
  if (!full && result == FOLD_SCAN_UNDERRUN)
    result = restore_rows(f, image, io);
  io->end();
  f->synchronized = result == FOLD_SCAN_OK;
  if (f->synchronized) {
    if (f->quality_rows) {
      for (int y = 0; y < f->height; ++y)
        if (full || f->dirty[y])
          f->quality_rows[y] = true;
      f->needs_settle = true;
    }
    for (int y = 0; y < f->height; ++y)
      if (full || f->dirty[y])
        memcpy(f->shown + y * stride, image + y * stride, stride);
  }
  return f->synchronized;
}

bool fold_a2_settle(FoldA2Frame* f, const FoldPanelIo* io, bool has_gc16) {
  if (!f->synchronized || !f->needs_settle)
    return f->synchronized;
  size_t stride = f->width / 8;
  for (int y = 0; y < f->height; ++y) {
    f->dirty[y] = f->quality_rows[y];
    if (!has_gc16 || !f->dirty[y])
      continue;
    for (size_t i = y * stride; i < (y + 1) * stride; ++i) {
      // GC16 virtual indices 0 and 3 are the calibrated black-to-black and
      // white-to-white sequences. White background pixels need conditioning too.
      unsigned white = 255 ^ f->shown[i];
      uint16_t left = 3 * lanes[white >> 4], right = 3 * lanes[white & 15];
      f->pairs[4 * i] = (uint8_t)left;
      f->pairs[4 * i + 1] = left >> 8;
      f->pairs[4 * i + 2] = (uint8_t)right;
      f->pairs[4 * i + 3] = right >> 8;
    }
  }
  f->synchronized = io->begin(false);
  if (f->synchronized) {
    FoldScanResult result = has_gc16 ? io->scan(f, FOLD_A2_SETTLE) : restore_rows(f, f->shown, io);
    if (has_gc16 && result == FOLD_SCAN_UNDERRUN)
      result = restore_rows(f, f->shown, io);
    io->end();
    f->synchronized = result == FOLD_SCAN_OK;
  }
  if (f->synchronized) {
    memset(f->quality_rows, 0, f->height * sizeof(bool));
    f->needs_settle = false;
  }
  return f->synchronized;
}
