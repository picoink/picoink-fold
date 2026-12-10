#include "demo_keys.h"

#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

enum { UNKNOWN = -2, RELEASED = -1, DEBOUNCE_SAMPLES = 3 };
static QueueHandle_t presses;

// GPIO19 ladder measured at 12 dB without internal pulls. Leave gaps to reject transitions.
static int decode_key(int raw) {
  if (raw >= 3600)
    return RELEASED;
  if (raw >= 2450 && raw <= 3200)
    return KD1_KEY_LEFT;
  if (raw >= 1650 && raw <= 2350)
    return KD1_KEY_CENTER;
  if (raw >= 600 && raw <= 1350)
    return KD1_KEY_RIGHT;
  return UNKNOWN;
}

static void sample_keys(void* arg) {
  adc_oneshot_unit_handle_t adc = arg;
  int candidate = UNKNOWN, count = 0;
  bool armed = false;
  for (;;) {
    int raw;
    int key = UNKNOWN;
    if (adc_oneshot_read(adc, ADC_CHANNEL_8, &raw) == ESP_OK)
      key = decode_key(raw);
    if (key != candidate) {
      candidate = key;
      count = 0;
    }
    if (key != UNKNOWN && count < DEBOUNCE_SAMPLES && ++count == DEBOUNCE_SAMPLES) {
      if (key == RELEASED) {
        armed = true;
      } else if (armed) {
        Kd1KeyPress press = {.key = key, .raw = raw};
        if (xQueueSend(presses, &press, 0) != pdTRUE)
          ESP_LOGW("KD1", "Button queue full; dropped press at ADC=%d", raw);
        armed = false;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

void kd1_keys_init(void) {
  adc_oneshot_unit_handle_t adc = NULL;
  const adc_oneshot_unit_init_cfg_t unit = {.unit_id = ADC_UNIT_2};
  const adc_oneshot_chan_cfg_t channel = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
  esp_err_t err = adc_oneshot_new_unit(&unit, &adc);
  if (err == ESP_OK)
    err = adc_oneshot_config_channel(adc, ADC_CHANNEL_8, &channel);
  if (err == ESP_OK) {
    presses = xQueueCreate(8, sizeof(Kd1KeyPress));
    // Oneshot reads mask local interrupts. Leave the LCD/GDMA ISR core free.
    BaseType_t adc_core = (xPortGetCoreID() + 1) % portNUM_PROCESSORS;
    if (presses &&
        xTaskCreatePinnedToCore(sample_keys, "kd1_keys", 3072, adc, 2, NULL, adc_core) == pdPASS) {
      ESP_LOGI("KD1", "GPIO19 buttons ready");
      return;
    }
    err = ESP_ERR_NO_MEM;
  }
  if (presses)
    vQueueDelete(presses);
  presses = NULL;
  if (adc)
    adc_oneshot_del_unit(adc);
  ESP_LOGE("KD1", "Button initialization failed: %s", esp_err_to_name(err));
}

bool kd1_take_key(Kd1KeyPress* press) {
  return presses && xQueueReceive(presses, press, 0) == pdTRUE;
}
