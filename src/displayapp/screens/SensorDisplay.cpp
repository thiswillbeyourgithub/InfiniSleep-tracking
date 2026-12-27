#include "displayapp/screens/SensorDisplay.h"

#include <cstdio>

#include "components/heartrate/HeartRateController.h"
#include "components/motion/MotionController.h"
#include "components/settings/Settings.h"
#include "displayapp/InfiniTimeTheme.h"

namespace Pinetime {
  namespace Applications {
    namespace Screens {

      bool StepsShown(const Controllers::Settings& settingsController, const Controllers::MotionController& motionController) {
        return settingsController.GetStepsEnabled() &&
               motionController.HasSensor();
      }

      const char* HeartRateText(const Controllers::HeartRateController::Shown& shown, char* buffer, size_t size) {
        if (shown.heartRate == 0) {
          snprintf(buffer, size, "?");
        } else {
          snprintf(buffer, size, "%d", shown.heartRate);
        }
        return buffer;
      }

      lv_color_t HeartRateColour(Controllers::HeartRateController::Freshness freshness, lv_color_t fresh) {
        using Freshness = Controllers::HeartRateController::Freshness;
        switch (freshness) {
          case Freshness::Live:
            return Colors::highlight;
          case Freshness::Recent:
            return fresh;
          case Freshness::Aging:
            return lv_color_hex(0xFF8C00);
          case Freshness::Old:
          case Freshness::None:
            break;
        }
        return lv_color_hex(0x808080);
      }

      void ShowHeartRate(lv_obj_t* icon, lv_obj_t* value, const Controllers::HeartRateController::Shown& shown, lv_color_t fresh) {
        const lv_color_t colour = HeartRateColour(shown.freshness, fresh);
        lv_obj_set_style_local_text_color(icon, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, colour);
        lv_obj_set_style_local_text_color(value, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, colour);
        char text[heartRateTextSize];
        lv_label_set_text(value, HeartRateText(shown, text, sizeof(text)));
        lv_obj_realign(icon);
        lv_obj_realign(value);
      }
    }
  }
}
