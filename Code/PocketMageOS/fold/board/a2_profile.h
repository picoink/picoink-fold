// ED060KD1C2, 85 Hz, 9 <= temperature < 12 C. Each pixel's virtual gray
// index is (old_white << 1) | new_white. Same-color transitions always hold.
// The low two bits of byte 4*index+3 select the pulse when using PREVIOUSLY_WHITE.
#pragma once
#include <stdint.h>
enum { A2_TEMP_LOW = 9, A2_TEMP_HIGH = 12 };
static const uint8_t a2_lut[24][64] = {
    [0 ... 22] = { [7] = 2, [11] = 1 },
};
// Uniform INIT on the masked rows: black, hold, white, hold. All input
// indices in the repair-white pass are zero.
static const uint8_t recovery_lut[108][64] = {
    [0 ... 49] = { [3] = 1 },
    [54 ... 103] = { [3] = 2 },
};
