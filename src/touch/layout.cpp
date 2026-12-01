#include "touch/layout.h"

#include <algorithm>

#include "touch/json.h"

namespace wos::touch {

namespace {

// Kenney sprite names (third_party/kenney-mobile-controls). The overlay adds the "_highlight" twin
// for the pressed state and a glyph for the label; the layout JSON may name any other sprite.
constexpr const char* kCircle = "button_circle";
constexpr const char* kPill = "button_circle_wide";
constexpr const char* kStickPad = "joystick_circle_pad_d";

Control Button(const char* id, const char* label, uint16_t button, float x, float y, float radius,
               const char* sprite = kCircle) {
  Control c;
  c.id = id;
  c.label = label;
  c.kind = ControlKind::kButton;
  c.button = button;
  c.x = x;
  c.y = y;
  c.radius = radius;
  c.sprite = sprite;
  return c;
}

Control Trigger(const char* id, const char* label, ControlKind kind, float x, float y, float radius) {
  Control c = Button(id, label, 0, x, y, radius, kPill);
  c.kind = kind;
  return c;
}

Control Stick(const char* id, const char* label, ControlKind kind, float x, float y, float radius,
              const char* sprite) {
  Control c;
  c.id = id;
  c.label = label;
  c.kind = kind;
  c.x = x;
  c.y = y;
  c.radius = radius;
  c.sprite = sprite;
  return c;
}

constexpr float kFace = 0.044f;      // face buttons
constexpr float kShoulder = 0.030f;  // shoulders
constexpr float kTrigger = 0.034f;   // triggers, drawn as pills
constexpr float kSystem = 0.026f;    // start, back, camera
constexpr float kStick = 0.105f;     // movement stick
constexpr float kDPad = 0.038f;      // D-pad elements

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

// Spider-Man: Web of Shadows on Xbox 360, as the game's manual maps it: the left stick moves and
// clicking it switches suits, the right stick is the camera and clicking it re-centres it, A jumps,
// X attacks, Y is the web strike, B is the web shot (red suit) or the grab (black suit), holding RT
// swings and tapping it zips, holding LT is the spider-sense and tapping it locks on, LB is the
// wall sprint and web climb, RB blocks, D-pad down summons an ally and D-pad up dismisses it.
//
// Positions are for a phone held in landscape: the movement stick low on the left, the face
// buttons low on the right with the swing pill above them, the three secondary buttons in a column
// the thumb rocks left to, system buttons along the top edge, the D-pad above the stick.
Layout DefaultLayout() {
  Layout layout;
  Control camera = Stick("rstick", "R", ControlKind::kRightStick, 0.62f, 0.78f, 0.080f, kStickPad);
  // The camera is a drag anywhere on the right half that is not a button: the pad appears under
  // the finger. Buttons win over the zone, so the cluster needs no gap around it.
  camera.floating = true;
  camera.zone = Zone{0.50f, 0.20f, 1.0f, 1.0f};
  layout.controls = {
      Stick("lstick", "L", ControlKind::kLeftStick, 0.155f, 0.745f, kStick, kStickPad),
      Button("l3", "SUIT", kLeftThumb, 0.285f, 0.80f, 0.032f),
      Button("dpup", "UP", kDPadUp, 0.160f, 0.415f, kDPad, "dpad_element_north"),
      Button("dpdown", "DOWN", kDPadDown, 0.160f, 0.525f, kDPad, "dpad_element_south"),
      Button("dpleft", "LEFT", kDPadLeft, 0.135f, 0.470f, kDPad, "dpad_element_west"),
      Button("dpright", "RIGHT", kDPadRight, 0.185f, 0.470f, kDPad, "dpad_element_east"),
      Trigger("rt", "RT", ControlKind::kRightTrigger, 0.885f, 0.410f, kTrigger),
      Trigger("lt", "LT", ControlKind::kLeftTrigger, 0.752f, 0.560f, kTrigger),
      Button("lb", "LB", kLeftShoulder, 0.752f, 0.440f, kShoulder),
      Button("rb", "RB", kRightShoulder, 0.752f, 0.680f, kShoulder),
      Button("y", "Y", kY, 0.885f, 0.540f, kFace),
      Button("x", "X", kX, 0.832f, 0.672f, kFace),
      Button("b", "B", kB, 0.938f, 0.672f, kFace),
      Button("a", "A", kA, 0.885f, 0.805f, kFace),
      camera,
      Button("r3", "CAM", kRightThumb, 0.845f, 0.095f, kSystem),
      Button("back", "BACK", kBack, 0.900f, 0.095f, kSystem),
      Button("start", "START", kStart, 0.955f, 0.095f, kSystem),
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
    o.emplace_back("label", c.label);
    o.emplace_back("kind", static_cast<double>(static_cast<int>(c.kind)));
    o.emplace_back("button", static_cast<double>(c.button));
    o.emplace_back("x", static_cast<double>(c.x));
    o.emplace_back("y", static_cast<double>(c.y));
    o.emplace_back("r", static_cast<double>(c.radius));
    o.emplace_back("visible", c.visible);
    if (!c.sprite.empty()) {
      o.emplace_back("sprite", c.sprite);
    }
    if (c.floating) {
      o.emplace_back("floating", true);
    }
    if (!c.zone.Empty()) {
      json::Array zone;
      zone.emplace_back(static_cast<double>(c.zone.x0));
      zone.emplace_back(static_cast<double>(c.zone.y0));
      zone.emplace_back(static_cast<double>(c.zone.x1));
      zone.emplace_back(static_cast<double>(c.zone.y1));
      o.emplace_back("zone", std::move(zone));
    }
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
    if (const json::Value& v = item["sprite"]; v.IsString()) {
      existing->sprite = v.AsString();
    }
    if (const json::Value& v = item["floating"]; v.IsBool()) {
      existing->floating = v.AsBool();
    }
    if (const json::Value& v = item["zone"]; v.IsArray() && v.AsArray().size() == 4) {
      const json::Array& zone = v.AsArray();
      if (zone[0].IsNumber() && zone[1].IsNumber() && zone[2].IsNumber() && zone[3].IsNumber()) {
        existing->zone = Zone{ClampedUnit(zone[0], 0.0f), ClampedUnit(zone[1], 0.0f),
                              ClampedUnit(zone[2], 0.0f), ClampedUnit(zone[3], 0.0f)};
      }
    }
  }
  return layout;
}

}  // namespace wos::touch
