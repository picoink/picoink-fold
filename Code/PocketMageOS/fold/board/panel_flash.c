#include "panel_flash.h"

#include "esp_check.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static SemaphoreHandle_t guard;
void fold_scan_guard_init(void) {
  SemaphoreHandle_t lock = xSemaphoreCreateRecursiveMutex();
  ESP_ERROR_CHECK(lock ? ESP_OK : ESP_ERR_NO_MEM);
  __atomic_store_n(&guard, lock, __ATOMIC_RELEASE);
}
static SemaphoreHandle_t acquire(void) {
  SemaphoreHandle_t lock = __atomic_load_n(&guard, __ATOMIC_ACQUIRE);
  if (lock)
    xSemaphoreTakeRecursive(lock, portMAX_DELAY);
  return lock;
}
static void release(SemaphoreHandle_t lock) {
  if (lock)
    xSemaphoreGiveRecursive(lock);
}
void fold_scan_guard_enter(void) {
  acquire();
}
void fold_scan_guard_leave(void) {
  release(guard);
}

// Interlock individual partition operations, not a complete file save. The
// panel can acquire the bus between consecutive FAT / wear-levelling writes.
#define WRAP_TRANSFER(name, buffer_type)                                                        \
  esp_err_t __real_##name(const esp_partition_t*, size_t, buffer_type, size_t);                 \
  esp_err_t __wrap_##name(const esp_partition_t* p, size_t offset, buffer_type buf, size_t n) { \
    SemaphoreHandle_t lock = acquire();                                                         \
    esp_err_t result = __real_##name(p, offset, buf, n);                                        \
    release(lock);                                                                              \
    return result;                                                                              \
  }
WRAP_TRANSFER(esp_partition_read, void*)
WRAP_TRANSFER(esp_partition_read_raw, void*)
WRAP_TRANSFER(esp_partition_write, const void*)
WRAP_TRANSFER(esp_partition_write_raw, const void*)
esp_err_t __real_esp_partition_erase_range(const esp_partition_t*, size_t, size_t);
esp_err_t __wrap_esp_partition_erase_range(const esp_partition_t* p, size_t offset, size_t size) {
  SemaphoreHandle_t lock = acquire();
  esp_err_t result = __real_esp_partition_erase_range(p, offset, size);
  release(lock);
  return result;
}
