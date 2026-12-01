#include "touch/layout.h"

#include <algorithm>

#include "touch/json.h"

namespace wos::touch {

namespace {

Control Button(const char* id, const char* label, uint16_t button, float x, float y, float radius) {
  Control c;
  c.id = id;
  c.label = label;
  c.kind = ControlKind::kButton;
  c.button = button;
  c.x = x;
  c.y = y;
  c.radius = radius;
  return c;
}

Control Trigger(const char* id, const char* label, ControlKind kind, float x, float y, float radius) {
  Control c = Button(id, label, 0, x, y, radius);
  c.kind = kind;
  return c;
}

Control Stick(const char* id, const char* label, ControlKind kind, float x, float y, float radius) {
  Control c;
  c.id = id;
  c.label = label;
  c.kind = kind;
  c.x = x;
  c.y = y;
  c.radius = radius;
  return c;
}

constexpr float kFace = 0.046f;   // face buttons, shoulders, d-pad
constexpr float kSmall = 0.036f;  // start, back, stick clicks
constexpr float kTrigger = 0.056f;

template <typename T>
T Clamp(T value, T lo, T hi) {
  return std::max(lo, std::min(hi, value));
}

float ClampedUnit(const json::Value& v, float fallback) {
  if (!v.IsNumber()) {
    return fallback;
  }
  return Clamp(static_cast<float>(v.AsNumber()), 0.0f, 1.0f);
}

}  // namespace

const Control* Layout::Find(std::string_view id) const {
  const auto it = std::ranges::find(controls, id, &Control::id);
  return it == controls.end() ? nullptr : &*it;
}

Control* Layout::Find(std::string_view id) {
  const auto it = std::ranges::find(controls, id, &Control::id);
  return it == controls.end() ? nullptr : &*it;
}

Layout DefaultLayout() {
  Layout layout;
  layout.controls = {
      // Left thumb: stick, then the d-pad above it.
      Stick("lstick", "L", ControlKind::kLeftStick, 0.17f, 0.70f, 0.125f),
      Button("l3", "L3", kLeftThumb, 0.05f, 0.92f, kSmall),
      Button("dpup", "", kDPadUp, 0.11f, 0.335f, kFace),
      Button("dpdown", "", kDPadDown, 0.11f, 0.455f, kFace),
      Button("dpleft", "", kDPadLeft, 0.05f, 0.395f, kFace),
      Button("dpright", "", kDPadRight, 0.17f, 0.395f, kFace),
      // Left shoulder and trigger along the top edge.
      Trigger("lt", "LT", ControlKind::kLeftTrigger, 0.17f, 0.075f, kTrigger),
      Button("lb", "LB", kLeftShoulder, 0.065f, 0.13f, kFace),
      // Center: back and start.
      Button("back", "BACK", kBack, 0.42f, 0.06f, kSmall),
      Button("start", "START", kStart, 0.58f, 0.06f, kSmall),
      // Right shoulder and trigger.
      Button("rb", "RB", kRightShoulder, 0.935f, 0.13f, kFace),
      Trigger("rt", "RT", ControlKind::kRightTrigger, 0.83f, 0.075f, kTrigger),
      // Face buttons in the Xbox diamond, then the right thumb below.
      Button("y", "Y", kY, 0.86f, 0.335f, kFace),
      Button("x", "X", kX, 0.80f, 0.395f, kFace),
      Button("b", "B", kB, 0.92f, 0.395f, kFace),
      Button("a", "A", kA, 0.86f, 0.455f, kFace),
      Stick("rstick", "R", ControlKind::kRightStick, 0.80f, 0.72f, 0.11f),
      Button("r3", "R3", kRightThumb, 0.95f, 0.92f, kSmall),
  };
  return layout;
}

std::string LayoutToJson(const Layout& layout) {
  json::Object root;
  root.emplace_back("opacity", static_cast<double>(layout.opacity));
  root.emplace_back("scale", static_cast<double>(layout.scale));
  root.emplace_back("labels", layout.labels);
  json::Array controls;
  for (const Control& c : layout.controls) {
    json::Object o;
    o.emplace_back("id", c.id);
    o.emplace_back("kind", static_cast<double>(static_cast<int>(c.kind)));
    o.emplace_back("button", static_cast<double>(c.button));
    o.emplace_back("x", static_cast<double>(c.x));
    o.emplace_back("y", static_cast<double>(c.y));
    o.emplace_back("r", static_cast<double>(c.radius));
    o.emplace_back("visible", c.visible);
    controls.emplace_back(std::move(o));
  }
  root.emplace_back("controls", std::move(controls));
  return json::Write(json::Value(std::move(root)));
}

std::optional<Layout> LayoutFromJson(std::string_view text) {
  const json::ParseResult parsed = json::Parse(text);
  if (!parsed.value || !parsed.value->IsObject()) {
    return std::nullopt;
  }
  const json::Value& root = *parsed.value;

  // Start from the defaults so controls the text does not list, and fields a control omits, keep
  // their default values.
  Layout layout = DefaultLayout();
  if (const json::Value& v = root["opacity"]; v.IsNumber()) {
    layout.opacity = Clamp(static_cast<float>(v.AsNumber()), 0.05f, 1.0f);
  }
  if (const json::Value& v = root["scale"]; v.IsNumber()) {
    layout.scale = Clamp(static_cast<float>(v.AsNumber()), 0.5f, 2.5f);
  }
  layout.labels = root["labels"].IsBool() ? root["labels"].AsBool() : layout.labels;

  for (const json::Value& item : root["controls"].AsArray()) {
    if (!item.IsObject()) {
      continue;
    }
    const std::string id = item["id"].AsString();
    if (id.empty()) {
      continue;
    }
    Control* existing = layout.Find(id);
    if (!existing) {
      // A control the default layout does not know (a hand-edited layout): append it.
      Control c;
      c.id = id;
      c.label = id;
      layout.controls.push_back(c);
      existing = &layout.controls.back();
    }
    if (const json::Value& v = item["label"]; v.IsString()) {
      existing->label = v.AsString();
    }
    if (const json::Value& v = item["kind"]; v.IsNumber()) {
      const int kind = static_cast<int>(v.AsNumber());
      if (kind >= 0 && kind < static_cast<int>(ControlKind::kCount)) {
        existing->kind = static_cast<ControlKind>(kind);
      }
    }
    if (const json::Value& v = item["button"]; v.IsNumber()) {
      existing->button = static_cast<uint16_t>(Clamp(v.AsNumber(), 0.0, 65535.0));
    }
    existing->x = ClampedUnit(item["x"], existing->x);
    existing->y = ClampedUnit(item["y"], existing->y);
    if (const json::Value& v = item["r"]; v.IsNumber()) {
      existing->radius = Clamp(static_cast<float>(v.AsNumber()), 0.01f, 0.5f);
    }
    if (const json::Value& v = item["visible"]; v.IsBool()) {
      existing->visible = v.AsBool();
    }
  }
  return layout;
}

}  // namespace wos::touch
