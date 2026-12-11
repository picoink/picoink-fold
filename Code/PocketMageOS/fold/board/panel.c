#include "panel.h"

#include "a2_frame.h"
#include "panel_flash.h"
#include "fold_panel_config.h"
#ifndef FOLD_PANEL_ED078KC1
#ifdef FOLD_A2_PROFILE
#include FOLD_A2_PROFILE
#else
#include "a2_profile.h"
#endif
#endif
#include "epdiy.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "output_lcd/lcd_driver.h"

typedef struct {
  int low, high, edit_count, init_count;
  const uint8_t (*edit)[64];
  const uint8_t (*init)[64];
  int quality_count;
  const uint8_t (*quality)[64];
} FoldProfile;
#ifdef FOLD_PANEL_ED078KC1
#include "ed078_profiles.h"
#define PANEL_FAST_MODE "DU"
#define PANEL_SCAN_MHZ 11
static const FoldProfile* profile;
#else
#define PANEL_FAST_MODE "A2"
#define PANEL_SCAN_MHZ 40
static const FoldProfile fallback = {
    A2_TEMP_LOW, A2_TEMP_HIGH, sizeof a2_lut / 64, sizeof recovery_lut / 64, a2_lut, recovery_lut, 0, NULL};
static const FoldProfile* profile = &fallback;
#endif
#if defined(FOLD_INDOOR_PROFILES) && defined(CONFIG_FOLD_ORIGINAL_V7)
#include FOLD_INDOOR_PROFILES
#endif
#if defined(FOLD_PANEL_ED078KC1) || (defined(FOLD_INDOOR_PROFILES) && defined(CONFIG_FOLD_ORIGINAL_V7))
static void sample_profile(void) {
  static int64_t next;
  int64_t now = esp_timer_get_time();
  if (now < next)
    return;
  int degrees = 0;
  esp_err_t err = epd_v7_read_temperature(&degrees);
#ifdef FOLD_PANEL_ED078KC1
  if (err != ESP_OK) {
    ESP_LOGE("fold", "Cannot select ED078KC1 waveform: %s", esp_err_to_name(err));
    profile = NULL;
    return;
  }
  // Clamp to the nearest available upstream temperature band at the extremes.
  profile = degrees < indoor[0].low ? indoor : &indoor[sizeof indoor / sizeof *indoor - 1];
#else
  profile = &fallback;
#endif
  if (err == ESP_OK)
    for (size_t i = 0; i < sizeof indoor / sizeof *indoor; ++i)
      if (indoor[i].low <= degrees && degrees < indoor[i].high) {
        profile = &indoor[i];
        break;
      }
  next = now + (err == ESP_OK ? 60000000 : 10000000);
  ESP_LOGI("fold", "thermistor=%s reading=%d valid=%d profile=[%d,%d) " PANEL_FAST_MODE "=%d reset=%d",
           esp_err_to_name(err), degrees, err == ESP_OK, profile->low, profile->high,
           profile->edit_count, profile->init_count);
}
#endif

static FoldA2Frame frame;
static int64_t batch_started;

void fold_panel_init(void) {
  fold_scan_guard_init();
#ifdef CONFIG_FOLD_ORIGINAL_V7
  ESP_LOGI("fold", "Board: original EPDiy V7 (PCA9535/TPS65185)");
#ifdef FOLD_PANEL_ED078KC1
  epd_init(&epd_board_v7, &ED078KC1, EPD_LUT_64K);
  epd_set_vcom(1680);
  ESP_LOGI("fold", "Panel ED078KC1 1872x1404 16-bit 11MHz VCOM=-1680mV DU/GC16");
#else
  epd_init(&epd_board_v7, &ED060KD1, EPD_LUT_64K);
  ESP_LOGI("fold", "Panel ED060KD1 1448x1072 8-bit A2 40MHz");
#endif
#else
  epd_init(&epd_board_v7_gpio46, &ED060KD1, EPD_LUT_64K);
#endif
  frame.width = epd_width();
  frame.height = epd_height();
  ESP_ERROR_CHECK(frame.width == FOLD_PANEL_WIDTH && frame.height == FOLD_PANEL_HEIGHT ? ESP_OK : ESP_ERR_INVALID_SIZE);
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

// Between consecutive typing scans the LCD driver disables output. The panel
// worker independently expires this short rail-on interval, even if the UI stalls.
static int64_t ready_until;
static bool hold_after_scan;
static bool typing, settling;

int64_t fold_panel_ready_until(void) {
  return ready_until;
}

void fold_panel_release(void) {
  if (ready_until) {
    epd_poweroff();
    ready_until = 0;
  }
}

static bool begin(bool full) {
#ifdef CONFIG_FOLD_ORIGINAL_V7
  EpdV7PowerStatus s = {-1, -1, -1, -1};
  if (full || esp_timer_get_time() >= ready_until)
    fold_panel_release();
  bool warm = ready_until != 0;
  hold_after_scan = typing && !full;
  esp_err_t err = warm ? epd_v7_read_power_status(&s) : epd_poweron_v7_with_status(&s);
  if (!rails_ready("startup", err, &s, full)) {
    if (warm || err == ESP_OK)
      epd_poweroff();
    ready_until = 0;
    return false;
  }
#if defined(FOLD_PANEL_ED078KC1) || defined(FOLD_INDOOR_PROFILES)
  if (!settling)
    sample_profile();
  if (!profile) {
    epd_poweroff();
    ready_until = 0;
    return false;
  }
#endif
#else
  epd_poweron();
#endif
  fold_scan_guard_enter();
  if (full) {
    epd_lcd_set_split_frame(false);
    epd_set_lcd_pixel_clock_MHz(epd_get_display()->bus_speed);
    epd_clear_area_cycles(epd_full_screen(), 1, 12);
  }
  return true;
}

static FoldScanResult scan(const FoldA2Frame* f, FoldA2Pass pass) {
  bool reset = pass == FOLD_A2_REPAIR_WHITE;
  EpdWaveformPhases phases = {reset ? profile->init_count : profile->edit_count,
                              reset ? profile->init[0] : profile->edit[0], NULL};
  if (pass == FOLD_A2_SETTLE) {
    phases.phases = profile->quality_count;
    phases.luts = profile->quality[0];
  }
  if (pass != FOLD_A2_EDIT && pass != FOLD_A2_FULL) {
    for (int i = 0; i < phases.phases; ++i)
      if (phases.luts[64 * i + 4 * FOLD_PATCH_HOLD + 3] & 3) {
        ESP_LOGE("fold", "Patch hold index drives the panel in phase %d", i);
        return FOLD_SCAN_FAILED;
      }
  }
  const EpdWaveformPhases* ranges[] = {&phases};
  const EpdWaveformMode mode = {MODE_EPDIY_WHITE_TO_GL16, 1, ranges};
  const EpdWaveformMode* modes[] = {&mode};
  const EpdWaveformTempInterval interval = {profile->low, profile->high};
  const EpdWaveform waveform = {1, 1, modes, &interval};
  if (!epd_lcd_set_split_frame(true))
    return FOLD_SCAN_FAILED;
  epd_set_lcd_pixel_clock_MHz(PANEL_SCAN_MHZ);
  int64_t start = esp_timer_get_time();
  EpdRect screen = epd_full_screen();
  enum EpdDrawError error = epd_draw_base(
      screen, f->pairs, screen, MODE_EPDIY_WHITE_TO_GL16 | MODE_PACKING_2PPB | PREVIOUSLY_WHITE,
      profile->low, f->dirty, NULL, &waveform);
  EpdLcdDrawStats s = epd_lcd_last_draw_stats();
#ifdef CONFIG_FOLD_ORIGINAL_V7
  EpdV7PowerStatus power = {-1, -1, -1, -1};
  esp_err_t err = epd_v7_read_power_status(&power);
  if (!rails_ready("after-scan", err, &power, pass == FOLD_A2_FULL))
    return FOLD_SCAN_FAILED;
#endif
  bool verified = s.first_scan_us >= start && !s.transport_errors &&
                  s.shortest_dma_lines == epd_lcd_transfer_rows(f->height) &&
                  s.longest_dma_lines == epd_lcd_transfer_rows(f->height);
#ifdef FOLD_PANEL_ED078KC1
  // DU and GC16 run at this panel's native bus rate, with a variable number of phases.
  bool timing = s.frames == 1 || (s.shortest_us > 0 && s.last_scan_end_us > s.first_scan_us);
#else
  bool timing = s.shortest_us >= 11176 && s.longest_us <= 12353;
#endif
  if (verified && timing && !error && !s.missing_lines && s.frames == phases.phases) {
    ESP_LOGI("fold", PANEL_FAST_MODE " pass=%d frames=%lu rows=%lu late=%lu first=%lld us end=%lld us", pass,
             (unsigned long)s.frames, (unsigned long)s.shortest_dma_lines,
             (unsigned long)s.reconciled_frames, s.first_scan_us - batch_started,
             s.last_scan_end_us - batch_started);
    return FOLD_SCAN_OK;
  }
  ESP_LOGW("fold",
           PANEL_FAST_MODE " pass=%d err=%x frames=%lu rows=%lu..%lu missing=%lu late=%lu transport=%lu "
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

static void end(void) {
  if (hold_after_scan)
    ready_until = esp_timer_get_time() + 250000;
  else {
    epd_poweroff();
    ready_until = 0;
  }
  fold_scan_guard_leave();
}
static const FoldPanelIo io = {begin, scan, end};

bool fold_panel_needs_settle(void) {
  return fold_a2_cleanup_due(&frame);
}

static bool condition(int64_t now, const char* reason) {
  batch_started = now;
  typing = false;
  settling = true;
  ESP_LOGI(
      "fold", "%s cleanup transitions=%u mode=%s phases=%d", reason, (unsigned)frame.transitions,
      profile->quality_count ? "GC16" : "INIT+A2",
      profile->quality_count ? profile->quality_count : profile->init_count + profile->edit_count);
  bool ok = fold_a2_condition(&frame, &io, profile->quality_count > 0);
  settling = false;
  if (!ok)
    fold_panel_release();
  return ok;
}

bool fold_panel_settle(int64_t now) {
  return fold_panel_needs_settle() ? condition(now, "full") : frame.synchronized;
}

bool fold_panel_enter_app(const uint8_t* image, int64_t now) {
  typing = false;
  if (!frame.synchronized)
    return fold_panel_update(image, NULL, true, now);
  if (!fold_panel_update(image, NULL, false, now))
    return false;
  return condition(now, "app entry");
}

void fold_panel_track_edits(bool eligible) {
  typing = eligible;
}

bool fold_panel_update(const uint8_t* image, const bool* damage, bool full, int64_t received_us) {
  batch_started = received_us;
  bool ok = fold_a2_present(&frame, image, damage, full, &io);
  if (!ok)
    fold_panel_release();
  return ok;
}
