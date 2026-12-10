#include "panel.h"

#include "a2_frame.h"
#ifdef FOLD_A2_PROFILE
#include FOLD_A2_PROFILE
#else
#include "a2_profile.h"
#endif
#include "epdiy.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "output_lcd/lcd_driver.h"

static FoldA2Frame frame;
static int64_t batch_started;

void fold_panel_init(void) {
  epd_init(&epd_board_v7_gpio46, &ED060KD1, EPD_LUT_64K);
  frame.width = epd_width();
  frame.height = epd_height();
  const size_t pixels = (size_t)frame.width * frame.height;
  frame.shown = heap_caps_calloc(pixels / 8, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  frame.pairs = heap_caps_aligned_alloc(16, pixels / 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  frame.dirty = heap_caps_calloc(frame.height, sizeof(bool), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  ESP_ERROR_CHECK(frame.shown && frame.pairs && frame.dirty ? ESP_OK : ESP_ERR_NO_MEM);
}

static void begin(bool full) {
  epd_poweron();
  if (full) {
    epd_lcd_set_split_frame(false);
    epd_set_lcd_pixel_clock_MHz(10);
    epd_clear_area_cycles(epd_full_screen(), 1, 12);
  }
}

static FoldScanResult scan(const FoldA2Frame* f, FoldA2Pass pass) {
  bool reset = pass == FOLD_A2_REPAIR_WHITE;
  EpdWaveformPhases phases = {
      reset ? sizeof recovery_lut / sizeof *recovery_lut : sizeof a2_lut / sizeof *a2_lut,
      reset ? recovery_lut[0] : a2_lut[0], NULL};
  const EpdWaveformPhases* ranges[] = {&phases};
  const EpdWaveformMode mode = {MODE_EPDIY_WHITE_TO_GL16, 1, ranges};
  const EpdWaveformMode* modes[] = {&mode};
  const EpdWaveformTempInterval interval = {A2_TEMP_LOW, A2_TEMP_HIGH};
  const EpdWaveform waveform = {1, 1, modes, &interval};
  if (!epd_lcd_set_split_frame(true))
    return FOLD_SCAN_FAILED;
  epd_set_lcd_pixel_clock_MHz(40);
  int64_t start = esp_timer_get_time();
  EpdRect screen = epd_full_screen();
  enum EpdDrawError error = epd_draw_base(
      screen, f->pairs, screen, MODE_EPDIY_WHITE_TO_GL16 | MODE_PACKING_2PPB | PREVIOUSLY_WHITE,
      A2_TEMP_LOW, f->dirty, NULL, &waveform);
  EpdLcdDrawStats s = epd_lcd_last_draw_stats();
  bool verified = s.first_scan_us >= start && !s.transport_errors &&
                  s.shortest_dma_lines == f->height && s.longest_dma_lines == f->height;
  bool timing = s.shortest_us >= 11176 && s.longest_us <= 12353;
  if (verified && timing && !error && !s.missing_lines && s.frames == phases.phases) {
    ESP_LOGI("fold", "A2 pass=%d frames=%lu rows=%lu late=%lu first=%lld us end=%lld us", pass,
             (unsigned long)s.frames, (unsigned long)s.shortest_dma_lines,
             (unsigned long)s.reconciled_frames, s.first_scan_us - batch_started,
             s.last_scan_end_us - batch_started);
    return FOLD_SCAN_OK;
  }
  ESP_LOGW("fold",
           "A2 pass=%d err=%x frames=%lu rows=%lu..%lu missing=%lu late=%lu transport=%lu "
           "period=%lu..%lu",
           pass, error, (unsigned long)s.frames, (unsigned long)s.shortest_dma_lines,
           (unsigned long)s.longest_dma_lines, (unsigned long)s.missing_lines,
           (unsigned long)s.reconciled_frames, (unsigned long)s.transport_errors,
           (unsigned long)s.shortest_us, (unsigned long)s.longest_us);
  return verified && (s.frames == 1 || timing) && error == EPD_DRAW_EMPTY_LINE_QUEUE &&
                 s.missing_lines
             ? FOLD_SCAN_UNDERRUN
             : FOLD_SCAN_FAILED;
}

bool fold_panel_update(const uint8_t* image, const bool* damage, bool full, int64_t received_us) {
  batch_started = received_us;
  static const FoldPanelIo io = {begin, scan, epd_poweroff};
  return fold_a2_present(&frame, image, damage, full, &io);
}
