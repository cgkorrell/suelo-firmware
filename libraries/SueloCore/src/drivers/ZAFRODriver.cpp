#include "ZAFRODriver.h"

namespace suelo {
// Out-of-line, non-inlined ISR entry points. Preserve the original ring buffer
// and timing behavior; do not emit inline IRAM functions in sketch objects.
void IRAM_ATTR __attribute__((noinline)) ZAFRODriver::edgeThunk(void* arg) {
  static_cast<ZAFRODriver*>(arg)->edge();
}

void IRAM_ATTR __attribute__((noinline)) ZAFRODriver::edge() {
  const uint32_t t = (uint32_t)esp_timer_get_time();
  const uint8_t l = digitalRead(ZAFRO_RX);
  portENTER_CRITICAL_ISR(&mux);
  const unsigned n = (wr + 1) % Q;
  if (n == rd) {
    ++drops;
  } else {
    ring[wr].t = t;
    ring[wr].level = l;
    wr = n;
  }
  portEXIT_CRITICAL_ISR(&mux);
}
} // namespace suelo
