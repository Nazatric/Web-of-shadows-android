// Tests for the touch model with the standard library only: JSON round trips, layout defaults and
// merging, pointer-to-pad mapping with multiple fingers. Run with ctest (-DWOS_BUILD_TESTS=ON) or
// directly: c++ -std=c++23 -Isrc tests/touch_test.cpp src/touch/json.cpp src/touch/layout.cpp
// src/touch/state.cpp && ./a.out

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "touch/json.h"
#include "touch/layout.h"
#include "touch/state.h"

namespace {

int g_failures = 0;

void Check(bool condition, const char* what) {
  if (!condition) {
    ++g_failures;
    std::fprintf(stderr, "FAIL: %s\n", what);
  }
}

void CheckNear(float a, float b, float tolerance, const char* what) {
  Check(std::fabs(a - b) <= tolerance, what);
}

void TestJson() {
  const auto parsed = wos::touch::json::Parse(
      R"({"a": 1.5, "b": [true, null, "x\"y", {"c": -2}], "d": "\u00e9"})");
  Check(parsed.value.has_value(), "json parses");
  Check(parsed.value->IsObject(), "json root is an object");
  CheckNear((*parsed.value)["a"].AsNumber(), 1.5, 1e-9, "number member");
  Check((*parsed.value)["b"].IsArray() && (*parsed.value)["b"].AsArray().size() == 4, "array size");
  Check((*parsed.value)["b"].AsArray()[0].AsBool(), "bool member");
  Check((*parsed.value)["b"].AsArray()[1].IsNull(), "null member");
  Check((*parsed.value)["b"].AsArray()[2].AsString() == "x\"y", "escaped string");
  Check((*parsed.value)["b"].AsArray()[3]["c"].AsNumber() == -2.0, "nested object");
  Check((*parsed.value)["d"].AsString() == "\xc3\xa9", "\\u escape to UTF-8");
  Check((*parsed.value)["missing"].IsNull(), "missing member is null");
  Check(!wos::touch::json::Parse("{\"a\":}").value.has_value(), "malformed json rejected");
  Check(!wos::touch::json::Parse("[1] 2").value.has_value(), "trailing text rejected");
  Check(wos::touch::json::Write(*parsed.value) ==
            R"({"a":1.5,"b":[true,null,"x\"y",{"c":-2}],"d":"é"})",
        "json writes back minified");
}

void TestLayout() {
  using namespace wos::touch;
  const Layout layout = DefaultLayout();
  Check(layout.controls.size() == 18, "default layout has 18 controls");
  Check(layout.Find("a") != nullptr && layout.Find("a")->button == kA, "A button");
  Check(layout.Find("lstick")->IsStick() && layout.Find("rstick")->IsStick(), "two sticks");
  Check(layout.Find("lt")->kind == ControlKind::kLeftTrigger, "left trigger");

  const std::string text = LayoutToJson(layout);
  const auto back = LayoutFromJson(text);
  Check(back.has_value(), "layout json parses");
  Check(back->controls.size() == layout.controls.size(), "layout round trip keeps the controls");
  for (const Control& c : layout.controls) {
    const Control* other = back->Find(c.id);
    Check(other != nullptr, "control survives the round trip");
    if (other) {
      Check(other->kind == c.kind && other->button == c.button, "kind and button survive");
      CheckNear(other->x, c.x, 1e-6, "x survives");
      CheckNear(other->y, c.y, 1e-6, "y survives");
      CheckNear(other->radius, c.radius, 1e-6, "radius survives");
    }
  }

  // A partial document keeps the defaults for what it does not say.
  const auto partial = LayoutFromJson(R"({"controls":[{"id":"a","x":0.5,"y":0.5}]})");
  Check(partial.has_value(), "partial layout parses");
  Check(partial->controls.size() == layout.controls.size(), "partial layout fills the defaults");
  CheckNear(partial->Find("a")->x, 0.5f, 1e-6, "partial layout applies its values");
  Check(partial->Find("a")->button == kA, "partial layout keeps the button");
  Check(!LayoutFromJson("[]").has_value(), "a non-object is not a layout");
  Check(!LayoutFromJson("garbage").has_value(), "garbage is not a layout");
}

void TestState() {
  using namespace wos::touch;
  ControlState state;
  state.SetLayout(DefaultLayout());
  const float w = 2400.0f;
  const float h = 1080.0f;
  const float m = std::min(w, h);
  state.SetWindowSize(w, h);

  // Before the window size is known nothing registers.
  ControlState unsized;
  unsized.SetLayout(DefaultLayout());
  unsized.PointerDown(99, 0.5f * w, 0.5f * h);
  Check(unsized.PointerTarget(99).empty(), "no window size, no hits");

  Check(state.Read().buttons == 0, "idle pad is neutral");

  const Layout layout = state.GetLayout();  // a copy: Find points into it
  const Control& a = *layout.Find("a");
  const Control& lstick = *layout.Find("lstick");
  const Control& b = *layout.Find("b");

  // One finger on A, one on the left stick, moved up and right, one on B: three pointers.
  state.PointerDown(1, a.x * w, a.y * h);
  PadState s = state.Read();
  Check(s.buttons == kA, "A press");

  state.PointerDown(2, lstick.x * w, lstick.y * h);
  state.PointerMove(2, lstick.x * w + lstick.radius * m, lstick.y * h - lstick.radius * m);
  s = state.Read();
  Check(s.buttons == kA, "stick pointer does not press buttons");
  // The offset (r, -r) clamps to (1/sqrt2, -1/sqrt2) on the unit circle; the deadzone rescales the
  // rest onto the full range.
  const float expected = (std::sqrt(0.5f) - ControlState::kStickDeadzone) / (1.0f - ControlState::kStickDeadzone);
  CheckNear(s.thumb_lx / 32767.0f, expected, 0.01, "left stick x, clamped to the circle");
  CheckNear(s.thumb_ly / 32767.0f, expected, 0.01, "left stick y points up on screen");
  Check(s.thumb_rx == 0 && s.thumb_ry == 0, "right stick idle");

  state.PointerDown(3, b.x * w, b.y * h);
  s = state.Read();
  Check(s.buttons == (kA | kB), "two buttons held together");

  state.PointerUp(1);
  s = state.Read();
  Check(s.buttons == kB, "releasing A keeps B");
  Check(state.PointerTarget(2) == "lstick", "stick pointer still tracked");

  state.PointerUp(2);
  s = state.Read();
  Check(s.thumb_lx == 0 && s.thumb_ly == 0, "stick returns to center");

  // A second finger on a stick the first one holds is ignored, and the first keeps control.
  state.PointerDown(4, lstick.x * w, lstick.y * h);
  state.PointerDown(5, lstick.x * w + 10, lstick.y * h);
  state.PointerMove(5, lstick.x * w - lstick.radius * m, lstick.y * h);
  Check(state.Read().thumb_lx == 0, "second stick finger ignored");
  state.PointerMove(4, lstick.x * w - lstick.radius * m, lstick.y * h);
  Check(state.Read().thumb_lx < -30000, "first stick finger still drives it");

  // Deadzone.
  state.PointerMove(4, lstick.x * w + lstick.radius * m * 0.1f, lstick.y * h);
  Check(state.Read().thumb_lx == 0, "small stick offsets are inside the deadzone");

  state.ReleaseAll();
  s = state.Read();
  Check(s.buttons == 0 && s.thumb_lx == 0, "release all is neutral");

  // Triggers.
  const Control& lt = *layout.Find("lt");
  state.PointerDown(6, lt.x * w, lt.y * h);
  s = state.Read();
  Check(s.left_trigger == 255 && s.right_trigger == 0 && s.buttons == 0, "left trigger");
  state.PointerUp(6);

  // Touch between controls hits nothing; the smaller control on top of a stick wins.
  const Control& r3 = *layout.Find("r3");
  state.PointerDown(7, 0.5f * w, 0.5f * h);
  Check(state.PointerTarget(7).empty(), "empty area hits nothing");
  state.PointerUp(7);
  state.PointerDown(8, r3.x * w, r3.y * h);
  Check(state.PointerTarget(8) == "r3", "small control is hit");

  // Disabled: nothing registers.
  state.SetEnabled(false);
  state.PointerDown(9, a.x * w, a.y * h);
  Check(state.Read().buttons == 0, "disabled pad stays neutral");
  state.SetEnabled(true);

  // The draw snapshot mirrors the layout in pixels.
  const DrawList list = state.Snapshot();
  Check(list.items.size() == 18, "snapshot lists the controls");
  CheckNear(list.items.front().radius, lstick.radius * m, 1e-3, "snapshot radius in pixels");
}

}  // namespace

int main() {
  TestJson();
  TestLayout();
  TestState();
  if (g_failures != 0) {
    std::fprintf(stderr, "%d failure(s)\n", g_failures);
    return EXIT_FAILURE;
  }
  std::printf("touch tests passed\n");
  return EXIT_SUCCESS;
}
