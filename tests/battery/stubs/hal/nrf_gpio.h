#pragma once

#include <cstdint>
#include <map>

using nrf_gpio_pin_pull_t = int;
#define GPIO_PIN_CNF_PULL_Disabled (0)

namespace TestGpio {
  inline std::map<uint32_t, uint32_t>& Levels() {
    static std::map<uint32_t, uint32_t> levels;
    return levels;
  }

  inline void Reset() {
    Levels().clear();
  }

  inline void Set(uint32_t pin, uint32_t level) {
    Levels()[pin] = level;
  }
}

inline void nrf_gpio_cfg_input(uint32_t, nrf_gpio_pin_pull_t) {
}

inline uint32_t nrf_gpio_pin_read(uint32_t pin) {
  const auto found = TestGpio::Levels().find(pin);
  // An unconfigured input is inactive in these tests. Both battery signals are active low.
  return found == TestGpio::Levels().end() ? 1u : found->second;
}
