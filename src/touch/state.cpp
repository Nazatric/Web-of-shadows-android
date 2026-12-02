#include "touch/state.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>

#include "touch/controls.h"
#include "touch/layout.h"

namespace wos::touch {

namespace {

// Index into the two-element stick table, not the ControlKind value.
constexpr int kLeftStick = 0;
constexpr int kRightStick = 1;

constexpr int64_t kTapConfirmMinPulseMs = 70;
constexpr int64_t kStartPulseMs = 120;
constexpr int64_t kMenuStepHoldMs = 45;
constexpr int64_t kMenuStepGapMs = 35;
constexpr int64_t kMenuConfirmHoldMs = 70;
constexpr int64_t kStartRippleDurationMs = 320;
constexpr size_t kMaxQueuedPulses = 24;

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

bool PillContains(const UiPill& p, float nx, float ny) {
  const float pad_x = std::max(0.01f, p.nw * 0.55f);
  const float pad_y = std::max(0.015f, p.nh * 0.65f);
  return std::fabs(nx - p.nx) <= pad_x && std::fabs(ny - p.ny) <= pad_y;
}

}  // namespace

int64_t ControlState::NowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void ControlState::ClearActiveTouchesLocked() {
  active_.clear();
  ui_active_.clear();
  presses_.clear();
  stick_by_control_.clear();
  sticks_ = {};
}

void ControlState::PumpPulsesLocked(int64_t now_ms) const {
  while (!pulses_.empty() && now_ms >= pulse_end_ms_) {
    pulses_.pop_front();
    if (!pulses_.empty()) {
      pulse_end_ms_ += pulses_.front().duration_ms;
    } else {
      pulse_end_ms_ = 0;
    }
  }
}

void ControlState::QueuePulseLocked(uint16_t button, int64_t duration_ms, int64_t now_ms) {
  PumpPulsesLocked(now_ms);
  if (pulses_.size() >= kMaxQueuedPulses) {
    return;
  }
  const bool was_empty = pulses_.empty();
  pulses_.push_back(TimedPulse{button, std::max<int64_t>(1, duration_ms)});
  if (was_empty) {
    pulse_end_ms_ = now_ms + pulses_.front().duration_ms;
  }
}

void ControlState::SetLayout(const Layout& layout) {
  std::lock_guard lock(mutex_);
  layout_ = layout;
  // Positions changed under the fingers: start over rather than keep stale pointers.
  ClearActiveTouchesLocked();
}

Layout ControlState::GetLayout() const {
  std::lock_guard lock(mutex_);
  return layout_;
}

void ControlState::SetEnabled(bool enabled) {
  std::lock_guard lock(mutex_);
  enabled_ = enabled;
  if (!enabled_) {
    ClearActiveTouchesLocked();
    pulses_.clear();
    pulse_end_ms_ = 0;
  }
}

void ControlState::SetEditingLayout(bool editing) {
  std::lock_guard lock(mutex_);
  if (editing_layout_ != editing) {
    editing_layout_ = editing;
    ClearActiveTouchesLocked();
    pulses_.clear();
    pulse_end_ms_ = 0;
  }
}

void ControlState::SetUiBlockerRect(float nx0, float ny0, float nx1, float ny1) {
  std::lock_guard lock(mutex_);
  if (nx1 <= nx0 || ny1 <= ny0) {
    ui_blocker_ = Zone{};
    return;
  }
  ui_blocker_ = Zone{std::clamp(nx0, 0.0f, 1.0f), std::clamp(ny0, 0.0f, 1.0f),
                     std::clamp(nx1, 0.0f, 1.0f), std::clamp(ny1, 0.0f, 1.0f)};
}

void ControlState::SetStickDeadzone(float deadzone) {
  std::lock_guard lock(mutex_);
  stick_deadzone_ = std::clamp(deadzone, 0.05f, 0.40f);
}

float ControlState::GetStickDeadzone() const {
  std::lock_guard lock(mutex_);
  return stick_deadzone_;
}

void ControlState::SetCameraSensitivity(float sensitivity) {
  std::lock_guard lock(mutex_);
  camera_sensitivity_ = std::clamp(sensitivity, 0.40f, 2.50f);
}

float ControlState::GetCameraSensitivity() const {
  std::lock_guard lock(mutex_);
  return camera_sensitivity_;
}

void ControlState::SetUiContext(wos::hooks::GameUiMode mode,
                                const wos::hooks::GuestSnapshot& snapshot, int64_t now_ms) {
  std::lock_guard lock(mutex_);
  guest_snapshot_ = snapshot;
  if (mode != ui_mode_) {
    ui_mode_ = mode;
    ClearActiveTouchesLocked();
    if (mode != wos::hooks::GameUiMode::kCutscene) {
      cutscene_controls_until_ms_ = 0;
    }
    if (mode != wos::hooks::GameUiMode::kStartScreen) {
      start_ripple_until_ms_ = 0;
    }
    // Discard stale D-pad navigation queues if we left menu/start mode.
    if (mode == wos::hooks::GameUiMode::kGameplay || mode == wos::hooks::GameUiMode::kCutscene) {
      PumpPulsesLocked(now_ms);
    }
  }
}

wos::hooks::GameUiMode ControlState::UiMode() const {
  std::lock_guard lock(mutex_);
  return ui_mode_;
}

void ControlState::PulseButton(uint16_t button, int64_t duration_ms, int64_t now_ms) {
  std::lock_guard lock(mutex_);
  if (!enabled_ || button == 0) {
    return;
  }
  QueuePulseLocked(button, duration_ms, now_ms);
}

void ControlState::QueueMenuAction(const wos::hooks::MenuTapAction& action, int64_t now_ms) {
  std::lock_guard lock(mutex_);
  if (!enabled_) {
    return;
  }
  // Replace any in-flight navigation queue with the latest tap target so rapid taps feel snappy.
  pulses_.clear();
  pulse_end_ms_ = 0;
  const int steps = std::clamp(std::abs(action.dpad_steps), 0, 8);
  const uint16_t dir = action.dpad_steps >= 0 ? kDPadDown : kDPadUp;
  for (int i = 0; i < steps; ++i) {
    QueuePulseLocked(dir, kMenuStepHoldMs, now_ms);
    QueuePulseLocked(0, kMenuStepGapMs, now_ms);
  }
  if (action.send_confirm) {
    QueuePulseLocked(kA, kMenuConfirmHoldMs, now_ms);
  }
}

std::vector<UiPill> ControlState::BuildUiPillsLocked(int64_t now_ms) const {
  std::vector<UiPill> pills;
  auto add = [&](const char* id, const char* label, const char* icon, uint16_t button, float nx,
                 float ny, float nw, float nh) {
    UiPill p;
    p.id = id;
    p.label = label;
    p.icon = icon;
    p.button = button;
    p.nx = nx;
    p.ny = ny;
    p.nw = nw;
    p.nh = nh;
    p.pressed = presses_.count(id) != 0;
    pills.push_back(std::move(p));
  };

  switch (ui_mode_) {
    case wos::hooks::GameUiMode::kStartScreen:
      add("ui_start_prompt", "Tap anywhere to Start", "icon_game_start", kStart, 0.50f, 0.86f,
          0.34f, 0.085f);
      break;
    case wos::hooks::GameUiMode::kMenu:
      add("ui_menu_tab_prev", "< Tab", "icon_prev", kLeftShoulder, 0.22f, 0.085f, 0.13f, 0.075f);
      add("ui_menu_tab_next", "Tab >", "icon_next", kRightShoulder, 0.37f, 0.085f, 0.13f, 0.075f);
      add("ui_menu_back", "Back", "icon_back", kB, 0.80f, 0.085f, 0.14f, 0.075f);
      add("ui_menu_confirm", "Confirm", "icon_checkmark", kA, 0.92f, 0.90f, 0.13f, 0.085f);
      break;
    case wos::hooks::GameUiMode::kCutscene:
      if (now_ms < cutscene_controls_until_ms_) {
        add("ui_cutscene_skip", "Skip / Pause", "icon_skip", kStart, 0.89f, 0.085f, 0.18f, 0.080f);
      }
      break;
    case wos::hooks::GameUiMode::kUnknown:
    case wos::hooks::GameUiMode::kGameplay:
      break;
  }
  return pills;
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
  ClearActiveTouchesLocked();
}

void ControlState::PointerDown(uint32_t pointer_id, float x, float y, int64_t now_ms) {
  std::lock_guard lock(mutex_);
  if (!enabled_ || editing_layout_ || pointer_id == UINT32_MAX || width_ <= 0.0f ||
      height_ <= 0.0f) {
    return;
  }

  const float nx = std::clamp(x / width_, 0.0f, 1.0f);
  const float ny = std::clamp(y / height_, 0.0f, 1.0f);
  if (!ui_blocker_.Empty() && ui_blocker_.Contains(nx, ny)) {
    UiPointer blocked;
    blocked.down_x = x;
    blocked.down_y = y;
    blocked.last_step_x = x;
    blocked.last_step_y = y;
    blocked.blocked_by_overlay = true;
    ui_active_.emplace(pointer_id, std::move(blocked));
    return;
  }

  if (ui_mode_ != wos::hooks::GameUiMode::kGameplay) {
    ui_active_.erase(pointer_id);
    UiPointer ptr;
    ptr.down_x = x;
    ptr.down_y = y;
    ptr.last_step_x = x;
    ptr.last_step_y = y;
    const auto pills = BuildUiPillsLocked(now_ms);
    for (const UiPill& p : pills) {
      if (PillContains(p, nx, ny)) {
        ptr.pill_id = p.id;
        ptr.pill_button = p.button;
        ++presses_[p.id];
        break;
      }
    }
    if (ui_mode_ == wos::hooks::GameUiMode::kCutscene && ptr.pill_id.empty()) {
      // First tap reveals cutscene controls without immediately skipping.
      cutscene_controls_until_ms_ = now_ms + kCutsceneRevealMs;
      ptr.pill_id = "cutscene_reveal";
    }
    ui_active_.emplace(pointer_id, std::move(ptr));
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

void ControlState::PointerMove(uint32_t pointer_id, float x, float y, int64_t now_ms) {
  std::lock_guard lock(mutex_);
  if (editing_layout_) {
    return;
  }
  if (ui_mode_ == wos::hooks::GameUiMode::kMenu) {
    const auto uit = ui_active_.find(pointer_id);
    if (uit == ui_active_.end() || uit->second.blocked_by_overlay || !uit->second.pill_id.empty()) {
      return;
    }
    UiPointer& ptr = uit->second;
    const float threshold = std::max(28.0f, 0.055f * std::min(width_, height_));
    const float dx = x - ptr.last_step_x;
    const float dy = y - ptr.last_step_y;
    if (std::fabs(dx) >= threshold || std::fabs(dy) >= threshold) {
      ptr.swiped = true;
      uint16_t dir = 0;
      if (std::fabs(dy) >= std::fabs(dx)) {
        dir = dy > 0.0f ? kDPadDown : kDPadUp;
      } else {
        dir = dx > 0.0f ? kDPadRight : kDPadLeft;
      }
      QueuePulseLocked(dir, kMenuStepHoldMs, now_ms);
      QueuePulseLocked(0, kMenuStepGapMs, now_ms);
      ptr.last_step_x = x;
      ptr.last_step_y = y;
    }
    return;
  }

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
  if (index == kRightStick) {
    dx *= camera_sensitivity_;
    dy *= camera_sensitivity_;
  }
  const float len = Length(dx, dy);
  if (len > 1.0f) {
    dx /= len;
    dy /= len;
  }
  sticks_[static_cast<size_t>(index)] = {dx, dy};
}

void ControlState::PointerUp(uint32_t pointer_id, int64_t now_ms) {
  std::lock_guard lock(mutex_);
  if (const auto uit = ui_active_.find(pointer_id); uit != ui_active_.end()) {
    const UiPointer ptr = uit->second;
    ui_active_.erase(uit);
    if (ptr.blocked_by_overlay) {
      return;
    }
    if (!ptr.pill_id.empty()) {
      auto p = presses_.find(ptr.pill_id);
      if (p != presses_.end() && --p->second <= 0) {
        presses_.erase(p);
      }
      if (ptr.pill_button != 0) {
        // Quick taps on UI pills still pulse long enough for 30/60 Hz polling.
        QueuePulseLocked(ptr.pill_button,
                         ptr.pill_button == kStart ? kStartPulseMs : kTapConfirmMinPulseMs,
                         now_ms);
        if (ui_mode_ == wos::hooks::GameUiMode::kCutscene) {
          cutscene_controls_until_ms_ = now_ms + kCutsceneRevealMs;
        }
      }
      if (ui_mode_ == wos::hooks::GameUiMode::kStartScreen && width_ > 0.0f && height_ > 0.0f) {
        start_ripple_nx_ = std::clamp(ptr.down_x / width_, 0.0f, 1.0f);
        start_ripple_ny_ = std::clamp(ptr.down_y / height_, 0.0f, 1.0f);
        start_ripple_until_ms_ = now_ms + kStartRippleDurationMs;
      }
      return;
    }
    if (width_ <= 0.0f || height_ <= 0.0f) {
      return;
    }
    const float nx = std::clamp(ptr.down_x / width_, 0.0f, 1.0f);
    const float ny = std::clamp(ptr.down_y / height_, 0.0f, 1.0f);
    if (ui_mode_ == wos::hooks::GameUiMode::kStartScreen) {
      QueuePulseLocked(kStart, kStartPulseMs, now_ms);
      start_ripple_nx_ = nx;
      start_ripple_ny_ = ny;
      start_ripple_until_ms_ = now_ms + kStartRippleDurationMs;
    } else if (ui_mode_ == wos::hooks::GameUiMode::kMenu && !ptr.swiped) {
      const wos::hooks::MenuTapAction action = wos::hooks::ResolveMenuTapAction(guest_snapshot_, nx, ny);
      if (action.dpad_steps != 0 || action.send_confirm) {
        pulses_.clear();
        pulse_end_ms_ = 0;
        const int steps = std::clamp(std::abs(action.dpad_steps), 0, 8);
        const uint16_t dir = action.dpad_steps >= 0 ? kDPadDown : kDPadUp;
        for (int i = 0; i < steps; ++i) {
          QueuePulseLocked(dir, kMenuStepHoldMs, now_ms);
          QueuePulseLocked(0, kMenuStepGapMs, now_ms);
        }
        if (action.send_confirm) {
          QueuePulseLocked(kA, kMenuConfirmHoldMs, now_ms);
        }
      }
    }
    return;
  }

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
  ClearActiveTouchesLocked();
  pulses_.clear();
  pulse_end_ms_ = 0;
}

std::string ControlState::PointerTarget(uint32_t pointer_id) const {
  std::lock_guard lock(mutex_);
  if (const auto uit = ui_active_.find(pointer_id); uit != ui_active_.end()) {
    return uit->second.pill_id;
  }
  const auto it = active_.find(pointer_id);
  return it == active_.end() ? std::string{} : it->second.control;
}

PadState ControlState::ReadAt(int64_t now_ms) const {
  std::lock_guard lock(mutex_);
  PadState out;
  if (!enabled_ || editing_layout_) {
    return out;
  }
  PumpPulsesLocked(now_ms);
  if (!pulses_.empty()) {
    out.buttons = static_cast<uint16_t>(out.buttons | pulses_.front().buttons);
  }
  for (const auto& [id, count] : presses_) {
    if (count <= 0) {
      continue;
    }
    if (ui_mode_ != wos::hooks::GameUiMode::kGameplay) {
      for (const UiPill& p : BuildUiPillsLocked(now_ms)) {
        if (p.id == id && p.button != 0) {
          out.buttons = static_cast<uint16_t>(out.buttons | p.button);
        }
      }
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
  if (ui_mode_ != wos::hooks::GameUiMode::kGameplay) {
    return out;
  }
  const float dz = std::clamp(stick_deadzone_, 0.01f, 0.90f);
  auto axis = [dz](float v) {
    // Deadzone, then rescale the remaining travel onto the full range.
    const float magnitude = std::abs(v);
    if (magnitude < dz) {
      return static_cast<int16_t>(0);
    }
    const float rescaled = (magnitude - dz) / (1.0f - dz);
    return static_cast<int16_t>(std::clamp(std::copysign(rescaled, v) * 32767.0f, -32768.0f, 32767.0f));
  };
  out.thumb_lx = axis(sticks_[kLeftStick].dx);
  out.thumb_ly = axis(-sticks_[kLeftStick].dy);  // Screen y grows downward; the pad's grows upward.
  out.thumb_rx = axis(sticks_[kRightStick].dx);
  out.thumb_ry = axis(-sticks_[kRightStick].dy);
  return out;
}

DrawList ControlState::SnapshotAt(int64_t now_ms) const {
  std::lock_guard lock(mutex_);
  DrawList list;
  list.ui_mode = ui_mode_;
  list.width = width_;
  list.height = height_;
  list.opacity = layout_.opacity;
  list.labels = layout_.labels;
  list.scale = layout_.scale;
  list.ui_pills = BuildUiPillsLocked(now_ms);
  if (ui_mode_ == wos::hooks::GameUiMode::kCutscene && now_ms < cutscene_controls_until_ms_) {
    list.cutscene_hud_visible = true;
    const int64_t remaining = cutscene_controls_until_ms_ - now_ms;
    list.cutscene_hud_alpha = remaining < 600 ? std::clamp(static_cast<float>(remaining) / 600.0f, 0.0f, 1.0f) : 1.0f;
  }
  if (ui_mode_ == wos::hooks::GameUiMode::kStartScreen && now_ms < start_ripple_until_ms_) {
    list.start_ripple_active = true;
    list.start_ripple_nx = start_ripple_nx_;
    list.start_ripple_ny = start_ripple_ny_;
    list.start_ripple_alpha =
        std::clamp(static_cast<float>(start_ripple_until_ms_ - now_ms) /
                       static_cast<float>(kStartRippleDurationMs),
                   0.0f, 1.0f);
  }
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
