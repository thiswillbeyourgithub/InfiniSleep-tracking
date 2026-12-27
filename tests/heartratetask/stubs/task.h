#pragma once

#include <FreeRTOS.h>
#include <cstdint>
#include <vector>

using BaseType_t = int;
using UBaseType_t = unsigned int;
using TaskHandle_t = void*;
using TaskFunction_t = void (*)(void*);

namespace TestTasks {
  inline std::vector<TickType_t>& Delays() {
    static std::vector<TickType_t> delays;
    return delays;
  }

  inline int& CreateCalls() {
    static int calls = 0;
    return calls;
  }
}

inline BaseType_t xTaskCreate(TaskFunction_t, const char*, uint16_t, void*, UBaseType_t, TaskHandle_t* handle) {
  static int task;
  TestTasks::CreateCalls()++;
  *handle = &task;
  return pdPASS;
}

inline void vTaskDelay(TickType_t ticks) {
  TestTasks::Delays().push_back(ticks);
}
