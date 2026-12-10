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
#ifdef CONFIG_FOLD_ORIGINAL_V7
  ESP_LOGI("fold", "Board: original EPDiy V7 (PCA9535/TPS65185)");
  epd_init(&epd_board_v7, &ED060KD1, EPD_LUT_64K);
#else
  epd_init(&epd_board_v7_gpio46, &ED060KD1, EPD_LUT_64K);
#endif
  frame.width = epd_width();
  frame.height = epd_height();
  const size_t pixels = (size_t)frame.width * frame.height;
  frame.shown = heap_caps_calloc(pixels / 8, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  frame.pairs = heap_caps_aligned_alloc(16, pixels / 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  frame.dirty = heap_caps_calloc(frame.height, sizeof(bool), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  ESP_ERROR_CHECK(frame.shown && frame.pairs && frame.dirty ? ESP_OK : ESP_ERR_NO_MEM);
}

#ifdef CONFIG_FOLD_ORIGINAL_V7
static bool rails_ready(const char* stage, esp_err_t err, const EpdV7PowerStatus* s, bool log_ok) {
  // TPS65185 INT2[7:1] = rail faults, INT1[6,2] = thermal shutdown / VIN undervoltage.
  bool ok = err == ESP_OK && (s->power_good & 0xfa) == 0xfa && !(s->interrupt2 & 0xfe) &&
            !(s->interrupt1 & 0x44);
  if (!ok || log_ok)
    ESP_LOGI("fold", "%s power: %s PG=%#x INT1=%#x INT2=%#x ok=%d", stage, esp_err_to_name(err),
             (unsigned)s->power_good, (unsigned)s->interrupt1, (unsigned)s->interrupt2, ok);
  return ok;
}
#endif

static bool begin(bool full) {
#ifdef CONFIG_FOLD_ORIGINAL_V7
  EpdV7PowerStatus s = {-1, -1, -1, -1};
  esp_err_t err = epd_poweron_v7_with_status(&s);
  if (!rails_ready("startup", err, &s, full)) {
    if (err == ESP_OK)
      epd_poweroff();
    return false;
  }
#else
  epd_poweron();
#endif
  if (full) {
    epd_lcd_set_split_frame(false);
    epd_set_lcd_pixel_clock_MHz(10);
    epd_clear_area_cycles(epd_full_screen(), 1, 12);
  }
  return true;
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
#ifdef CONFIG_FOLD_ORIGINAL_V7
  EpdV7PowerStatus power = {-1, -1, -1, -1};
  esp_err_t err = epd_v7_read_power_status(&power);
  if (!rails_ready("after-scan", err, &power, pass == FOLD_A2_FULL))
    return FOLD_SCAN_FAILED;
#endif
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
