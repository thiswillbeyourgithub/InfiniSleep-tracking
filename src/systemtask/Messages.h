#pragma once
#include <cstdint>

namespace Pinetime {
  namespace System {
    enum class Messages : uint8_t {
      GoToSleep,
      GoToRunning,
      OnNewTime,
      OnNewNotification,
      OnNewCall,
      BleConnected,
      BleFirmwareUpdateStarted,
      BleFirmwareUpdateFinished,
      OnTouchEvent,
      HandleButtonEvent,
      HandleButtonTimerEvent,
      OnDisplayTaskSleeping,
      OnDisplayTaskAOD,
      EnableSleeping,
      DisableSleeping,
      OnNewDay,
      OnNewQuarterHour,
      OnChargingEvent,
      OnPairing,
      PairingFinished,
      SetOffAlarm,
      SetOffWakeAlarm,
      SetOffGradualWake,
      MeasureBatteryTimerExpired,
      BatteryPercentageUpdated,
      StartFileTransfer,
      StopFileTransfer,
      BleRadioEnableToggle,
      SleepTrackerUpdate,
      // The heart rate sensor has had long enough to settle, so the epoch can be recorded.
      SleepTrackerHeartRateReady,
      // Time for one of the background heart rate measurements the wearer asked for in settings.
      HeartRatePollTimerExpired,
      // The heart rate app has a reading. It arrives from the app rather than being noticed here,
      // because a measurement the wearer started is the app's to report and nothing else can tell
      // it apart from one this class started for the log.
      ManualHeartRateMeasured,
      // A sleep session has just started or just ended. Which one is not carried: the message
      // arrives after the controller has switched, so asking it is both shorter and harder to
      // get out of step with.
      SleepTrackerToggled,
      // The wearer says they have not fallen asleep yet, so the session so far was not sleep.
      WearerNotAsleepYet,
    };
  }
}
