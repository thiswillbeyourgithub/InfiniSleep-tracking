#pragma once

#include <cstdint>

namespace Pinetime {
  namespace Drivers {
    class Hrs3300 {
    public:
      struct PackedHrsAls {
        uint16_t hrs;
        uint32_t als;
      };

      void Enable() {
        enableCalls++;
      }

      void Disable() {
        disableCalls++;
      }

      PackedHrsAls ReadHrsAls() {
        readCalls++;
        return {1000, 2000};
      }

      int enableCalls = 0;
      int disableCalls = 0;
      int readCalls = 0;
    };
  }
}
