#include <cstdio>
#include <vector>

#include "drivers/Hrs3300.h"
#include <task.h>

using Pinetime::Drivers::Hrs3300;
using Pinetime::Drivers::TwiMaster;

namespace {
  int failures = 0;

  void Check(bool condition, const char* expression, int line) {
    if (!condition) {
      std::printf("  FAIL line %d: %s\n", line, expression);
      failures++;
    }
  }

#define CHECK(condition) Check((condition), #condition, __LINE__)

  void FailedReadIsNotDecoded() {
    std::printf("a failed TWI read is not decoded as sensor data\n");
    TwiMaster twi;
    twi.readResults = {TwiMaster::ErrorCodes::TransactionFailed};
    twi.readPayload = std::vector<uint8_t>(8, 0xff);
    Hrs3300 sensor(twi, 0x48);

    Hrs3300::PackedHrsAls data {0x1234, 0x56789};
    const bool success = sensor.ReadHrsAls(data);

    std::printf("  success=%d hrs=%u als=%u after a failed read\n", success, data.hrs, data.als);
    CHECK(!success);
    CHECK(data.hrs == 0x1234);
    CHECK(data.als == 0x56789);
  }

  void EnableAndDisableAbortAfterReadFailure() {
    std::printf("Enable and Disable abort their read-modify-write after a read failure\n");
    {
      TwiMaster twi;
      twi.readResults = {TwiMaster::ErrorCodes::TransactionFailed};
      Hrs3300 sensor(twi, 0x48);
      sensor.Enable();
      CHECK(twi.writeCalls.empty());
    }
    {
      TwiMaster twi;
      twi.readResults = {TwiMaster::ErrorCodes::TransactionFailed};
      Hrs3300 sensor(twi, 0x48);
      sensor.Disable();
      CHECK(twi.writeCalls.empty());
    }
  }

  void EnableAndDisableAbortAfterWriteFailure() {
    std::printf("Enable and Disable do not issue their second write after the first fails\n");
    {
      TwiMaster twi;
      twi.readResults = {TwiMaster::ErrorCodes::NoError};
      twi.readPayload = {0};
      twi.writeResults = {TwiMaster::ErrorCodes::TransactionFailed, TwiMaster::ErrorCodes::NoError};
      Hrs3300 sensor(twi, 0x48);
      sensor.Enable();
      CHECK(twi.writeCalls.size() == 1);
    }
    {
      TwiMaster twi;
      twi.readResults = {TwiMaster::ErrorCodes::NoError};
      twi.readPayload = {0};
      twi.writeResults = {TwiMaster::ErrorCodes::TransactionFailed, TwiMaster::ErrorCodes::NoError};
      Hrs3300 sensor(twi, 0x48);
      sensor.Disable();
      CHECK(twi.writeCalls.size() == 1);
    }
  }

  void SuccessfulReadUnpacksEveryExposedBit() {
    std::printf("a successful read unpacks the HRS and 17-bit ALS fields\n");
    TwiMaster twi;
    twi.readResults = {TwiMaster::ErrorCodes::NoError};
    twi.readPayload = {0x12, 0x34, 0xab, 0x00, 0x00, 0xcd, 0x05, 0x0e};
    Hrs3300 sensor(twi, 0x48);

    Hrs3300::PackedHrsAls data {};
    const bool success = sensor.ReadHrsAls(data);

    CHECK(success);
    CHECK(data.hrs == 0x34be);
    CHECK(data.als == 0x6895);
  }

  void InitUsesMillisecondsAndStopsAfterAWriteFailure() {
    std::printf("Init delays in milliseconds and does not continue after a failed write\n");
    TestTasks::Delays().clear();
    TwiMaster twi;
    // Disable cannot read the enable register. Init still tries its explicit disabled-state write,
    // but that failure must prevent all later configuration writes.
    twi.readResults = {TwiMaster::ErrorCodes::TransactionFailed};
    twi.writeResults = {TwiMaster::ErrorCodes::TransactionFailed, TwiMaster::ErrorCodes::NoError};
    Hrs3300 sensor(twi, 0x48);

    sensor.Init();

    CHECK((TestTasks::Delays() == std::vector<TickType_t> {pdMS_TO_TICKS(100)}));
    CHECK(pdMS_TO_TICKS(100) == 102);
    CHECK(twi.writeCalls.size() == 1);
  }
}

int main() {
  FailedReadIsNotDecoded();
  EnableAndDisableAbortAfterReadFailure();
  EnableAndDisableAbortAfterWriteFailure();
  SuccessfulReadUnpacksEveryExposedBit();
  InitUsesMillisecondsAndStopsAfterAWriteFailure();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all passed\n");
  return 0;
}
