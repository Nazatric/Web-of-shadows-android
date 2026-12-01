// The touch controls overlay: draws the controls over the game and hosts the layout editor. It is
// an always-on dialog (Draw returns true while the settings enable it) that takes no exclusive
// input, so the title keeps its pad; the touch state itself comes from the listener, not from
// here, which is why hiding the overlay does not stop the controls from working.

#pragma once

#include <memory>
#include <string>

#include <rex/ui/ui_event.h>
#include <rex/ui/ui_system.h>

#include "touch/atlas.h"
#include "touch/controls.h"
#include "touch/state.h"

struct ImGuiIO;

namespace wos::touch {

/** Overlay name, which also names its ui.bind.<name> setting. */
inline constexpr std::string_view kOverlayName = "touch";

class TouchOverlay final : public rex::ui::DialogBase {
 public:
  static std::unique_ptr<rex::ui::IDialog> Create(rex::ui::IUISystem& ui);

  bool Draw(ImGuiIO& io) override;
  bool NeedsContinuousPaint() const override { return true; }
  bool WantsExclusiveInput() const override { return false; }

 private:
  explicit TouchOverlay(rex::ui::IUISystem& ui) : ui_(&ui) {}

  void ApplyLayoutSetting();
  void DrawControls(ImGuiIO& io, const DrawList& list);
  void DrawContextUi(ImGuiIO& io, const DrawList& list);
  void DrawHandle(ImGuiIO& io, const DrawList& list);
  void DrawEditor(ImGuiIO& io, const DrawList& list);
  void DrawToolbar(const DrawList& list);

  rex::ui::IUISystem* ui_;
  wos::touch::ControlState& controls_ = wos::touch::Controls();
  wos::touch::Atlas atlas_;  // the Kenney sprite texture, made on the first frame that draws
  std::string applied_layout_;
  bool toolbar_open_ = false;
  bool size_logged_ = false;  // the window size is logged once, the first frame it is known
  std::string selected_;      // control under the editor's size slider
  std::string dragging_;      // control being moved
  float drag_origin_x_ = 0.0f;
  float drag_origin_y_ = 0.0f;
};

}  // namespace wos::touch
