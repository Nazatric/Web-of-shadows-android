// The touch.* settings. Registered by the app in OnConfigure, so the config file, the environment
// and the command line all apply to them.

#pragma once

#include <rex/setting.h>

#ifndef WOS_TOUCH_DEFAULT_ENABLED
#define WOS_TOUCH_DEFAULT_ENABLED 0
#endif

namespace wos::touch {

class TouchSettings final : public rex::SettingOwner {
 public:
  TouchSettings();

  REX_SETTING(bool, enabled, WOS_TOUCH_DEFAULT_ENABLED != 0, "Show the touch controls");
  REX_SETTING(rex::f64, opacity, 0.55, "Touch control opacity", rex::Range{0.05, 1.0});
  REX_SETTING(rex::f64, scale, 1.0, "Touch control size multiplier", rex::Range{0.5, 2.5});
  REX_SETTING(bool, labels, true, "Draw the labels on the touch controls");
  REX_SETTING(std::string, layout, "",
              "Touch control layout as JSON, empty for the default; the overlay's editor writes it");
  REX_SETTING(bool, edit_mode, false, "Touch layout editor open", rex::kNoSave);
};

/** The one owner. Valid from the app's construction on. */
TouchSettings& Settings();

}  // namespace wos::touch
