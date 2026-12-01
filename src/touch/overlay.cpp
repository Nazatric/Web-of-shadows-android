#include "touch/overlay.h"

#include <algorithm>
#include <cmath>

#include <imgui.h>

#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/settings_registry.h>
#include <rex/setting.h>

#include "hooks/game_state.h"
#include "hooks/game_state_model.h"
#include "touch/atlas.h"
#include "touch/controls.h"
#include "touch/layout.h"
#include "touch/settings.h"
#include "touch/sprites.h"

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

ImU32 Rgb(uint32_t rgb, float alpha) {
  return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF,
                  static_cast<int>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f));
}

// One sprite of the atlas, centered at (cx, cy), `height` pixels tall and as wide as its pixels
// say. The texture coordinates stop half a texel inside the sprite, so linear filtering at the
// edge never picks up the neighbour in the atlas.
void DrawSprite(ImDrawList& dl, const Atlas& atlas, const sprites::Sprite& sprite, float cx, float cy,
                float height, ImU32 color) {
  const float width = height * static_cast<float>(sprite.w) / static_cast<float>(sprite.h);
  const float u0 = (static_cast<float>(sprite.x) + 0.5f) / static_cast<float>(sprites::kAtlasWidth);
  const float v0 = (static_cast<float>(sprite.y) + 0.5f) / static_cast<float>(sprites::kAtlasHeight);
  const float u1 =
      (static_cast<float>(sprite.x) + static_cast<float>(sprite.w) - 0.5f) / static_cast<float>(sprites::kAtlasWidth);
  const float v1 =
      (static_cast<float>(sprite.y) + static_cast<float>(sprite.h) - 0.5f) / static_cast<float>(sprites::kAtlasHeight);
  dl.AddImage(atlas.texture(), ImVec2(cx - width * 0.5f, cy - height * 0.5f),
              ImVec2(cx + width * 0.5f, cy + height * 0.5f), ImVec2(u0, v0), ImVec2(u1, v1), color);
}

// Draws a control with its Kenney sprites: the shape, the gold highlight twin while pressed, and
// the glyph its label has (the plain label text when it has none). False when the atlas has no
// shape for the control, so the caller falls back to the plain circle.
bool DrawSpriteControl(ImDrawList& dl, const Atlas& atlas, const DrawItem& item, const Control& c,
                       float alpha, bool labels, float font_size) {
  const ImU32 white = Rgb(0xFFFFFF, alpha);
  const ImU32 glyph_tint = Rgb(sprites::GlyphColor(c.label), alpha);
  // A floating stick idles as a hint of where the camera can be dragged; lit while a finger is on it.
  const float visibility = item.floating && !item.pressed ? alpha * 0.45f : alpha;
  const ImU32 shape_tint = Rgb(0xFFFFFF, visibility);
  const ImVec2 center(item.x, item.y);
  if (c.IsStick()) {
    const sprites::Sprite* pad = atlas.Find(sprites::ShapeFor(c));
    if (pad == nullptr) {
      return false;
    }
    const float pad_size = item.radius * 2.0f;
    DrawSprite(dl, atlas, *pad, item.x, item.y, pad_size, shape_tint);
    const sprites::Sprite* nub = atlas.Find(sprites::NubFor(pad->name));
    if (nub != nullptr) {
      // Kenney draws the knob at half the pad; the sprite sizes say so too.
      const float nub_size = pad_size * static_cast<float>(nub->h) / static_cast<float>(pad->h);
      const float nx = item.x + item.knob_dx;
      const float ny = item.y + item.knob_dy;
      DrawSprite(dl, atlas, *nub, nx, ny, nub_size, shape_tint);
      if (item.pressed) {
        if (const sprites::Sprite* glow = atlas.Find(sprites::NubHighlightFor(pad->name))) {
          DrawSprite(dl, atlas, *glow, nx, ny, nub_size, shape_tint);
        }
      }
    }
    return true;
  }
  const sprites::Sprite* shape = atlas.Find(sprites::ShapeFor(c));
  if (shape == nullptr) {
    return false;
  }
  float height = item.radius * 2.0f;
  if (shape->w > shape->h) {
    height *= 0.75f;  // a pill: 1.5 radii tall, so the hit circle reaches most of it
  } else if (c.kind == ControlKind::kButton && (c.button & (kDPadUp | kDPadDown | kDPadLeft | kDPadRight))) {
    height *= 1.25f;  // D-pad elements: the arrow sits inside its tile
  }
  DrawSprite(dl, atlas, *shape, item.x, item.y, height, shape_tint);
  if (item.pressed) {
    if (const sprites::Sprite* glow = atlas.Find(sprites::HighlightFor(shape->name))) {
      DrawSprite(dl, atlas, *glow, item.x, item.y, height, white);
    }
  }
  if (!labels) {
    return true;
  }
  if (const sprites::Sprite* glyph = atlas.Find(sprites::GlyphFor(c.label))) {
    const float shape_w = height * static_cast<float>(shape->w) / static_cast<float>(shape->h);
    const float max_glyph_h_for_w =
        shape_w * 0.60f * static_cast<float>(glyph->h) / static_cast<float>(glyph->w);
    const float glyph_h = std::min(height * 0.56f, max_glyph_h_for_w);
    DrawSprite(dl, atlas, *glyph, item.x, item.y, glyph_h, glyph_tint);
  } else {
    DrawLabel(dl, c.label.c_str(), center, font_size, white);
  }
  return true;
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

  wos::hooks::RefreshProcessGameState();
  const bool edit_mode = settings.edit_mode.Get();
  const wos::hooks::GameUiMode observed_mode = wos::hooks::CurrentGameUiMode();
  const wos::hooks::GameUiMode effective_mode =
      (edit_mode || !settings.auto_hide.Get()) ? wos::hooks::GameUiMode::kGameplay : observed_mode;
  controls_.SetUiContext(effective_mode, wos::hooks::CurrentGuestSnapshot());

  // The controls are laid out and hit-tested in the window's physical pixels, the space the
  // touch events arrive in. Keep the control state's size in step with the window on every frame
  // rather than only on a resize event: the size is 0x0 until the first resize arrives, and on
  // Android the window is created and rotated (portrait -> landscape) before the game is up.
  const rex::ui::WindowSize window = ui_->GetWindowSize();
  if (window.width_px > 0 && window.height_px > 0) {
    controls_.SetWindowSize(static_cast<float>(window.width_px), static_cast<float>(window.height_px));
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
    if (!size_logged_) {
      size_logged_ = true;
      REXLOG_INFO("touch: controls laid out for a {}x{} window, drawn at {}x{} ({:.2f}x scale)",
                  static_cast<int>(list.width), static_cast<int>(list.height),
                  static_cast<int>(io.DisplaySize.x), static_cast<int>(io.DisplaySize.y), sx);
    }
    if (logical.ui_mode == wos::hooks::GameUiMode::kGameplay) {
      DrawControls(io, logical);
    } else {
      DrawContextUi(io, logical);
    }
    DrawHandle(io, logical);
    if (toolbar_open_) {
      DrawToolbar(logical);
    }
    if (edit_mode) {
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
  // The Kenney sprites; a control the atlas has no shape for keeps the plain circle below.
  const bool sprites = atlas_.Ensure();
  for (const DrawItem& item : list.items) {
    const ImVec2 center(item.x, item.y);
    const ImU32 fill = item.pressed ? kPressedColor : kControlColor;
    const Control& c = *item.control;
    if (sprites && DrawSpriteControl(dl, atlas_, item, c, alpha, list.labels, font_size)) {
      continue;
    }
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

void TouchOverlay::DrawContextUi(ImGuiIO& io, const DrawList& list) {
  ImDrawList& dl = *ImGui::GetForegroundDrawList();
  const float w = list.width;
  const float h = list.height;
  const float font_size = ImGui::GetFontSize() * 1.05f;
  const bool sprites_ok = atlas_.Ensure();

  if (list.ui_mode == wos::hooks::GameUiMode::kStartScreen && list.start_ripple_active) {
    const float t = 1.0f - list.start_ripple_alpha;
    const float radius = (24.0f + 92.0f * t) * std::max(1.0f, io.DisplayFramebufferScale.x * 0.5f);
    const ImVec2 center(list.start_ripple_nx * w, list.start_ripple_ny * h);
    dl.AddCircle(center, radius, WithAlpha(IM_COL32(255, 255, 255, 255), list.start_ripple_alpha * 0.85f),
                 0, 3.0f);
  }

  float hud_alpha = std::clamp(list.opacity, 0.35f, 0.95f);
  if (list.ui_mode == wos::hooks::GameUiMode::kCutscene) {
    if (!list.cutscene_hud_visible) {
      return;
    }
    hud_alpha *= list.cutscene_hud_alpha;
  }

  ImFont* font = ImGui::GetFont();
  for (const UiPill& pill : list.ui_pills) {
    const float cx = pill.nx * w;
    const float cy = pill.ny * h;
    const float pw = std::max(84.0f, pill.nw * w);
    const float ph = std::max(36.0f, pill.nh * h);
    const float rounding = ph * 0.5f;
    const ImVec2 p0(cx - pw * 0.5f, cy - ph * 0.5f);
    const ImVec2 p1(cx + pw * 0.5f, cy + ph * 0.5f);

    const float fill_a = pill.pressed ? 0.82f : 0.55f * hud_alpha;
    const ImU32 fill_col =
        pill.pressed ? IM_COL32(90, 165, 255, static_cast<int>(fill_a * 255.0f))
                     : IM_COL32(18, 24, 34, static_cast<int>(fill_a * 255.0f));
    const ImU32 border_col = IM_COL32(235, 244, 255, static_cast<int>(hud_alpha * 220.0f));
    dl.AddRectFilled(p0, p1, fill_col, rounding);
    dl.AddRect(p0, p1, border_col, rounding, 0, 2.0f);

    const float icon_size = ph * 0.58f;
    const sprites::Sprite* icon = sprites_ok ? atlas_.Find(pill.icon) : nullptr;
    const ImVec2 text_size = font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, pill.label.c_str());
    const float gap = icon ? icon_size * 0.35f : 0.0f;
    const float total_w = (icon ? icon_size : 0.0f) + gap + text_size.x;
    const float start_x = cx - total_w * 0.5f;
    if (icon) {
      DrawSprite(dl, atlas_, *icon, start_x + icon_size * 0.5f, cy, icon_size,
                 WithAlpha(kControlColor, std::min(1.0f, hud_alpha + 0.15f)));
    }
    const ImVec2 text_pos(start_x + (icon ? icon_size + gap : 0.0f), cy - text_size.y * 0.5f);
    dl.AddText(font, font_size, text_pos,
               IM_COL32(255, 255, 255, static_cast<int>(std::min(1.0f, hud_alpha + 0.15f) * 255.0f)),
               pill.label.c_str());
  }

  if (list.ui_mode == wos::hooks::GameUiMode::kMenu) {
    DrawLabel(dl, "Tap menu item to select  |  Swipe anywhere to scroll",
              ImVec2(w * 0.50f, h * 0.945f), font_size * 0.9f,
              WithAlpha(IM_COL32(235, 240, 250, 255), hud_alpha * 0.85f));
  }
}

void TouchOverlay::DrawHandle(ImGuiIO& io, const DrawList& list) {
  // A small "..." in the top left corner opens and closes the toolbar (the top right holds the
  // START/BACK buttons of the default layout). It is its own tiny window, so the rest of the
  // screen never becomes ImGui's mouse target.
  static_cast<void>(io);
  const float size = std::max(36.0f, ImGui::GetFontSize() * 2.2f);
  ImGui::SetNextWindowPos(ImVec2(size * 0.4f, size * 0.4f), ImGuiCond_Always);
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
  bool auto_hide = settings.auto_hide.Get();
  if (ImGui::Checkbox("Adapt to game state (Auto)", &auto_hide)) {
    (void)settings.auto_hide.Set(auto_hide);
  }
  ImGui::TextDisabled("Game state: %s", wos::hooks::GameUiModeName(wos::hooks::CurrentGameUiMode()));
  if (auto letterbox_res = REX_SETTINGS().Find("gpu.xenos.present_letterbox"); letterbox_res) {
    bool stretch_fullscreen = (*letterbox_res)->GetText() != "true";
    if (ImGui::Checkbox("Fill landscape screen (stretch)", &stretch_fullscreen)) {
      if (auto wr = REX_SETTINGS().SetText("gpu.xenos.present_letterbox",
                                           stretch_fullscreen ? "false" : "true");
          !wr) {
        REXLOG_WARN("touch: could not update gpu.xenos.present_letterbox: {}",
                    wr.error().message);
      }
    }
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
