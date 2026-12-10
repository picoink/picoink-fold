#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void fold_panel_init(void);
// Input is a native-resolution, MSB-first black-ink bitmap.
bool fold_panel_update(const uint8_t* image, const bool* damage, bool full, int64_t received_us);
#ifdef __cplusplus
}
#endif
