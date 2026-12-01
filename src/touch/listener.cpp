#include "touch/listener.h"

#include <rex/logging/log_category.h>

#include "touch/controls.h"

namespace wos::touch {

namespace {

bool IsPointerType(rex::ui::UIEvent::Type type) { return type == rex::ui::UIEvent::Type::kTouch; }

}  // namespace

void TouchListener::OnUIEvent(const rex::ui::UIEvent& event) {
  using Type = rex::ui::UIEvent::Type;
  if (IsPointerType(event.GetType())) {
    const auto& touch = static_cast<const rex::ui::TouchEvent&>(event);
    switch (touch.GetAction()) {
      case rex::ui::TouchEvent::Action::kDown:
        controls_.PointerDown(touch.GetPointerID(), touch.GetX(), touch.GetY());
        break;
      case rex::ui::TouchEvent::Action::kMove:
        controls_.PointerMove(touch.GetPointerID(), touch.GetX(), touch.GetY());
        break;
      case rex::ui::TouchEvent::Action::kUp:
      case rex::ui::TouchEvent::Action::kCancel:
        controls_.PointerUp(touch.GetPointerID());
        break;
    }
    return;
  }
  // Fingers that leave with the window must not stay pressed.
  switch (event.GetType()) {
    case Type::kFocus:
    case Type::kMinimized:
    case Type::kClosing:
      controls_.ReleaseAll();
      break;
    default:
      break;
  }
}

void TouchListener::OnInputEvent(rex::ui::InputEvent& event) {
  if (event.window_width > 0 && event.window_height > 0) {
    controls_.SetWindowSize(static_cast<float>(event.window_width),
                            static_cast<float>(event.window_height));
  }
  if (event.type == rex::ui::InputEvent::Type::kFocusLost) {
    controls_.ReleaseAll();
  }
}

}  // namespace wos::touch
