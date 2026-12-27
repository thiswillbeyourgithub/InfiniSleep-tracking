#pragma once

#include <mutex>
#include "FreeRTOS.h"

// A real host mutex lets ThreadSanitizer check the controller's lock placement. All fixtures share
// one host mutex; tests either use one controller at a time or intend to serialize these threads.
using SemaphoreHandle_t = std::mutex*;

inline SemaphoreHandle_t xSemaphoreCreateMutex() {
  static std::mutex mutex;
  return &mutex;
}

inline int xSemaphoreTake(SemaphoreHandle_t mutex, TickType_t) {
  if (mutex == nullptr) {
    return pdFALSE;
  }
  mutex->lock();
  return pdTRUE;
}

inline int xSemaphoreGive(SemaphoreHandle_t mutex) {
  if (mutex == nullptr) {
    return pdFALSE;
  }
  mutex->unlock();
  return pdTRUE;
}
