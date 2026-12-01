#include "touch/overlay.h"

#include <algorithm>
#include <cmath>

#include <imgui.h>

#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/settings_registry.h>
#include <rex/setting.h>

#include "touch/controls.h"
#include "touch/layout.h"
#include "touch/settings.h"

namespace wos::touch {

namespace {

constexpr ImU32 kControlColor = IM_COL32(255, 255, 255, 255);
constexpr ImU32 kPressedColor = IM_COL32(120, 200, 255, 255);
constexpr ImU32 kStickColor = IM_COL32(255, 255, 255, 255);

ImU32 WithAlpha(ImU32 color, float alpha) {
  return IM_COL32((color >> IM_COL32_R_SHIFT) & 0xFF, (color >> IM_COL32_G_SHIFT) & 0xFF,
                  (color >> IM_COL32_B_SHIFT) & 0xFF, static_cast<int>(alpha * 255.0f));
}

void DrawLabel(ImDrawList& dl, const char* text, ImVec2 center, float size, ImU32 color) {
  if (text == nullptr || *text == '\0') {
    return;
  }
  ImFont* font = ImGui::GetFont();
  const ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
  dl.AddText(font, size, ImVec2(center.x - extent.x * 0.5f, center.y - extent.y * 0.5f), color, text);
}

constexpr ImGuiWindowFlags kTransparentWindow =
    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
    ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav |
    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoMove;

}  // namespace

std::unique_ptr<rex::ui::IDialog> TouchOverlay::Create(rex::ui::IUISystem& ui) {
  return std::unique_ptr<rex::ui::IDialog>(new TouchOverlay(ui));
}

void TouchOverlay::ApplyLayoutSetting() {
  const std::string& text = Settings().layout.Get();
  if (text == applied_layout_) {
    return;
  }
  applied_layout_ = text;
  Layout layout = DefaultLayout();
  if (!text.empty()) {
    if (auto parsed = LayoutFromJson(text)) {
      layout = *parsed;
    } else {
      REXLOG_WARN("touch: the touch.layout setting is not a layout JSON object; using the default");
    }
  }
  controls_.SetLayout(layout);
}

bool TouchOverlay::Draw(ImGuiIO& io) {
  ApplyLayoutSetting();

  TouchSettings& settings = Settings();
  if (settings.opacity.Get() != controls_.GetLayout().opacity ||
      settings.scale.Get() != controls_.GetLayout().scale ||
      settings.labels.Get() != controls_.GetLayout().labels) {
    // opacity, scale and labels live in the layout for drawing; the settings are the source of
    // truth, so push them in whenever they differ.
    Layout layout = controls_.GetLayout();
    layout.opacity = static_cast<float>(settings.opacity.Get());
    layout.scale = static_cast<float>(settings.scale.Get());
    layout.labels = settings.labels.Get();
    controls_.SetLayout(layout);
  }

  const DrawList list = controls_.Snapshot();
  if (list.width <= 0.0f || list.height <= 0.0f || io.DisplaySize.x <= 0.0f) {
    return true;
  }
  // The items are in physical pixels; ImGui draws in logical units.
  const float sx = io.DisplaySize.x / list.width;
  const float sy = io.DisplaySize.y / list.height;

  DrawList logical = list;
  logical.width = io.DisplaySize.x;
  logical.height = io.DisplaySize.y;
  for (DrawItem& item : logical.items) {
    item.x *= sx;
    item.y *= sy;
    item.radius *= std::min(sx, sy);
    item.knob_dx *= sx;
    item.knob_dy *= sy;
  }

  if (settings.enabled.Get()) {
    DrawControls(io, logical);
    DrawHandle(io, logical);
    if (toolbar_open_) {
      DrawToolbar(logical);
    }
    if (settings.edit_mode.Get()) {
      DrawEditor(io, logical);
    }
  } else if (toolbar_open_) {
    DrawToolbar(logical);
  }
  return true;
}

void TouchOverlay::DrawControls(ImGuiIO& io, const DrawList& list) {
  ImDrawList& dl = *ImGui::GetForegroundDrawList();
  const float alpha = std::clamp(list.opacity, 0.05f, 1.0f);
  const float rim = std::max(2.0f, 3.0f * io.DisplayFramebufferScale.x);
  const float font_size = ImGui::GetFontSize() * 1.15f;
  for (const DrawItem& item : list.items) {
    const ImVec2 center(item.x, item.y);
    const ImU32 fill = item.pressed ? kPressedColor : kControlColor;
    const Control& c = *item.control;
    if (c.IsStick()) {
      dl.AddCircleFilled(center, item.radius, WithAlpha(kControlColor, alpha * 0.18f));
      dl.AddCircle(center, item.radius, WithAlpha(kStickColor, alpha * 0.9f), 0, rim);
      const ImVec2 knob(item.x + item.knob_dx, item.y + item.knob_dy);
      dl.AddCircleFilled(knob, item.radius * 0.42f, WithAlpha(fill, alpha));
      dl.AddCircle(knob, item.radius * 0.42f, WithAlpha(kStickColor, alpha), 0, rim * 0.6f);
      if (list.labels) {
        DrawLabel(dl, c.label.c_str(), knob, font_size, WithAlpha(IM_COL32(0, 0, 0, 255), alpha));
      }
    } else {
      dl.AddCircleFilled(center, item.radius, WithAlpha(fill, alpha * (item.pressed ? 0.9f : 0.45f)));
      dl.AddCircle(center, item.radius, WithAlpha(kControlColor, alpha * (item.pressed ? 1.0f : 0.8f)), 0,
                   rim);
      if (list.labels) {
        DrawLabel(dl, c.label.c_str(), center, font_size, WithAlpha(IM_COL32(0, 0, 0, 255), alpha));
      }
    }
  }
}

void TouchOverlay::DrawHandle(ImGuiIO& io, const DrawList& list) {
  // A small gear in the top right corner opens and closes the toolbar. It is its own tiny window,
  // so the rest of the screen never becomes ImGui's mouse target.
  const float size = std::max(36.0f, ImGui::GetFontSize() * 2.2f);
  ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - size * 1.4f, size * 0.4f), ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(size, size), ImGuiCond_Always);
  static_cast<void>(list);
  if (ImGui::Begin("##touch-handle", nullptr, kTransparentWindow)) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1, 1, 1, 0.25f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1, 1, 1, 0.45f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(1, 1, 1, 0.6f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 0.9f));
    if (ImGui::Button(toolbar_open_ ? "x" : "...", ImVec2(size, size))) {
      toolbar_open_ = !toolbar_open_;
      if (!toolbar_open_) {
        (void)Settings().edit_mode.Set(false);
      }
    }
    ImGui::PopStyleColor(4);
  }
  ImGui::End();
}

void TouchOverlay::DrawEditor(ImGuiIO& io, const DrawList& list) {
  // One full-screen window of invisible buttons, so a drag moves a control and selects it.
  ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
  ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  if (ImGui::Begin("##touch-editor", nullptr, kTransparentWindow)) {
    for (const DrawItem& item : list.items) {
      const std::string id = "##touch-" + item.control->id;
      const ImVec2 top_left(item.x - item.radius, item.y - item.radius);
      ImGui::SetCursorScreenPos(top_left);
      ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1, 1, 1, 0.12f));
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1, 1, 1, 0.25f));
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.5f, 0.8f, 1.0f, 0.45f));
      ImGui::InvisibleButton(id.c_str(), ImVec2(item.radius * 2.0f, item.radius * 2.0f));
      const bool active = ImGui::IsItemActive();
      if (active) {
        selected_ = item.control->id;
      }
      if (ImGui::IsItemActivated()) {
        dragging_ = item.control->id;
        drag_origin_x_ = item.x;
        drag_origin_y_ = item.y;
      }
      if (active && dragging_ == item.control->id) {
        const ImVec2 delta = ImGui::GetMouseDragDelta(0, 0.0f);
        const float x = (drag_origin_x_ + delta.x) / io.DisplaySize.x;
        const float y = (drag_origin_y_ + delta.y) / io.DisplaySize.y;
        controls_.MoveControl(item.control->id, x, y);
      }
      if (ImGui::IsItemDeactivated() && dragging_ == item.control->id) {
        dragging_.clear();
      }
      if (selected_ == item.control->id) {
        ImDrawList& dl = *ImGui::GetWindowDrawList();
        dl.AddCircle(ImVec2(item.x, item.y), item.radius + 4.0f, IM_COL32(120, 200, 255, 255), 0, 3.0f);
      }
      ImGui::PopStyleColor(3);
    }
  }
  ImGui::End();
  ImGui::PopStyleVar();
}

void TouchOverlay::DrawToolbar(const DrawList& list) {
  static_cast<void>(list);
  TouchSettings& settings = Settings();
  ImGui::SetNextWindowPos(ImVec2(12.0f, 12.0f), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(380.0f, 0.0f), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Touch controls")) {
    ImGui::End();
    return;
  }
  bool enabled = settings.enabled.Get();
  if (ImGui::Checkbox("Show controls", &enabled)) {
    (void)settings.enabled.Set(enabled);
  }
  float opacity = static_cast<float>(settings.opacity.Get());
  if (ImGui::SliderFloat("Opacity", &opacity, 0.05f, 1.0f, "%.2f")) {
    (void)settings.opacity.Set(opacity);
  }
  float scale = static_cast<float>(settings.scale.Get());
  if (ImGui::SliderFloat("Size", &scale, 0.5f, 2.5f, "%.2f")) {
    (void)settings.scale.Set(scale);
  }
  bool labels = settings.labels.Get();
  if (ImGui::Checkbox("Labels", &labels)) {
    (void)settings.labels.Set(labels);
  }
  bool edit = settings.edit_mode.Get();
  if (ImGui::Checkbox("Edit layout (drag controls)", &edit)) {
    (void)settings.edit_mode.Set(edit);
  }

  // Every control of the layout, hidden ones too: pick one here or by touching it in the editor.
  const Layout layout = controls_.GetLayout();
  if (selected_.empty() || layout.Find(selected_) == nullptr) {
    selected_ = layout.controls.empty() ? std::string{} : layout.controls.front().id;
  }
  if (ImGui::BeginCombo("Control", selected_.c_str())) {
    for (const Control& c : layout.controls) {
      const bool picked = c.id == selected_;
      if (ImGui::Selectable((c.label.empty() ? c.id : c.label).c_str(), picked)) {
        selected_ = c.id;
      }
      if (picked) {
        ImGui::SetItemDefaultFocus();
      }
    }
    ImGui::EndCombo();
  }
  if (const Control* c = layout.Find(selected_)) {
    float radius = c->radius;
    if (ImGui::SliderFloat("Size of control", &radius, 0.01f, 0.5f, "%.3f")) {
      controls_.ScaleControl(selected_, radius);
    }
    bool visible = c->visible;
    if (ImGui::Checkbox("Visible", &visible)) {
      Layout edited = controls_.GetLayout();
      if (Control* target = edited.Find(selected_)) {
        target->visible = visible;
      }
      controls_.SetLayout(edited);
    }
  }

  ImGui::Spacing();
  if (ImGui::Button("Reset layout")) {
    (void)settings.layout.Set(std::string{});
    applied_layout_.clear();
    Layout reset = DefaultLayout();
    reset.opacity = static_cast<float>(settings.opacity.Get());
    reset.scale = static_cast<float>(settings.scale.Get());
    reset.labels = settings.labels.Get();
    controls_.SetLayout(reset);
  }
  ImGui::SameLine();
  if (ImGui::Button("Save layout")) {
    Layout current = controls_.GetLayout();
    current.opacity = static_cast<float>(settings.opacity.Get());
    current.scale = static_cast<float>(settings.scale.Get());
    current.labels = settings.labels.Get();
    if (auto stored = settings.layout.Set(LayoutToJson(current)); !stored) {
      REXLOG_WARN("touch: could not store the layout: {}", stored.error().message);
    }
    const std::filesystem::path file = REX_PATHS().config_file.Get();
    if (!file.empty()) {
      if (auto written = REX_SETTINGS().Save(file); !written) {
        REXLOG_WARN("touch: could not save the settings to {}: {}", file.string(),
                    written.error().message);
      }
    }
  }
  ImGui::TextDisabled("The layout is saved to the config file.");
  ImGui::End();
}

}  // namespace wos::touch
