#pragma once

#include <cstdlib>

namespace TestLog {
  inline int& InfoCalls() {
    static int calls = 0;
    return calls;
  }

  inline void Info(const char*, ...) {
    InfoCalls()++;
  }

  inline void Assert(bool condition) {
    if (!condition) {
      std::abort();
    }
  }
}

#define NRF_LOG_INFO(...) TestLog::Info(__VA_ARGS__)
#define ASSERT(condition) TestLog::Assert(condition)
