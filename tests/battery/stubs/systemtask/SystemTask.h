#pragma once

#include <vector>
#include <FreeRTOS.h>
#include <task.h>
#include "systemtask/Messages.h"

namespace Pinetime {
  namespace System {
    class SystemTask {
    public:
      void PushMessage(Messages message) {
        messages.push_back(message);
      }

      std::vector<Messages> messages;
    };
  }
}
