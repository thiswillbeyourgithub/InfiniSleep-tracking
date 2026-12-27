#pragma once

#include "../../stubs/task.h"

inline TickType_t xTaskGetTickCountFromISR() {
  return TestClock::Ticks();
}
