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
  bool* quality_rows;  // Union of rows actually driven since the last quality pass.
  bool needs_settle;
} FoldA2Frame;

typedef struct {
  bool (*begin)(bool clear);  // On failure the panel is already powered down.
  FoldScanResult (*scan)(const FoldA2Frame* frame, FoldA2Pass pass);
  void (*end)(void);
} FoldPanelIo;

// A null damage mask requests comparison of all rows. Only a verified full draw
// establishes a baseline after startup or an unrecoverable scan failure.
bool fold_a2_present(FoldA2Frame* frame, const uint8_t* image, const bool* damage, bool full,
                     const FoldPanelIo* io);

// Recondition the affected bands to the verified image at panel quality.
bool fold_a2_settle(FoldA2Frame* frame, const FoldPanelIo* io, bool has_gc16);

#ifdef __cplusplus
}
#endif
