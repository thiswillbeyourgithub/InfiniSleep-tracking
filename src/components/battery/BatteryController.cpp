#include "components/battery/BatteryController.h"
#include "drivers/PinMap.h"
#include "utility/AtomicFile.h"
#include <hal/nrf_gpio.h>
#include <nrfx_saadc.h>
#include <algorithm>
#include <cmath>

using namespace Pinetime::Controllers;

Battery* Battery::instance = nullptr;

Battery::Battery() {
  instance = this;
  nrf_gpio_cfg_input(PinMap::Charging, static_cast<nrf_gpio_pin_pull_t> GPIO_PIN_CNF_PULL_Disabled);
}

void Battery::ReadPowerState() {
  const bool wasPowerPresent = isPowerPresent;
  isCharging = (nrf_gpio_pin_read(PinMap::Charging) == 0);
  isPowerPresent = (nrf_gpio_pin_read(PinMap::PowerPresent) == 0);
  // The first sample starts a discharge even when the pin was already absent at boot. Treating
  // the initial false value as a real previous state would skip learning after every reboot on
  // battery, including when a credible termination and curve were restored from flash.
  if (!powerStateInitialized || isPowerPresent != wasPowerPresent) {
    powerStateInitialized = true;
    OnPowerChanged();
  }

  if (isPowerPresent && !isCharging) {
    isFull = true;
  } else if (!isPowerPresent) {
    isFull = false;
  }
}

void Battery::OnPowerChanged() {
  // Always called from the system task, while the ADC interrupt may be reading or feeding the
  // curve: the critical section keeps the two apart.
  //
  // Only marks the file dirty. The charger is usually plugged and unplugged with the screen asleep,
  // when the flash and its SPI bus are powered down, and a write then does not fail but blocks
  // forever until the watchdog resets the watch. The system task calls Flush once it is awake.
  //
  // At most two writes a charge: after plug-in when the discharge taught the curve something,
  // after unplug when the charge moved the termination.
  taskENTER_CRITICAL();
  recoverySampleCount = 0;
  if (isPowerPresent) {
    dirty = learnedCurve.EndDischarge() || dirty;
  } else {
    learnedCurve.StartDischarge();
    dirty = observedTermination != savedTermination || dirty;
  }
  taskEXIT_CRITICAL();
}

void Battery::Init(FS& fs) {
  this->fs = &fs;
  LearnedCurveFile file;
  lfs_file_t handle;
  if (fs.FileOpen(&handle, learnedCurvePath, LFS_O_RDONLY) != LFS_ERR_OK) {
    return;
  }
  const int read = fs.FileRead(&handle, reinterpret_cast<uint8_t*>(&file), sizeof(file));
  fs.FileClose(&handle);
  if (read == sizeof(file) && file.version == learnedCurveVersion) {
    learnedCurve.Restore(file.minutes);
    observedTermination = BatteryCurve::KeptTermination(BatteryCurve::noTerminationSeen, file.observedTermination);
    savedTermination = observedTermination;
  }
}

void Battery::Flush() {
  if (fs == nullptr) {
    return;
  }
  taskENTER_CRITICAL();
  const LearnedCurveFile file {learnedCurveVersion, observedTermination, learnedCurve.Learned()};
  // Clear only for this attempt. A failure restores it below, while a power event or ADC sample
  // during the write can set it again for the next awake pass.
  dirty = false;
  taskEXIT_CRITICAL();

  const bool written = Pinetime::Utility::WriteFileAtomically(*fs,
                                                               learnedCurvePath,
                                                               temporaryLearnedCurvePath,
                                                               reinterpret_cast<const uint8_t*>(&file),
                                                               sizeof(file));

  taskENTER_CRITICAL();
  if (!written) {
    // In particular, do not advance savedTermination: the live file still holds the old image.
    dirty = true;
  } else {
    savedTermination = file.observedTermination;
    // Do not erase a change that arrived while flash was busy. Usually the power event already set
    // dirty; comparing the snapshot also covers a termination updated by the ADC callback.
    dirty = dirty || observedTermination != file.observedTermination || learnedCurve.Learned() != file.minutes;
  }
  taskEXIT_CRITICAL();
}

void Battery::MeasureVoltage() {
  ReadPowerState();

  if (isReading) {
    return;
  }
  // Non blocking read
  isReading = true;
  SaadcInit();

  // A sample that cannot start has no DONE event to clear isReading. Release the peripheral here
  // so the next timer tick can retry instead of leaving every later measurement blocked forever.
  if (nrfx_saadc_sample() != 0) {
    nrfx_saadc_uninit();
    isReading = false;
  }
}

void Battery::AdcCallbackStatic(nrfx_saadc_evt_t const* event) {
  instance->SaadcEventHandler(event);
}

void Battery::SaadcInit() {
  nrfx_saadc_config_t adcConfig = NRFX_SAADC_DEFAULT_CONFIG;
  APP_ERROR_CHECK(nrfx_saadc_init(&adcConfig, AdcCallbackStatic));

  nrf_saadc_channel_config_t adcChannelConfig = {.resistor_p = NRF_SAADC_RESISTOR_DISABLED,
                                                 .resistor_n = NRF_SAADC_RESISTOR_DISABLED,
                                                 .gain = NRF_SAADC_GAIN1_4,
                                                 .reference = NRF_SAADC_REFERENCE_INTERNAL,
                                                 .acq_time = NRF_SAADC_ACQTIME_40US,
                                                 .mode = NRF_SAADC_MODE_SINGLE_ENDED,
                                                 .burst = NRF_SAADC_BURST_ENABLED,
                                                 .pin_p = batteryVoltageAdcInput,
                                                 .pin_n = NRF_SAADC_INPUT_DISABLED};
  APP_ERROR_CHECK(nrfx_saadc_channel_init(0, &adcChannelConfig));
  APP_ERROR_CHECK(nrfx_saadc_buffer_convert(&saadc_value, 1));
}

void Battery::SaadcEventHandler(nrfx_saadc_evt_t const* p_event) {
  if (p_event->type == NRFX_SAADC_EVT_DONE) {

    APP_ERROR_CHECK(nrfx_saadc_buffer_convert(&saadc_value, 1));

    // A hardware voltage divider divides the battery voltage by 2
    // ADC gain is 1/4
    // thus adc_voltage = battery_voltage / 2 * gain = battery_voltage / 8
    // reference_voltage is 600mV
    // p_event->data.done.p_buffer[0] = (adc_voltage / reference_voltage) * 1024
    voltage = p_event->data.done.p_buffer[0] * (8 * 600) / 1024;

    if (isFull) {
      // Charging has stopped with the charger still holding the cell, so this reading is the
      // charger's termination voltage as this watch measures it. Comparing it against the voltage
      // a charger really terminates at gives the error in the divider and the ADC reference, and
      // every later reading is corrected by it.
      observedTermination = BatteryCurve::KeptTermination(observedTermination, voltage);
    }

    uint8_t newPercent = 100;
    if (!isFull) {
      // max. voltage while charging is higher than when discharging
      const TickType_t now = xTaskGetTickCountFromISR();
      // Learning needs the calibrated scale it will later be read on, so not before the first
      // finished charge, which a discharge worth learning from starts with anyway.
      if (!isPowerPresent && BatteryCurve::IsCredibleTermination(observedTermination)) {
        learnedCurve.OnSample(Voltage(), (now - lastSampleTick) / configTICK_RATE_HZ);
      }
      lastSampleTick = now;
      newPercent = std::min(learnedCurve.Percent(Voltage()),
                            isCharging ? uint8_t {99} : uint8_t {100});
    }

    // A discharge drop is real information and stays immediate. A single higher reading can be
    // noise or a brief recovery, so require three consecutive higher computations before moving
    // back up. Equal readings break the run. Powered increases remain immediate because charging
    // is expected to raise the level.
    bool updatePercent = firstMeasurement;
    if (!firstMeasurement) {
      if (isPowerPresent) {
        updatePercent = newPercent > percentRemaining;
        recoverySampleCount = 0;
      } else if (newPercent < percentRemaining) {
        updatePercent = true;
        recoverySampleCount = 0;
      } else if (newPercent > percentRemaining) {
        recoverySampleCount++;
        updatePercent = recoverySampleCount >= recoverySamplesRequired;
      } else {
        recoverySampleCount = 0;
      }
    }

    if (updatePercent) {
      firstMeasurement = false;
      recoverySampleCount = 0;
      percentRemaining = newPercent;
      systemTask->PushMessage(System::Messages::BatteryPercentageUpdated);
    }

    nrfx_saadc_uninit();
    isReading = false;
  }
}

void Battery::Register(Pinetime::System::SystemTask* systemTask) {
  this->systemTask = systemTask;
}
