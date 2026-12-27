#pragma once

#include <cstdint>
#include <vector>

using nrf_saadc_value_t = int16_t;
using nrf_saadc_input_t = uint8_t;

struct nrfx_saadc_config_t {
  int unused;
};

#define NRFX_SAADC_DEFAULT_CONFIG                                                                                                          \
  { 0 }

constexpr int NRF_SAADC_RESISTOR_DISABLED = 0;
constexpr int NRF_SAADC_GAIN1_4 = 0;
constexpr int NRF_SAADC_REFERENCE_INTERNAL = 0;
constexpr int NRF_SAADC_ACQTIME_40US = 0;
constexpr int NRF_SAADC_MODE_SINGLE_ENDED = 0;
constexpr int NRF_SAADC_BURST_ENABLED = 0;
constexpr nrf_saadc_input_t NRF_SAADC_INPUT_AIN7 = 7;
constexpr nrf_saadc_input_t NRF_SAADC_INPUT_DISABLED = 0;

struct nrf_saadc_channel_config_t {
  int resistor_p;
  int resistor_n;
  int gain;
  int reference;
  int acq_time;
  int mode;
  int burst;
  nrf_saadc_input_t pin_p;
  nrf_saadc_input_t pin_n;
};

constexpr int NRFX_SAADC_EVT_DONE = 1;

struct nrfx_saadc_evt_t {
  int type;

  struct {
    struct {
      nrf_saadc_value_t* p_buffer;
    } done;
  } data;
};

using nrfx_saadc_event_handler_t = void (*)(const nrfx_saadc_evt_t* event);

namespace TestSaadc {
  inline nrfx_saadc_event_handler_t& Handler() {
    static nrfx_saadc_event_handler_t handler = nullptr;
    return handler;
  }

  inline nrf_saadc_value_t& NextRaw() {
    static nrf_saadc_value_t raw = 0;
    return raw;
  }

  inline int& SampleResult() {
    static int result = 0;
    return result;
  }

  inline bool& CompleteSynchronously() {
    static bool complete = true;
    return complete;
  }

  inline int& SampleCalls() {
    static int calls = 0;
    return calls;
  }

  inline int& UninitCalls() {
    static int calls = 0;
    return calls;
  }

  inline std::vector<int>& Errors() {
    static std::vector<int> errors;
    return errors;
  }

  inline void RecordError(int error) {
    if (error != 0) {
      Errors().push_back(error);
    }
  }

  inline void Reset() {
    Handler() = nullptr;
    NextRaw() = 0;
    SampleResult() = 0;
    CompleteSynchronously() = true;
    SampleCalls() = 0;
    UninitCalls() = 0;
    Errors().clear();
  }
}

#ifndef APP_ERROR_CHECK
  #define APP_ERROR_CHECK(code)                                                                                                            \
    do {                                                                                                                                   \
      TestSaadc::RecordError((code));                                                                                                      \
    } while (0)
#endif

inline int nrfx_saadc_init(const nrfx_saadc_config_t*, nrfx_saadc_event_handler_t handler) {
  TestSaadc::Handler() = handler;
  return 0;
}

inline void nrfx_saadc_uninit() {
  TestSaadc::UninitCalls()++;
}

inline int nrfx_saadc_channel_init(int, const nrf_saadc_channel_config_t*) {
  return 0;
}

inline int nrfx_saadc_buffer_convert(nrf_saadc_value_t*, int) {
  return 0;
}

inline int nrfx_saadc_sample() {
  TestSaadc::SampleCalls()++;
  if (TestSaadc::SampleResult() != 0) {
    return TestSaadc::SampleResult();
  }
  if (TestSaadc::CompleteSynchronously() && TestSaadc::Handler() != nullptr) {
    nrf_saadc_value_t raw = TestSaadc::NextRaw();
    nrfx_saadc_evt_t event = {};
    event.type = NRFX_SAADC_EVT_DONE;
    event.data.done.p_buffer = &raw;
    TestSaadc::Handler()(&event);
  }
  return 0;
}
