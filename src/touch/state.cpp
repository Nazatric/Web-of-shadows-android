#include "touch/state.h"

#include <algorithm>
#include <cmath>

#include "touch/controls.h"
#include "touch/layout.h"

namespace wos::touch {

namespace {

// Index into the two-element stick table, not the ControlKind value.
constexpr int kLeftStick = 0;
constexpr int kRightStick = 1;

int StickIndex(const Control& c) {
  return c.kind == ControlKind::kLeftStick ? kLeftStick : kRightStick;
}

float Length(float x, float y) { return std::sqrt(x * x + y * y); }

// Clamps value into [lo, hi], or to the zone's centre when the zone is narrower than the pad.
float ClampedToZone(float value, float lo, float hi, float center) {
  if (lo > hi) {
    return center;
  }
  return std::clamp(value, lo, hi);
}

}  // namespace

void ControlState::SetLayout(const Layout& layout) {
  std::lock_guard lock(mutex_);
  layout_ = layout;
  // Positions changed under the fingers: start over rather than keep stale pointers.
  active_.clear();
  presses_.clear();
  stick_by_control_.clear();
  sticks_ = {};
}

Layout ControlState::GetLayout() const {
  std::lock_guard lock(mutex_);
  return layout_;
}

void ControlState::SetEnabled(bool enabled) {
  std::lock_guard lock(mutex_);
  enabled_ = enabled;
  if (!enabled_) {
    active_.clear();
    presses_.clear();
    stick_by_control_.clear();
    sticks_ = {};
  }
}

float ControlState::HitRadius(const Control& c) const {
  return std::max(8.0f, c.radius * std::min(width_, height_) * layout_.scale);
}

const Control* ControlState::HitTest(float x, float y) const {
  // Later controls win, so a small control drawn over a large one takes the touch.
  for (auto it = layout_.controls.rbegin(); it != layout_.controls.rend(); ++it) {
    if (!it->visible) {
      continue;
    }
    const float cx = it->x * width_;
    const float cy = it->y * height_;
    const float r = HitRadius(*it);
    const float dx = x - cx;
    const float dy = y - cy;
    if (dx * dx + dy * dy <= r * r) {
      return &*it;
    }
  }
  // Second pass: the zones of floating sticks. Circles went first, so a button inside a zone wins.
  for (auto it = layout_.controls.rbegin(); it != layout_.controls.rend(); ++it) {
    if (!it->visible || !it->floating || !it->IsStick() || it->zone.Empty()) {
      continue;
    }
    if (it->zone.Contains(x / width_, y / height_)) {
      return &*it;
    }
  }
  return nullptr;
}

void ControlState::SetWindowSize(float width, float height) {
  std::lock_guard lock(mutex_);
  if (width_ == width && height_ == height) {
    return;
  }
  width_ = width;
  height_ = height;
  // The controls moved under the fingers in pixel terms: start over.
  active_.clear();
  presses_.clear();
  stick_by_control_.clear();
  sticks_ = {};
}

void ControlState::PointerDown(uint32_t pointer_id, float x, float y) {
  std::lock_guard lock(mutex_);
  if (!enabled_ || pointer_id == UINT32_MAX || width_ <= 0.0f || height_ <= 0.0f) {
    return;
  }
  active_.erase(pointer_id);
  const Control* hit = HitTest(x, y);
  if (!hit) {
    return;
  }
  // A stick takes one pointer at a time; a second finger on it is ignored.
  if (hit->IsStick() && stick_by_control_.count(hit->id)) {
    return;
  }
  Active a;
  a.control = hit->id;
  a.stick = hit->IsStick();
  a.center_x = hit->x * width_;
  a.center_y = hit->y * height_;
  a.radius = HitRadius(*hit);
  if (hit->floating && hit->IsStick()) {
    // The pad appears under the finger, kept a radius inside the zone.
    a.center_x = ClampedToZone(x, hit->zone.x0 * width_ + a.radius, hit->zone.x1 * width_ - a.radius,
                               hit->x * width_);
    a.center_y = ClampedToZone(y, hit->zone.y0 * height_ + a.radius, hit->zone.y1 * height_ - a.radius,
                               hit->y * height_);
  }
  active_.emplace(pointer_id, a);
  if (a.stick) {
    stick_by_control_[hit->id] = static_cast<int>(pointer_id);
  } else {
    ++presses_[hit->id];
  }
}

void ControlState::PointerMove(uint32_t pointer_id, float x, float y) {
  std::lock_guard lock(mutex_);
  const auto it = active_.find(pointer_id);
  if (it == active_.end() || !it->second.stick) {
    return;
  }
  Active& a = it->second;
  const Control* c = layout_.Find(a.control);
  if (!c) {
    return;
  }
  const int index = StickIndex(*c);
  float dx = (x - a.center_x) / a.radius;
  float dy = (y - a.center_y) / a.radius;
  const float len = Length(dx, dy);
  if (len > 1.0f) {
    dx /= len;
    dy /= len;
  }
  sticks_[static_cast<size_t>(index)] = {dx, dy};
}

void ControlState::PointerUp(uint32_t pointer_id) {
  std::lock_guard lock(mutex_);
  const auto it = active_.find(pointer_id);
  if (it == active_.end()) {
    return;
  }
  const Active a = it->second;
  active_.erase(it);
  if (a.stick) {
    const Control* c = layout_.Find(a.control);
    if (c) {
      sticks_[static_cast<size_t>(StickIndex(*c))] = {};
    }
    stick_by_control_.erase(a.control);
  } else {
    auto p = presses_.find(a.control);
    if (p != presses_.end() && --p->second <= 0) {
      presses_.erase(p);
    }
  }
}

void ControlState::ReleaseAll() {
  std::lock_guard lock(mutex_);
  active_.clear();
  presses_.clear();
  stick_by_control_.clear();
  sticks_ = {};
}

std::string ControlState::PointerTarget(uint32_t pointer_id) const {
  std::lock_guard lock(mutex_);
  const auto it = active_.find(pointer_id);
  return it == active_.end() ? std::string{} : it->second.control;
}

PadState ControlState::Read() const {
  std::lock_guard lock(mutex_);
  PadState out;
  if (!enabled_) {
    return out;
  }
  for (const auto& [id, count] : presses_) {
    if (count <= 0) {
      continue;
    }
    const Control* c = layout_.Find(id);
    if (!c) {
      continue;
    }
    if (c->kind == ControlKind::kLeftTrigger) {
      out.left_trigger = 255;
      continue;
    }
    if (c->kind == ControlKind::kRightTrigger) {
      out.right_trigger = 255;
      continue;
    }
    out.buttons = static_cast<uint16_t>(out.buttons | c->button);
  }
  auto axis = [](float v) {
    // Deadzone, then rescale the remaining travel onto the full range.
    const float magnitude = std::abs(v);
    if (magnitude < kStickDeadzone) {
      return static_cast<int16_t>(0);
    }
    const float rescaled = (magnitude - kStickDeadzone) / (1.0f - kStickDeadzone);
    return static_cast<int16_t>(std::clamp(std::copysign(rescaled, v) * 32767.0f, -32768.0f, 32767.0f));
  };
  out.thumb_lx = axis(sticks_[kLeftStick].dx);
  out.thumb_ly = axis(-sticks_[kLeftStick].dy);  // Screen y grows downward; the pad's grows upward.
  out.thumb_rx = axis(sticks_[kRightStick].dx);
  out.thumb_ry = axis(-sticks_[kRightStick].dy);
  return out;
}

DrawList ControlState::Snapshot() const {
  std::lock_guard lock(mutex_);
  DrawList list;
  list.width = width_;
  list.height = height_;
  list.opacity = layout_.opacity;
  list.labels = layout_.labels;
  list.scale = layout_.scale;
  for (const Control& c : layout_.controls) {
    if (!c.visible) {
      continue;
    }
    DrawItem item;
    item.control = &c;
    item.x = c.x * width_;
    item.y = c.y * height_;
    item.radius = HitRadius(c);
    item.pressed = presses_.count(c.id) != 0;
    if (c.IsStick()) {
      const StickValue v = sticks_[static_cast<size_t>(StickIndex(c))];
      item.knob_dx = v.dx * item.radius;
      item.knob_dy = v.dy * item.radius;
      item.pressed = stick_by_control_.count(c.id) != 0;
      item.floating = c.floating;
      if (const auto active = stick_by_control_.find(c.id); active != stick_by_control_.end()) {
        if (const auto finger = active_.find(static_cast<uint32_t>(active->second));
            finger != active_.end()) {
          item.x = finger->second.center_x;
          item.y = finger->second.center_y;
        }
      }
    }
    list.items.push_back(item);
  }
  return list;
}

void ControlState::MoveControl(std::string_view id, float x, float y) {
  std::lock_guard lock(mutex_);
  if (Control* c = layout_.Find(id)) {
    c->x = std::clamp(x, 0.0f, 1.0f);
    c->y = std::clamp(y, 0.0f, 1.0f);
  }
}

void ControlState::ScaleControl(std::string_view id, float radius) {
  std::lock_guard lock(mutex_);
  if (Control* c = layout_.Find(id)) {
    c->radius = std::clamp(radius, 0.01f, 0.5f);
  }
}

ControlState& Controls() {
  // Constructed on first use, which is from the app's Init on the main thread, and never
  // destroyed before the process exits: the driver and the listener may still hold a reference.
  static ControlState* const state = new ControlState();
  return *state;
}

}  // namespace wos::touch
