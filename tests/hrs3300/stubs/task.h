#pragma once

#include <vector>
#include <FreeRTOS.h>

namespace TestTasks {
  inline std::vector<TickType_t>& Delays() {
    static std::vector<TickType_t> delays;
    return delays;
  }
}

inline void vTaskDelay(TickType_t delay) {
  TestTasks::Delays().push_back(delay);
}
