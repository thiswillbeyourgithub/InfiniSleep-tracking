#pragma once

#include <cstdint>
#include <deque>
#include <vector>

namespace Pinetime {
  namespace Controllers {
    class Ppg {
    public:
      enum class WindowStatus { NoWindow, Valid, Invalid, Artifact, HeldBack };

      static constexpr uint32_t deltaTms = 100;

      int8_t Preprocess(uint16_t hrs, uint32_t als);
      int HeartRate();
      WindowStatus Status() const;
      uint8_t Uncertainty() const;
      uint32_t WindowSerial() const;
      void Reset(bool keepAverage);
      void SetArtifactRejection(bool enabled);
    };
  }
}

namespace TestPpg {
  using Pinetime::Controllers::Ppg;

  struct Step {
    int8_t ambient = 0;
    uint8_t heartRate = 0;
    uint8_t uncertainty = 0;
    Ppg::WindowStatus status = Ppg::WindowStatus::NoWindow;
    uint32_t serial = 0;
  };

  inline std::deque<Step>& Steps() {
    static std::deque<Step> steps;
    return steps;
  }

  inline Step& Current() {
    static Step current;
    return current;
  }

  inline int& UnexpectedReads() {
    static int reads = 0;
    return reads;
  }

  inline int& HeartRateCalls() {
    static int calls = 0;
    return calls;
  }

  inline int& ResetCalls() {
    static int calls = 0;
    return calls;
  }

  inline std::vector<bool>& ArtifactRejection() {
    static std::vector<bool> settings;
    return settings;
  }
}

namespace Pinetime {
  namespace Controllers {
    inline int8_t Ppg::Preprocess(uint16_t, uint32_t) {
      if (TestPpg::Steps().empty()) {
        TestPpg::UnexpectedReads()++;
        TestPpg::Current() = {};
        return 0;
      }
      TestPpg::Current() = TestPpg::Steps().front();
      TestPpg::Steps().pop_front();
      return TestPpg::Current().ambient;
    }

    inline int Ppg::HeartRate() {
      TestPpg::HeartRateCalls()++;
      return TestPpg::Current().heartRate;
    }

    inline Ppg::WindowStatus Ppg::Status() const {
      return TestPpg::Current().status;
    }

    inline uint8_t Ppg::Uncertainty() const {
      return TestPpg::Current().uncertainty;
    }

    inline uint32_t Ppg::WindowSerial() const {
      return TestPpg::Current().serial;
    }

    inline void Ppg::Reset(bool) {
      TestPpg::ResetCalls()++;
    }

    inline void Ppg::SetArtifactRejection(bool enabled) {
      TestPpg::ArtifactRejection().push_back(enabled);
    }
  }
}
