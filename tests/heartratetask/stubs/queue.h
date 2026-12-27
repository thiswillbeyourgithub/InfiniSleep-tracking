#pragma once

#include "task.h"
#include <cstdint>
#include <deque>
#include <vector>

using QueueHandle_t = void*;

namespace TestQueues {
  struct ReceiveStep {
    bool hasMessage;
    uint8_t message;
  };

  struct ExitLoop {
  };

  inline std::deque<ReceiveStep>& ReceiveSteps() {
    static std::deque<ReceiveStep> steps;
    return steps;
  }

  inline std::vector<TickType_t>& ReceiveDelays() {
    static std::vector<TickType_t> delays;
    return delays;
  }

  inline std::vector<uint8_t>& SentMessages() {
    static std::vector<uint8_t> messages;
    return messages;
  }

  inline std::vector<TickType_t>& SendWaits() {
    static std::vector<TickType_t> waits;
    return waits;
  }

  inline BaseType_t& SendResult() {
    static BaseType_t result = pdPASS;
    return result;
  }

  inline int& IsrSends() {
    static int sends = 0;
    return sends;
  }

  inline int& IsrYields() {
    static int yields = 0;
    return yields;
  }

  inline UBaseType_t& CreatedItemSize() {
    static UBaseType_t size = 0;
    return size;
  }

  inline bool& FailCreation() {
    static bool fail = false;
    return fail;
  }
}

inline QueueHandle_t xQueueCreate(UBaseType_t, UBaseType_t itemSize) {
  static int queue;
  TestQueues::CreatedItemSize() = itemSize;
  return TestQueues::FailCreation() ? nullptr : &queue;
}

inline BaseType_t xQueueReceive(QueueHandle_t, void* message, TickType_t delay) {
  TestQueues::ReceiveDelays().push_back(delay);
  if (TestQueues::ReceiveSteps().empty()) {
    throw TestQueues::ExitLoop {};
  }

  const auto step = TestQueues::ReceiveSteps().front();
  TestQueues::ReceiveSteps().pop_front();
  if (!step.hasMessage) {
    return pdFALSE;
  }
  *static_cast<uint8_t*>(message) = step.message;
  return pdPASS;
}

inline BaseType_t xQueueSend(QueueHandle_t, const void* message, TickType_t wait) {
  TestQueues::SentMessages().push_back(*static_cast<const uint8_t*>(message));
  TestQueues::SendWaits().push_back(wait);
  return TestQueues::SendResult();
}

inline BaseType_t xQueueSendFromISR(QueueHandle_t, const void* message, BaseType_t*) {
  TestQueues::IsrSends()++;
  TestQueues::SentMessages().push_back(*static_cast<const uint8_t*>(message));
  return TestQueues::SendResult();
}

inline void YieldFromIsr(BaseType_t) {
  TestQueues::IsrYields()++;
}

#define portYIELD_FROM_ISR(higherPriorityTaskWoken) YieldFromIsr(higherPriorityTaskWoken)
