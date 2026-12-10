#pragma once
#include <algorithm>

#include "driver/uart.h"
#include "esp_timer.h"

namespace fold {
struct UartBatch {
  int64_t received;
  size_t bytes;
};
// Drain a bounded snapshot. A continuously busy port must still yield a UI
// turn, and bytes received while drawing remain in the interrupt-driven ring.
template <typename Consume> UartBatch readUartBatch(Consume consume) {
  uint8_t bytes[512];
  int n = uart_read_bytes(UART_NUM_0, bytes, 1, 1);
  UartBatch result{esp_timer_get_time(), 0};
  size_t queued = 0;
  if (n > 0)
    uart_get_buffered_data_len(UART_NUM_0, &queued);
  while (n > 0) {
    result.bytes += n;
    for (int i = 0; i < n; ++i)
      consume(bytes[i], result.received);
    if (!queued)
      break;
    n = uart_read_bytes(UART_NUM_0, bytes, std::min(queued, sizeof bytes), 0);
    if (n > 0)
      queued -= n;
  }
  return result;
}
}
