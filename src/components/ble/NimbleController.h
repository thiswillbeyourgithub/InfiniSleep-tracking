#pragma once

#include <cstdint>

#define min // workaround: nimble's min/max macros conflict with libstdc++
#define max
#include <host/ble_gap.h>
#undef max
#undef min
#include "components/ble/AlertNotificationClient.h"
#include "components/ble/BondStorage.h"
#include "components/ble/AlertNotificationService.h"
#include "components/ble/BatteryInformationService.h"
#include "components/ble/CurrentTimeClient.h"
#include "components/ble/CurrentTimeService.h"
#include "components/ble/DeviceInformationService.h"
#include "components/ble/DfuService.h"
#include "components/ble/FSService.h"
#include "components/ble/HeartRateService.h"
#include "components/ble/ImmediateAlertService.h"
#include "components/ble/MusicService.h"
#include "components/ble/NavigationService.h"
#include "components/ble/ServiceDiscovery.h"
#include "components/ble/MotionService.h"
#include "components/ble/SimpleWeatherService.h"
#include "components/ble/ActivityLogService.h"
#include "components/ble/EventLogService.h"
#include "components/fs/FS.h"

namespace Pinetime {
  namespace Drivers {
    class SpiNorFlash;
  }

  namespace System {
    class SystemTask;
  }

  namespace Controllers {
    class Ble;
    class DateTime;
    class NotificationManager;

    class NimbleController {

    public:
      NimbleController(Pinetime::System::SystemTask& systemTask,
                       Ble& bleController,
                       DateTime& dateTimeController,
                       NotificationManager& notificationManager,
                       Battery& batteryController,
                       Pinetime::Drivers::SpiNorFlash& spiNorFlash,
                       HeartRateController& heartRateController,
                       MotionController& motionController,
                       ActivityLogProvider& activityLogProvider,
                       EventLogProvider& eventLogProvider,
                       LogSlots& logSlots,
                       FS& fs);
      void Init();
      void StartAdvertising();
      int OnGAPEvent(ble_gap_event* event);
      void StartDiscovery();

      Pinetime::Controllers::MusicService& music() {
        return musicService;
      };

      Pinetime::Controllers::NavigationService& navigation() {
        return navService;
      };

      Pinetime::Controllers::AlertNotificationService& alertService() {
        return anService;
      };

      Pinetime::Controllers::SimpleWeatherService& weather() {
        return weatherService;
      };

      Pinetime::Controllers::ActivityLogService& activityLog() {
        return activityLogService;
      };

      uint16_t connHandle();
      void NotifyBatteryLevel(uint8_t level, uint16_t voltage);

      void RestartFastAdv() {
        fastAdvCount = 0;
      };

      void EnableRadio();
      void DisableRadio();

    private:
      void ClearPairingKey();
      void ResetConnectionServices();
      void PersistBond(const ble_addr_t& peerAddr);
      void RestoreBond();
      void ScheduleBondPersist(const struct ble_gap_conn_desc& desc);
      void ScheduleBondDelete();
      void QueueBondEvent();
      void WakeFlashForBond();
      void ReleaseFlashForBond();
      static void OnBondPersistEvent(struct ble_npl_event* event);

      static constexpr const char* deviceName = "InfiniTime";
      Pinetime::System::SystemTask& systemTask;
      Ble& bleController;
      DateTime& dateTimeController;
      Pinetime::Drivers::SpiNorFlash& spiNorFlash;
      FS& fs;
      BondStorage bondStorage;
      DfuService dfuService;

      DeviceInformationService deviceInformationService;
      CurrentTimeClient currentTimeClient;
      AlertNotificationService anService;
      AlertNotificationClient alertNotificationClient;
      CurrentTimeService currentTimeService;
      MusicService musicService;
      SimpleWeatherService weatherService;
      NavigationService navService;
      BatteryInformationService batteryInformationService;
      ImmediateAlertService immediateAlertService;
      HeartRateService heartRateService;
      MotionService motionService;
      ActivityLogService activityLogService;
      EventLogService eventLogService;
      FSService fsService;
      ServiceDiscovery serviceDiscovery;

      uint8_t addrType;
      uint16_t connectionHandle = BLE_HS_CONN_HANDLE_NONE;
      uint8_t fastAdvCount = 0;
      bool pairingKeyPending = false;

      // The GAP callback runs before NimBLE writes newly paired keys to its RAM store. The event
      // is put on the host queue so the save runs after the current HCI event, including that
      // write and the subscription transfer, has finished.
      struct ble_npl_event bondPersistEvent;
      ble_addr_t bondPeerAddr = {};
      uint16_t bondConnHandle = BLE_HS_CONN_HANDLE_NONE;
      bool bondPersistPending = false;
      bool bondDeletePending = false;
    };

    static NimbleController* nptr;
  }
}
