#pragma once

#include <cstdint>
#include <host/ble_gap.h>

namespace Pinetime {
  namespace Controllers {
    class NimbleController {
    public:
      uint16_t connHandle() {
        return connectionHandle;
      }

      uint16_t connectionHandle = 7;
    };
  }
}
