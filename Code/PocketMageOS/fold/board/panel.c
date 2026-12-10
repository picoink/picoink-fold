#include "panel.h"

#include <string.h>

#include "epdiy.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "output_lcd/lcd_driver.h"

static EpdiyHighlevelState panel;
static uint32_t completed;
static bool rebuild = true;
static uint32_t pixels[256];

void fold_panel_init(void) {
  epd_init(&epd_board_v7_gpio46, &ED060KD1, EPD_LUT_64K);
  panel = epd_hl_init(ED060KD1.default_waveform);
  // EPDiy packs the left pixel in the low nibble. A set source bit is black.
  for (unsigned b = 0; b < 256; ++b) {
    uint8_t* out = (uint8_t*)&pixels[b];
    for (int i = 0; i < 4; ++i) {
      unsigned pair = (b >> (6 - 2 * i)) & 3;
      out[i] = ((pair & 2) ? 0 : 15) | ((pair & 1) ? 0 : 240);
    }
  }
}

unsigned fold_panel_partials(void) {
  return completed;
}

bool fold_panel_update(const uint8_t* image, bool full) {
  full |= rebuild;
  const int width = epd_width(), height = epd_height();
  uint32_t* front = (uint32_t*)epd_hl_get_framebuffer(&panel);
  int first = height, last = -1;
  bool has_ink = false;
  for (int row = 0; row < height; ++row) {
    bool changed = false;
    for (int col = 0; col < width / 8; ++col) {
      uint32_t value = pixels[*image++];
      has_ink |= value != UINT32_MAX;
      if (*front != value) {
        *front = value;
        changed = true;
      }
      ++front;
    }
    if (changed) {
      if (row < first)
        first = row;
      last = row;
    }
  }
  if (!full && last < first)
    return true;
  epd_poweron();
  if (full) {
    epd_set_lcd_pixel_clock_MHz(10);
    epd_lcd_set_split_frame(false);
    epd_clear_area_cycles(epd_full_screen(), 1, 12);
    memset(panel.back_fb, 0xff, width * height / 2);
    if (!has_ink) {
      epd_poweroff();
      completed = 0;
      rebuild = false;
      return true;
    }
    first = 0;
    last = height - 1;
  }
  epd_lcd_set_split_frame(true);
  epd_set_lcd_pixel_clock_MHz(20);
  int64_t start = esp_timer_get_time();
  enum EpdDrawError err =
      epd_hl_update_area(&panel, MODE_DU, 20, (EpdRect){0, first, width, last - first + 1});
  epd_poweroff();
  EpdLcdDrawStats stats = epd_lcd_last_draw_stats();
  bool ok = !err && stats.first_scan_us >= start && stats.frames == 5 && !stats.missing_lines &&
            stats.shortest_dma_lines == height && stats.longest_dma_lines == height;
  if (ok) {
    completed = full ? 0 : completed + 1;
    ESP_LOGI("fold", "%s refresh: %lu frames x %u lines, missing=%lu, %lld ms",
             full ? "Full" : "Partial", (unsigned long)stats.frames,
             (unsigned)stats.shortest_dma_lines, (unsigned long)stats.missing_lines,
             (long long)((esp_timer_get_time() - start) / 1000));
  } else
    ESP_LOGW("fold", "Refresh failed err=%x frames=%lu missing=%lu", (unsigned)err,
             (unsigned long)stats.frames, (unsigned long)stats.missing_lines);
  rebuild = !ok;
  return ok;
}
