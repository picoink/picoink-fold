#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

// The LCD streams complete eight-line groups. Only visible rows address the panel image.
static inline uint32_t epd_lcd_transfer_rows(uint32_t height) {
    return (height + 7u) & ~7u;
}

// DMA may request aligned tail rows (or prefetch an additional chunk). Never read
// beyond the image or dequeue another renderer line for those clocks.
static inline bool epd_lcd_emit_padding(uint32_t row, uint32_t visible, uint8_t* out, size_t bytes) {
    if (row < visible)
        return false;
    memset(out, 0, bytes);
    return true;
}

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
