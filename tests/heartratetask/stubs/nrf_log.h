#pragma once

#include <vector>

constexpr int NRF_ERROR_NO_MEM = 4;

namespace TestErrors {
  inline std::vector<int>& Codes() {
    static std::vector<int> codes;
    return codes;
  }
}

#define APP_ERROR_HANDLER(code)                                                                                                            \
  do {                                                                                                                                     \
    TestErrors::Codes().push_back(code);                                                                                                   \
  } while (0)

#define NRF_LOG_INFO(...)                                                                                                                  \
  do {                                                                                                                                     \
  } while (0)
