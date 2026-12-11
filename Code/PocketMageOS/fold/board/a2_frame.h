#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  FOLD_A2_EDIT,
  FOLD_A2_FULL,
  FOLD_A2_REPAIR_WHITE,
  FOLD_A2_REPAIR_TEXT,
  FOLD_A2_SETTLE
} FoldA2Pass;
typedef enum { FOLD_SCAN_OK, FOLD_SCAN_UNDERRUN, FOLD_SCAN_FAILED } FoldScanResult;

typedef struct {
  int width, height;
  uint8_t* shown;  // Last verified frame, MSB first, one bit per pixel (1 = ink).
  uint8_t* pairs;  // Two virtual transition indices per byte, left pixel in the low nibble.
  bool* dirty;
  bool synchronized;
  uint32_t transitions;  // Verified A2 pixel changes since the last whole-screen recovery.
} FoldA2Frame;

typedef struct {
  bool (*begin)(bool clear);  // On failure the panel is already powered down.
  FoldScanResult (*scan)(const FoldA2Frame* frame, FoldA2Pass pass);
  void (*end)(void);
} FoldPanelIo;

// Virtual index reserved as electrically neutral in all phases of a patch.
enum { FOLD_PATCH_HOLD = 4 };

// A null damage mask requests comparison of all rows. Only a verified full draw
// establishes a baseline after startup or an unrecoverable scan failure.
bool fold_a2_present(FoldA2Frame* frame, const uint8_t* image, const bool* damage, bool full,
                     const FoldPanelIo* io);

// Ordinary A2 edits carry no post-edit waveform. A full quality pass becomes
// eligible only after three panel-equivalents of real black/white transitions.
bool fold_a2_cleanup_due(const FoldA2Frame* frame);
bool fold_a2_condition(FoldA2Frame* frame, const FoldPanelIo* io, bool has_gc16);
bool fold_a2_settle(FoldA2Frame* frame, const FoldPanelIo* io, bool has_gc16);

#ifdef __cplusplus
}
#endif
