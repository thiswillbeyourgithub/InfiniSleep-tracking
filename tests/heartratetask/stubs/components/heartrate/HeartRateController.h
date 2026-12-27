#pragma once

#include <cstdint>
#include <vector>

namespace Pinetime {
  namespace Applications {
    class HeartRateTask;
  }

  namespace Controllers {
    class HeartRateController {
    public:
      enum class States { NotEnoughData, NoTouch, Running, Stopped };

      struct UpdateRecord {
        States state;
        uint8_t heartRate;
        uint8_t uncertainty;
        uint32_t generation;
        uint32_t windowSerial;
      };

      void SetHeartRateTask(Applications::HeartRateTask*) {
      }

      uint32_t Generation() const {
        return generation;
      }

      bool IsWearerWatching() const {
        return wearerWatching;
      }

      void Update(States newState, uint8_t heartRate, uint8_t uncertainty, uint32_t generation, uint32_t windowSerial) {
        updates.push_back({newState, heartRate, uncertainty, generation, windowSerial});
      }

      uint32_t generation = 7;
      bool wearerWatching = false;
      std::vector<UpdateRecord> updates;
    };
  }
}
