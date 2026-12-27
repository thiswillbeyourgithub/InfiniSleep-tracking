#pragma once

#include <cstdint>
#include <deque>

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

      bool ReadHrsAls(PackedHrsAls& out) {
        readCalls++;
        const bool success = readResults.empty() ? true : readResults.front();
        if (!readResults.empty()) {
          readResults.pop_front();
        }
        if (!success) {
          return false;
        }
        out = {1000, 2000};
        return true;
      }

      int enableCalls = 0;
      int disableCalls = 0;
      int readCalls = 0;
      std::deque<bool> readResults;
    };
  }
}
