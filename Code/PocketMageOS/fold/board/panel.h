#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
int64_t fold_panel_ready_until(void);
void fold_panel_release(void);
bool fold_panel_needs_settle(void);
bool fold_panel_enter_app(const uint8_t* image, int64_t now);
bool fold_panel_settle(int64_t now);
void fold_panel_track_edits(bool eligible);
void fold_panel_init(void);
// Input is a native-resolution, MSB-first black-ink bitmap.
bool fold_panel_update(const uint8_t* image, const bool* damage, bool full, int64_t received_us);
#ifdef __cplusplus
}
#endif
