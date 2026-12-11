#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "panel.h"
#include "presenter.h"

namespace fold {
Presenter::Presenter() {
  ready_ = xSemaphoreCreateBinary();
  done_ = xSemaphoreCreateBinary();
  pixels_ =
      static_cast<uint8_t*>(heap_caps_calloc(Height, Stride, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  ESP_ERROR_CHECK(ready_ && done_ && pixels_ ? ESP_OK : ESP_ERR_NO_MEM);
  ESP_ERROR_CHECK(xTaskCreatePinnedToCore(worker, "fold-panel", 8192, this, 3, nullptr, 0) == pdPASS
                      ? ESP_OK
                      : ESP_ERR_NO_MEM);
}
Presenter::~Presenter() {
  if (busy_)
    xSemaphoreTake(done_, portMAX_DELAY);
  stop_ = true;
  xSemaphoreGive(ready_);
  xSemaphoreTake(done_, portMAX_DELAY);
  vSemaphoreDelete(done_);
  vSemaphoreDelete(ready_);
  heap_caps_free(pixels_);
}
void Presenter::worker(void* instance) {
  auto& p = *static_cast<Presenter*>(instance);
  for (;;) {
    TickType_t wait = portMAX_DELAY;
    if (auto deadline = fold_panel_ready_until()) {
      auto ms = (deadline - esp_timer_get_time() + 999) / 1000;
      wait = ms > 0 ? pdMS_TO_TICKS(ms) : 0;
    }
    if (xSemaphoreTake(p.ready_, wait) != pdTRUE) {
      fold_panel_release();
      continue;
    }
    if (p.stop_)
      break;
    if (p.settle_) {
      p.ok_ = fold_panel_settle(p.stamp_);
    } else if (p.appChange_) {
      p.ok_ = fold_panel_enter_app(p.pixels_, p.stamp_);
    } else {
      fold_panel_track_edits(p.writing_);
      p.ok_ = fold_panel_update(p.pixels_, p.rows_.data(), p.full_, p.stamp_);
    }
    p.needsSettle_ = fold_panel_needs_settle();
    xSemaphoreGive(p.done_);
  }
  fold_panel_release();
  xSemaphoreGive(p.done_);
  vTaskDelete(nullptr);
}
void Presenter::dispatch() {
  busy_ = true;
  xSemaphoreGive(ready_);
}
bool Presenter::takeResult() {
  return xSemaphoreTake(done_, 0) == pdTRUE;
}
void Presenter::reportFailure() {
  ESP_LOGW("fold", "Panel unverified. Edits retained; Ctrl-R restores display.");
}
void Presenter::traceSubmit() {
  ESP_LOGI("fold", "submit oldest=%lld latest=%lld paint_end=%lld full=%d", stamp_, lastKey_,
           esp_timer_get_time(), full_);
}
}
