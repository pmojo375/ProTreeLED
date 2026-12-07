#include "frameMetrics.h"
#include <Arduino.h>
namespace FrameMetrics {
namespace {
portMUX_TYPE metricsLock = portMUX_INITIALIZER_UNLOCKED;
Sample metrics;
}
void record(uint32_t render, uint32_t show, uint32_t elapsed, uint32_t budgetMs) {
  portENTER_CRITICAL(&metricsLock);
  metrics.record(render, show, elapsed, budgetMs);
  portEXIT_CRITICAL(&metricsLock);
}
Sample snapshot() {
  portENTER_CRITICAL(&metricsLock);
  const auto copy = metrics;
  portEXIT_CRITICAL(&metricsLock);
  return copy;
}
}
