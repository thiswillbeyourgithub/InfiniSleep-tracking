#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace Pinetime {
  namespace Drivers {
    class TwiMaster {
    public:
      enum class ErrorCodes { NoError, TransactionFailed };

      struct WriteCall {
        uint8_t reg;
        uint8_t value;
      };

      ErrorCodes Read(uint8_t, uint8_t reg, uint8_t* buffer, size_t size) {
        readRegisters.push_back(reg);
        const auto result = readResults.empty() ? ErrorCodes::NoError : readResults.front();
        if (!readResults.empty()) {
          readResults.pop_front();
        }
        std::fill(buffer, buffer + size, 0);
        std::copy_n(readPayload.begin(), std::min(size, readPayload.size()), buffer);
        return result;
      }

      ErrorCodes Write(uint8_t, uint8_t reg, const uint8_t* data, size_t size) {
        writeCalls.push_back({reg, size == 0 ? uint8_t {0} : data[0]});
        const auto result = writeResults.empty() ? ErrorCodes::NoError : writeResults.front();
        if (!writeResults.empty()) {
          writeResults.pop_front();
        }
        return result;
      }

      std::deque<ErrorCodes> readResults;
      std::deque<ErrorCodes> writeResults;
      std::vector<uint8_t> readPayload;
      std::vector<uint8_t> readRegisters;
      std::vector<WriteCall> writeCalls;
    };
  }
}
