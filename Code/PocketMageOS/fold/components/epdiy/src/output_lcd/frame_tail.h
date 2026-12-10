#pragma once
#include <stdint.h>

// Captured after VSYNC and before the next frame can reuse the DMA descriptors.
typedef struct {
    uint32_t half_rows, vsync_rows, descriptor_rows, final_rows;
    uint32_t segments, sequence_errors;
    int64_t half_us, vsync_us, last_eof_us;
} EpdLcdFrameTrace;

// The last EOF callback may follow VSYNC. Accept the hardware descriptor only
// for a single trailing chunk with both segments and a continuous sequence.
static inline EpdLcdFrameTrace epd_lcd_reconcile_tail(EpdLcdFrameTrace trace,
                                                      unsigned height, unsigned chunk_rows) {
    if (!trace.sequence_errors && trace.segments == 2 && trace.descriptor_rows == height &&
        trace.final_rows + chunk_rows == height)
        trace.final_rows = height;
    if (trace.segments != 2 || trace.descriptor_rows != height)
        ++trace.sequence_errors;
    return trace;
}
