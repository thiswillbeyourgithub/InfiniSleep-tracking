#pragma once

#include <cstddef>
#include <lvgl/lvgl.h>
#include "components/heartrate/HeartRateController.h"

namespace Pinetime {
  namespace Controllers {
    class MotionController;
    class Settings;
  }

  namespace Applications {
    namespace Screens {

      /// Whether a step count is a figure the watch can stand behind.
      ///
      /// Two reasons it is not: the wearer turned step tracking off, and no accelerometer answered at
      /// boot, which is not a theoretical case (see SystemTask::MotionWantedBySleepTracker, which
      /// checks the same thing before waking the sensor all night). Either way the counter reads a
      /// permanent zero, and a screen showing zero steps is claiming the wearer has not moved.
      bool StepsShown(const Controllers::Settings& settingsController, const Controllers::MotionController& motionController);

      /// Bytes a HeartRateText() buffer needs: three digits and a terminator.
      constexpr size_t heartRateTextSize = 4;

      /// The text for a heart rate, written into buffer, which is returned for convenience.
      ///
      /// "?" whenever there is no number rather than the zero the controller holds: nothing measured
      /// since boot, or a measurement with no reading yet and nothing known before it. A bare zero on
      /// a screen would read as a heart rate.
      const char* HeartRateText(const Controllers::HeartRateController::Shown& shown, char* buffer, size_t size);

      /// The colour a heart rate is drawn in: the theme's active green for a live measurement, the
      /// watch face's own, given as fresh, for a recent reading, orange once it is aging and grey once
      /// it is old or there is none, so a number from hours ago never passes for one from now.
      lv_color_t HeartRateColour(Controllers::HeartRateController::Freshness freshness, lv_color_t fresh);

      /// Draws a heart rate row made of an icon and a value label, both in HeartRateColour.
      void ShowHeartRate(lv_obj_t* icon, lv_obj_t* value, const Controllers::HeartRateController::Shown& shown, lv_color_t fresh);
    }
  }
}
