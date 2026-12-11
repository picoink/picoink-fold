#include "a2_frame.h"

#include <stddef.h>
#include <string.h>

// Spread four MSB-first white bits across four consecutive low-nibble-first pixels.
static const uint16_t lanes[] = {
    0x0000, 0x1000, 0x0100, 0x1100, 0x0010, 0x1010, 0x0110, 0x1110,
    0x0001, 0x1001, 0x0101, 0x1101, 0x0011, 0x1011, 0x0111, 0x1111,
};

static unsigned encode(const uint8_t* target, const uint8_t* shown, uint8_t* out, size_t bytes) {
  if (shown && memcmp(target, shown, bytes) == 0)
    return 0;
  unsigned changes = 0;
  for (size_t i = 0; i < bytes; ++i) {
    unsigned old = shown ? shown[i] : 0;
    changes += __builtin_popcount(old ^ target[i]);
    unsigned old_white = old ^ 255, new_white = target[i] ^ 255;
    uint16_t left = (lanes[old_white >> 4] << 1) | lanes[new_white >> 4];
    uint16_t right = (lanes[old_white & 15] << 1) | lanes[new_white & 15];
    *out++ = (uint8_t)left;
    *out++ = (uint8_t)(left >> 8);
    *out++ = (uint8_t)right;
    *out++ = (uint8_t)(right >> 8);
  }
  return changes;
}

// Four pixels per word. Each lane gets exactly one virtual index. The
// reserved hold index has zero drive throughout GC16, INIT and A2.
static uint16_t patch_lanes(unsigned mask, unsigned ink, unsigned black, unsigned white) {
  return FOLD_PATCH_HOLD * lanes[15 ^ mask] | black * lanes[mask & ink] |
         white * lanes[mask & ~ink];
}

// Mask an edit underrun to the attempted transitions. A threshold-triggered
// cleanup conditions the complete verified image.
static void encode_patch(FoldA2Frame* f, const uint8_t* image, bool whole, FoldA2Pass pass) {
  const unsigned black = pass == FOLD_A2_REPAIR_TEXT ? 2 : 0;
  const unsigned white = pass == FOLD_A2_REPAIR_WHITE ? 0 : 3;
  const size_t stride = f->width / 8;
  for (int y = 0; y < f->height; ++y) {
    if (!f->dirty[y])
      continue;
    for (size_t i = y * stride; i < (y + 1) * stride; ++i) {
      unsigned selected = whole ? 255 : (image[i] ^ f->shown[i]);
      unsigned ink = image[i];
      uint16_t left = patch_lanes(selected >> 4, ink >> 4, black, white);
      uint16_t right = patch_lanes(selected & 15, ink & 15, black, white);
      f->pairs[4 * i] = (uint8_t)left;
      f->pairs[4 * i + 1] = left >> 8;
      f->pairs[4 * i + 2] = (uint8_t)right;
      f->pairs[4 * i + 3] = right >> 8;
    }
  }
}

static FoldScanResult restore_pixels(FoldA2Frame* f, const uint8_t* image, bool whole,
                                     const FoldPanelIo* io) {
  encode_patch(f, image, whole, FOLD_A2_REPAIR_WHITE);
  FoldScanResult result = io->scan(f, FOLD_A2_REPAIR_WHITE);
  if (result != FOLD_SCAN_OK)
    return result;
  encode_patch(f, image, whole, FOLD_A2_REPAIR_TEXT);
  return io->scan(f, FOLD_A2_REPAIR_TEXT);
}

static uint32_t cleanup_threshold(const FoldA2Frame* f) {
  return 3u * f->width * f->height;
}

bool fold_a2_cleanup_due(const FoldA2Frame* f) {
  return f->synchronized && f->transitions >= cleanup_threshold(f);
}

bool fold_a2_present(FoldA2Frame* f, const uint8_t* image, const bool* damage, bool full,
                     const FoldPanelIo* io) {
  if (!full && !f->synchronized)
    return false;
  size_t stride = f->width / 8;
  unsigned changes = 0;
  for (int y = 0; y < f->height; ++y) {
    size_t pos = y * stride;
    unsigned row_changes = 0;
    if (full || !damage || damage[y])
      row_changes = encode(image + pos, full ? NULL : f->shown + pos, f->pairs + pos * 4, stride);
    f->dirty[y] = row_changes != 0;
    changes += row_changes;
  }
  if (!changes && !full)
    return true;

  if (!io->begin(full)) {
    f->synchronized = false;
    return false;
  }
  FoldScanResult result = io->scan(f, full ? FOLD_A2_FULL : FOLD_A2_EDIT);
  bool recovered = !full && result == FOLD_SCAN_UNDERRUN;
  if (recovered)
    result = restore_pixels(f, image, false, io);
  io->end();
  f->synchronized = result == FOLD_SCAN_OK;
  if (f->synchronized) {
    if (full)
      f->transitions = 0;
    else if (!recovered) {
      // Saturate even if uninterrupted typing postpones cleanup indefinitely.
      uint32_t remaining = cleanup_threshold(f) - f->transitions;
      f->transitions += changes < remaining ? changes : remaining;
    }
    for (int y = 0; y < f->height; ++y)
      if (full || f->dirty[y])
        memcpy(f->shown + y * stride, image + y * stride, stride);
  }
  return f->synchronized;
}

bool fold_a2_settle(FoldA2Frame* f, const FoldPanelIo* io, bool has_gc16) {
  if (!fold_a2_cleanup_due(f))
    return f->synchronized;
  return fold_a2_condition(f, io, has_gc16);
}

// Use the verified target for every pixel, even unchanged whites left by the prior app.
bool fold_a2_condition(FoldA2Frame* f, const FoldPanelIo* io, bool has_gc16) {
  if (!f->synchronized)
    return false;
  for (int y = 0; y < f->height; ++y)
    f->dirty[y] = true;
  if (has_gc16)
    encode_patch(f, f->shown, true, FOLD_A2_SETTLE);
  f->synchronized = io->begin(false);
  if (f->synchronized) {
    FoldScanResult result;
    if (has_gc16) {
      result = io->scan(f, FOLD_A2_SETTLE);
      if (result == FOLD_SCAN_UNDERRUN)
        result = restore_pixels(f, f->shown, true, io);
    } else {
      result = restore_pixels(f, f->shown, true, io);
    }
    io->end();
    f->synchronized = result == FOLD_SCAN_OK;
  }
  if (f->synchronized)
    f->transitions = 0;
  return f->synchronized;
}
