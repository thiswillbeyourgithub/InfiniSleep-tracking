#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "components/ble/HeartRateService.h"
#include "components/ble/NimbleController.h"
#include "components/heartrate/HeartRateController.h"
#include <nrf_log.h>

using Pinetime::Controllers::HeartRateController;
using Pinetime::Controllers::HeartRateService;
using Pinetime::Controllers::NimbleController;

namespace TestBle {
  constexpr uint16_t characteristicHandle = 42;
  constexpr int poolSize = 4;

  int appendResult = 0;
  int appendCalls = 0;
  int allocationCalls = 0;
  int notifyCalls = 0;
  int freeCalls = 0;
  int notifyResult = 0;
  bool failAllocation = false;
  os_mbuf pool[poolSize];
  int poolIndex = 0;
  uint16_t lastConnectionHandle = 0;
  uint16_t lastAttributeHandle = 0;
  uint8_t lastNotification[2] = {};

  void Reset() {
    appendResult = 0;
    appendCalls = 0;
    allocationCalls = 0;
    notifyCalls = 0;
    freeCalls = 0;
    notifyResult = 0;
    failAllocation = false;
    for (auto& mbuf : pool) {
      mbuf = os_mbuf {};
    }
    poolIndex = 0;
    lastConnectionHandle = 0;
    lastAttributeHandle = 0;
    std::memset(lastNotification, 0, sizeof(lastNotification));
  }

  int LiveAllocations() {
    int count = 0;
    for (const auto& mbuf : pool) {
      if (mbuf.allocated && !mbuf.consumed) {
        count++;
      }
    }
    return count;
  }
}

int ble_gatts_count_cfg(const ble_gatt_svc_def*) {
  return 0;
}

int ble_gatts_add_svcs(const ble_gatt_svc_def* services) {
  for (const auto* service = services; service->type != 0; service++) {
    for (const auto* characteristic = service->characteristics; characteristic != nullptr && characteristic->uuid != nullptr;
         characteristic++) {
      if (characteristic->val_handle != nullptr) {
        *characteristic->val_handle = TestBle::characteristicHandle;
      }
    }
  }
  return 0;
}

int os_mbuf_append(os_mbuf* om, const void* data, uint16_t length) {
  TestBle::appendCalls++;
  if (TestBle::appendResult != 0) {
    return TestBle::appendResult;
  }
  if (om == nullptr || om->size + length > sizeof(om->data)) {
    return -1;
  }
  std::memcpy(om->data + om->size, data, length);
  om->size += length;
  return 0;
}

void os_mbuf_free_chain(os_mbuf* om) {
  TestBle::freeCalls++;
  if (om != nullptr) {
    om->consumed = true;
  }
}

os_mbuf* ble_hs_mbuf_from_flat(const void* data, uint16_t length) {
  TestBle::allocationCalls++;
  if (TestBle::failAllocation || TestBle::poolIndex >= TestBle::poolSize || length > sizeof(os_mbuf::data)) {
    return nullptr;
  }
  auto& om = TestBle::pool[TestBle::poolIndex++];
  om.allocated = true;
  om.size = length;
  std::memcpy(om.data, data, length);
  return &om;
}

int ble_gattc_notify_custom(uint16_t connectionHandle, uint16_t attributeHandle, os_mbuf* om) {
  TestBle::notifyCalls++;
  TestBle::lastConnectionHandle = connectionHandle;
  TestBle::lastAttributeHandle = attributeHandle;
  if (om != nullptr) {
    // NimBLE consumes the supplied mbuf regardless of the notification result.
    om->consumed = true;
    std::memcpy(TestBle::lastNotification, om->data, sizeof(TestBle::lastNotification));
  }
  return TestBle::notifyResult;
}

namespace {
  int failures = 0;

  void Check(bool condition, const char* expression, int line) {
    if (!condition) {
      std::printf("  FAIL line %d: %s\n", line, expression);
      failures++;
    }
  }

#define CHECK(condition) Check((condition), #condition, __LINE__)

  struct Fixture {
    NimbleController nimble;
    HeartRateController controller;
    HeartRateService service;
    os_mbuf readMbuf {};
    ble_gatt_access_ctxt context {};

    Fixture() : service {nimble, controller} {
      TestBle::Reset();
      TestLog::InfoCalls() = 0;
      service.Init();
      context.om = &readMbuf;
    }

    int Read(uint16_t attributeHandle = TestBle::characteristicHandle) {
      readMbuf.size = 0;
      return service.OnHeartRateRequested(attributeHandle, &context);
    }
  };

  void ReadRejectsAValueThatIsNotLive() {
    std::printf("a BLE read rejects a value that is not from a running measurement\n");
    Fixture f;
    f.controller.heartRate = 72;
    f.controller.live = false;

    const int result = f.Read();

    CHECK(result == BLE_ATT_ERR_UNLIKELY);
    CHECK(f.controller.liveHeartRateCalls == 1);
    CHECK(f.controller.heartRateCalls == 0);
    CHECK(TestBle::appendCalls == 0);
  }

  void ReadReturnsOneLiveSnapshot() {
    std::printf("a BLE read returns the flags and value from one live snapshot\n");
    Fixture f;
    f.controller.heartRate = 72;
    f.controller.live = true;

    const int result = f.Read();

    CHECK(result == 0);
    CHECK(f.controller.liveHeartRateCalls == 1);
    CHECK(f.controller.heartRateCalls == 0);
    CHECK(TestBle::appendCalls == 1);
    CHECK(f.readMbuf.size == 2);
    CHECK(f.readMbuf.data[0] == 0);
    CHECK(f.readMbuf.data[1] == 72);
  }

  void ReadPreservesAppendErrorMapping() {
    std::printf("a BLE read preserves the append failure mapping\n");
    Fixture f;
    f.controller.heartRate = 72;
    f.controller.live = true;
    TestBle::appendResult = -1;

    CHECK(f.Read() == BLE_ATT_ERR_INSUFFICIENT_RES);
    CHECK(f.controller.liveHeartRateCalls == 1);
  }

  void ReadIgnoresAnotherAttribute() {
    std::printf("a BLE read ignores another attribute without touching the controller\n");
    Fixture f;

    CHECK(f.Read(TestBle::characteristicHandle + 1) == 0);
    CHECK(f.controller.liveHeartRateCalls == 0);
    CHECK(f.controller.heartRateCalls == 0);
    CHECK(TestBle::appendCalls == 0);
  }

  void NotificationChecksConnectionBeforeAllocation() {
    std::printf("a notification checks the connection before allocating an mbuf\n");
    Fixture f;
    f.service.SubscribeNotification(TestBle::characteristicHandle);

    for (uint16_t connectionHandle : {uint16_t {0}, BLE_HS_CONN_HANDLE_NONE}) {
      TestBle::Reset();
      TestLog::InfoCalls() = 0;
      f.nimble.connectionHandle = connectionHandle;
      f.service.OnNewHeartRateValue(72);

      CHECK(TestBle::allocationCalls == 0);
      CHECK(TestBle::notifyCalls == 0);
      CHECK(TestBle::LiveAllocations() == 0);
    }
  }

  void NotificationHandlesAllocationFailure() {
    std::printf("a notification does not call NimBLE when mbuf allocation fails\n");
    Fixture f;
    f.service.SubscribeNotification(TestBle::characteristicHandle);
    TestBle::failAllocation = true;

    f.service.OnNewHeartRateValue(72);

    CHECK(TestBle::allocationCalls == 1);
    CHECK(TestBle::notifyCalls == 0);
    CHECK(TestBle::LiveAllocations() == 0);
    CHECK(TestLog::InfoCalls() == 1);
  }

  void NotificationConsumesMbufOnSuccessAndFailure() {
    std::printf("a notification consumes its mbuf exactly once on success and failure\n");
    Fixture f;
    f.service.SubscribeNotification(TestBle::characteristicHandle);

    for (int notifyResult : {0, 2}) {
      TestBle::Reset();
      TestLog::InfoCalls() = 0;
      TestBle::notifyResult = notifyResult;
      f.nimble.connectionHandle = 7;
      f.service.OnNewHeartRateValue(72);

      CHECK(TestBle::allocationCalls == 1);
      CHECK(TestBle::notifyCalls == 1);
      CHECK(TestBle::LiveAllocations() == 0);
      CHECK(TestBle::freeCalls == 0);
      CHECK(TestBle::lastConnectionHandle == 7);
      CHECK(TestBle::lastAttributeHandle == TestBle::characteristicHandle);
      CHECK(TestBle::lastNotification[0] == 0);
      CHECK(TestBle::lastNotification[1] == 72);
      CHECK(TestLog::InfoCalls() == (notifyResult == 0 ? 0 : 1));
    }
  }

  void NotificationRequiresSubscription() {
    std::printf("a notification still requires a subscription\n");
    Fixture f;

    f.service.OnNewHeartRateValue(72);

    CHECK(TestBle::allocationCalls == 0);
    CHECK(TestBle::notifyCalls == 0);
  }

  void ClearSubscriptionNeedsNoAttributeHandle() {
    std::printf("connection cleanup can clear the subscription without an attribute handle\n");
    Fixture f;
    f.service.SubscribeNotification(TestBle::characteristicHandle);

    f.service.ClearSubscription();
    f.service.OnNewHeartRateValue(72);

    CHECK(TestBle::allocationCalls == 0);
    CHECK(TestBle::notifyCalls == 0);
  }
}

int main() {
  ReadRejectsAValueThatIsNotLive();
  ReadReturnsOneLiveSnapshot();
  ReadPreservesAppendErrorMapping();
  ReadIgnoresAnotherAttribute();
  NotificationChecksConnectionBeforeAllocation();
  NotificationHandlesAllocationFailure();
  NotificationConsumesMbufOnSuccessAndFailure();
  NotificationRequiresSubscription();
  ClearSubscriptionNeedsNoAttributeHandle();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all passed\n");
  return 0;
}
