// Pointer events in, Xbox 360 pad state out. The UI thread calls the Pointer* functions with pixel
// coordinates; the title thread calls Read. A mutex separates the two, so Read never blocks for long
// and the UI thread never waits on the game.

#pragma once

#include <array>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "touch/layout.h"

namespace wos::touch {

struct PadState {
  uint16_t buttons = 0;
  uint8_t left_trigger = 0;
  uint8_t right_trigger = 0;
  int16_t thumb_lx = 0;
  int16_t thumb_ly = 0;
  int16_t thumb_rx = 0;
  int16_t thumb_ry = 0;
};

/** What the overlay draws: every control in pixels with its live state. */
struct DrawItem {
  const Control* control = nullptr;
  float x = 0.0f;
  float y = 0.0f;
  float radius = 0.0f;
  bool pressed = false;
  float knob_dx = 0.0f;  /**< Stick: knob offset from the center, in pixels. */
  float knob_dy = 0.0f;
  bool floating = false; /**< Stick: x and y are where the finger landed, not the layout position. */
};

struct DrawList {
  std::vector<DrawItem> items;
  float width = 0.0f;   /**< The window size the items are in. */
  float height = 0.0f;
  float opacity = 0.55f;
  bool labels = true;
  float scale = 1.0f;
};

class ControlState {
 public:
  // Stick travel below this fraction of the radius reads as zero.
  static constexpr float kStickDeadzone = 0.18f;

  void SetLayout(const Layout& layout);
  Layout GetLayout() const;

  /** Enables or disables the pad. While disabled Read returns a neutral state. */
  void SetEnabled(bool enabled);

  /** The window size in physical pixels, which the pointer coordinates are in. */
  void SetWindowSize(float width, float height);

  // UI thread. x and y in physical pixels.
  void PointerDown(uint32_t pointer_id, float x, float y);
  void PointerMove(uint32_t pointer_id, float x, float y);
  void PointerUp(uint32_t pointer_id);
  /** Releases every pointer, for a window that lost focus or a surface that was destroyed. */
  void ReleaseAll();

  /** The id of the control a pointer is on, empty for none. UI thread, for the overlay. */
  std::string PointerTarget(uint32_t pointer_id) const;

  // Title thread.
  PadState Read() const;

  // UI thread, for the overlay.
  DrawList Snapshot() const;

  /** Moves a control to a new center (normalized), from the layout editor. */
  void MoveControl(std::string_view id, float x, float y);
  void ScaleControl(std::string_view id, float radius);

 private:
  struct Active {
    std::string control;
    bool stick = false;
    float center_x = 0.0f;
    float center_y = 0.0f;
    float radius = 0.0f;
  };

  struct StickValue {
    float dx = 0.0f;
    float dy = 0.0f;
  };

  float HitRadius(const Control& c) const;
  const Control* HitTest(float x, float y) const;

  mutable std::mutex mutex_;
  Layout layout_;
  float width_ = 0.0f;
  float height_ = 0.0f;
  bool enabled_ = true;
  std::unordered_map<uint32_t, Active> active_;
  std::unordered_map<std::string, int> presses_;  // control id -> pointers on it
  std::array<StickValue, 2> sticks_;              // [0] left, [1] right, unit circle
  std::unordered_map<std::string, int> stick_by_control_;
};

}  // namespace wos::touch
