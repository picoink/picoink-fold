#include "panel.h"

#include "du_pixels.h"
#include "epdiy.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "output_lcd/lcd_driver.h"

static uint8_t *shown, *transitions;
static bool* dirty_rows;
static uint32_t completed;
static bool rebuild = true;

void fold_panel_init(void) {
  epd_init(&epd_board_v7_gpio46, &ED060KD1, EPD_LUT_64K);
  const size_t size = (size_t)epd_width() * epd_height();
  shown = heap_caps_calloc(size / 8, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  transitions = heap_caps_aligned_alloc(16, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  dirty_rows = heap_caps_calloc(epd_height(), sizeof(bool), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  ESP_ERROR_CHECK(shown && transitions && dirty_rows ? ESP_OK : ESP_ERR_NO_MEM);
}

unsigned fold_panel_partials(void) {
  return completed;
}

bool fold_panel_update(const uint8_t* image, bool full) {
  full |= rebuild;
  const int width = epd_width(), height = epd_height(), stride = width / 8;
  const size_t bytes = (size_t)stride * height;
  if (full)
    memset(shown, 0, bytes);  // The cleaning cycle establishes a white baseline.
  bool any = false;
  for (int row = 0; row < height; ++row) {
    size_t offset = row * stride;
    dirty_rows[row] =
        fold_du_row(image + offset, shown + offset, (uint32_t*)(transitions + row * width), stride);
    any |= dirty_rows[row];
  }
  if (!full && !any)
    return true;
  epd_poweron();
  if (full) {
    epd_lcd_set_split_frame(false);
    epd_set_lcd_pixel_clock_MHz(10);
    epd_clear_area_cycles(epd_full_screen(), 1, 12);
  }
  bool ok = true;
  if (any) {
    ok = epd_lcd_set_split_frame(true);
    epd_set_lcd_pixel_clock_MHz(20);
    int64_t start = esp_timer_get_time();
    EpdRect screen = epd_full_screen();
    enum EpdDrawError err =
        epd_draw_base(screen, transitions, screen, MODE_DU | MODE_PACKING_1PPB_DIFFERENCE, 20,
                      dirty_rows, NULL, ED060KD1.default_waveform);
    EpdLcdDrawStats stats = epd_lcd_last_draw_stats();
    ok = ok && !err && stats.first_scan_us >= start && stats.frames == 5 && !stats.missing_lines &&
         stats.shortest_dma_lines == height && stats.longest_dma_lines == height;
    if (ok)
      ESP_LOGI("fold", "%s refresh: %lu frames x %u lines, missing=%lu, %lld ms",
               full ? "Full" : "Partial", (unsigned long)stats.frames,
               (unsigned)stats.shortest_dma_lines, (unsigned long)stats.missing_lines,
               (long long)((esp_timer_get_time() - start) / 1000));
    else
      ESP_LOGW("fold", "Refresh failed err=%x frames=%lu missing=%lu", (unsigned)err,
               (unsigned long)stats.frames, (unsigned long)stats.missing_lines);
  }
  epd_poweroff();
  if (ok) {
    memcpy(shown, image, bytes);
    completed = full ? 0 : completed + 1;
  }
  rebuild = !ok;
  return ok;
}
