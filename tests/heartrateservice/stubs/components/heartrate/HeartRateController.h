#pragma once

#include <cstdint>

namespace Pinetime {
  namespace Controllers {
    class HeartRateService;

    class HeartRateController {
    public:
      void SetService(HeartRateService*) {
      }

      uint8_t HeartRate() const {
        heartRateCalls++;
        return heartRate;
      }

      bool LiveHeartRate(uint8_t& out) const {
        liveHeartRateCalls++;
        if (!live) {
          return false;
        }
        out = heartRate;
        return true;
      }

      bool live = false;
      uint8_t heartRate = 0;
      mutable int heartRateCalls = 0;
      mutable int liveHeartRateCalls = 0;
    };
  }
}
