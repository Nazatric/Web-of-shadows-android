#include "touch/overlay.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>

#include <imgui.h>

#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/setting.h>
#include <rex/settings_registry.h>

#include "hooks/game_state.h"
#include "hooks/game_state_model.h"
#include "touch/atlas.h"
#include "touch/controls.h"
#include "touch/layout.h"
#include "touch/settings.h"
#include "touch/sprites.h"
#include "wos/video_settings.h"

namespace wos::touch {

namespace {

constexpr ImU32 kControlColor = IM_COL32(255, 255, 255, 255);
constexpr ImU32 kPressedColor = IM_COL32(120, 200, 255, 255);
constexpr ImU32 kStickColor = IM_COL32(255, 255, 255, 255);

constexpr ImGuiWindowFlags kTransparentWindow =
    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
    ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus |
    ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
    ImGuiWindowFlags_NoMove;

constexpr ImGuiWindowFlags kPanelWindow =
    ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
    ImGuiWindowFlags_NoFocusOnAppearing;

ImU32 WithAlpha(ImU32 color, float alpha) {
  return IM_COL32((color >> IM_COL32_R_SHIFT) & 0xFF, (color >> IM_COL32_G_SHIFT) & 0xFF,
                  (color >> IM_COL32_B_SHIFT) & 0xFF, static_cast<int>(alpha * 255.0f));
}

ImU32 Rgb(uint32_t rgb, float alpha) {
  return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF,
                  static_cast<int>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f));
}

void DrawLabel(ImDrawList& dl, const char* text, ImVec2 center, float size, ImU32 color) {
  if (text == nullptr || *text == '\0') {
    return;
  }
  ImFont* font = ImGui::GetFont();
  const ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
  dl.AddText(font, size, ImVec2(center.x - extent.x * 0.5f, center.y - extent.y * 0.5f), color,
             text);
}

void DrawSprite(ImDrawList& dl, const Atlas& atlas, const sprites::Sprite& sprite, float cx,
                float cy, float height, ImU32 color) {
  const float width = height * static_cast<float>(sprite.w) / static_cast<float>(sprite.h);
  const float u0 =
      (static_cast<float>(sprite.x) + 0.5f) / static_cast<float>(sprites::kAtlasWidth);
  const float v0 =
      (static_cast<float>(sprite.y) + 0.5f) / static_cast<float>(sprites::kAtlasHeight);
  const float u1 = (static_cast<float>(sprite.x) + static_cast<float>(sprite.w) - 0.5f) /
                   static_cast<float>(sprites::kAtlasWidth);
  const float v1 = (static_cast<float>(sprite.y) + static_cast<float>(sprite.h) - 0.5f) /
                   static_cast<float>(sprites::kAtlasHeight);
  dl.AddImage(atlas.texture(), ImVec2(cx - width * 0.5f, cy - height * 0.5f),
              ImVec2(cx + width * 0.5f, cy + height * 0.5f), ImVec2(u0, v0), ImVec2(u1, v1),
              color);
}

bool DrawSpriteControl(ImDrawList& dl, const Atlas& atlas, const DrawItem& item, const Control& c,
                       float alpha, bool labels, float font_size) {
  const ImU32 white = Rgb(0xFFFFFF, alpha);
  const ImU32 glyph_tint = Rgb(sprites::GlyphColor(c.label), alpha);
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
  const float flash = item.pressed ? 1.0f : std::clamp(item.press_flash, 0.0f, 1.0f);
  const int tint_r = static_cast<int>(255.0f + (120.0f - 255.0f) * flash);
  const int tint_g = static_cast<int>(255.0f + (212.0f - 255.0f) * flash);
  const int tint_b = 255;
  const ImU32 active_shape_tint = IM_COL32(
      tint_r, tint_g, tint_b,
      static_cast<int>(std::min(1.0f, visibility * (1.0f + 0.30f * flash)) * 255.0f));
  float height = item.radius * 2.0f;
  if (shape->w > shape->h) {
    height *= 0.75f;
  } else if (c.kind == ControlKind::kButton &&
             (c.button & (kDPadUp | kDPadDown | kDPadLeft | kDPadRight))) {
    height *= 1.25f;
  }
  const float draw_h = height * (1.0f + 0.15f * flash);
  DrawSprite(dl, atlas, *shape, item.x, item.y, draw_h, active_shape_tint);
  if (flash > 0.01f) {
    if (const sprites::Sprite* glow = atlas.Find(sprites::HighlightFor(shape->name))) {
      DrawSprite(dl, atlas, *glow, item.x, item.y, draw_h, Rgb(0xFFFFFF, std::min(1.0f, alpha * 1.25f) * flash));
    }
    const float halo_r = item.radius * (1.06f + 0.22f * (1.0f - flash));
    dl.AddCircle(center, halo_r, WithAlpha(IM_COL32(120, 215, 255, 255), 0.92f * flash), 0, 3.5f);
  }
  if (!labels) {
    return true;
  }
  if (const sprites::Sprite* glyph = atlas.Find(sprites::GlyphFor(c.label))) {
    const float shape_w = draw_h * static_cast<float>(shape->w) / static_cast<float>(shape->h);
    const float max_glyph_h_for_w =
        shape_w * 0.60f * static_cast<float>(glyph->h) / static_cast<float>(glyph->w);
    const float glyph_h = std::min(draw_h * 0.56f, max_glyph_h_for_w);
    DrawSprite(dl, atlas, *glyph, item.x, item.y, glyph_h, glyph_tint);
  } else {
    DrawLabel(dl, c.label.c_str(), center, font_size, white);
  }
  return true;
}

std::string ReadSettingText(std::string_view name, std::string_view fallback = "") {
  if (auto found = REX_SETTINGS().Find(name); found && *found) {
    return (*found)->GetText();
  }
  return std::string(fallback);
}

bool WriteSettingText(std::string_view name, std::string_view value) {
  auto wr = REX_SETTINGS().SetText(name, value);
  if (!wr) {
    REXLOG_WARN("wos: could not set '{}'='{}': {}", name, value, wr.error().message);
    return false;
  }
  return true;
}

void SaveAllSettingsToConfig() {
  const std::filesystem::path file = REX_PATHS().config_file.Get();
  if (file.empty()) {
    return;
  }
  if (auto written = REX_SETTINGS().Save(file); !written) {
    REXLOG_WARN("wos: could not save settings to {}: {}", file.string(),
                written.error().message);
  }
}

void PushNativeCardStyle(const ImGuiIO& io) {
  const float base = std::max(12.0f, ImGui::GetFontSize());
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 7.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, 7.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.5f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(base * 0.85f, base * 0.70f));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(base * 0.65f, base * 0.45f));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(base * 0.50f, base * 0.48f));
  ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, std::max(16.0f, io.DisplaySize.y * 0.045f));
  ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, std::max(14.0f, io.DisplaySize.y * 0.036f));

  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.055f, 0.075f, 0.110f, 0.92f));
  ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.32f, 0.48f, 0.74f, 0.55f));
  ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.14f, 0.18f, 0.25f, 0.95f));
  ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.20f, 0.27f, 0.37f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.24f, 0.34f, 0.48f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.22f, 0.31f, 0.95f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.34f, 0.52f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.20f, 0.46f, 0.86f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_SliderGrab, ImVec4(0.28f, 0.56f, 0.96f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, ImVec4(0.45f, 0.72f, 1.0f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_CheckMark, ImVec4(0.40f, 0.74f, 1.0f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.97f, 1.0f, 1.0f));
}

void PopNativeCardStyle() {
  ImGui::PopStyleColor(12);
  ImGui::PopStyleVar(10);
}

struct LegendEntry {
  const char* icon;
  const char* label;
};

// The title's own prompt row ("(A) NAVIGATE  (B) SELECT  (Y) STORAGE DEVICE") is a baked glyph
// texture: it names controller buttons even on a phone with no controller, and swapping the
// texture would need a texture-upload hook. Cover that row with the same three verbs written in
// touch terms, using the icons that are actually on screen, so a prompt never tells a touch
// player to press a button that does not exist.
void DrawPromptLegend(ImDrawList& dl, const Atlas& atlas, bool sprites_ok, float w, float h,
                      float alpha, ImFont* font, const LegendEntry* entries, int count) {
  if (entries == nullptr || count <= 0) {
    return;
  }
  const float a = std::clamp(alpha, 0.0f, 1.0f);
  const float x0 = 0.190f * w;
  const float x1 = 0.620f * w;
  const float y0 = 0.842f * h;
  const float y1 = 0.912f * h;
  const ImVec2 p0(x0, y0);
  const ImVec2 p1(x1, y1);
  const float rounding = (y1 - y0) * 0.5f;
  dl.AddRectFilled(p0, p1, IM_COL32(8, 12, 18, static_cast<int>(a * 236.0f)), rounding);
  dl.AddRect(p0, p1, IM_COL32(150, 190, 230, static_cast<int>(a * 95.0f)), rounding, 0, 1.2f);

  const float cy = (y0 + y1) * 0.5f;
  const float icon_h = (y1 - y0) * 0.54f;
  const float font_size = (y1 - y0) * 0.34f;
  const float slot_w = (x1 - x0) / static_cast<float>(count);
  const ImU32 text_col = IM_COL32(235, 242, 250, static_cast<int>(a * 255.0f));
  for (int index = 0; index < count; ++index) {
    const LegendEntry& entry = entries[index];
    const sprites::Sprite* sprite = sprites_ok ? atlas.Find(entry.icon) : nullptr;
    const ImVec2 text_size = font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, entry.label);
    const float icon_w =
        sprite != nullptr ? icon_h * static_cast<float>(sprite->w) / static_cast<float>(sprite->h)
                          : 0.0f;
    const float gap = sprite != nullptr ? icon_h * 0.30f : 0.0f;
    const float total = icon_w + gap + text_size.x;
    const float start = x0 + slot_w * static_cast<float>(index) + (slot_w - total) * 0.5f;
    if (sprite != nullptr) {
      DrawSprite(dl, atlas, *sprite, start + icon_w * 0.5f, cy, icon_h, text_col);
    }
    dl.AddText(font, font_size, ImVec2(start + icon_w + gap, cy - text_size.y * 0.5f), text_col,
               entry.label);
  }
}

void DrawSectionHeader(const char* title) {
  ImGui::Spacing();
  ImGui::TextColored(ImVec4(0.55f, 0.78f, 1.0f, 1.0f), "%s", title);
  ImGui::Separator();
}

template <size_t N>
bool DrawSegmentedRow(const char* id, const std::array<const char*, N>& labels, int& selected_idx) {
  bool changed = false;
  const float avail = ImGui::GetContentRegionAvail().x;
  const float gap = ImGui::GetStyle().ItemSpacing.x;
  const float btn_w = std::max(32.0f, (avail - gap * static_cast<float>(N - 1)) / static_cast<float>(N));
  const float btn_h = std::max(28.0f, ImGui::GetFrameHeight() * 1.15f);
  ImGui::PushID(id);
  for (size_t i = 0; i < N; ++i) {
    if (i > 0) {
      ImGui::SameLine();
    }
    const bool active = static_cast<int>(i) == selected_idx;
    if (active) {
      ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.46f, 0.88f, 1.0f));
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.24f, 0.54f, 0.96f, 1.0f));
    }
    if (ImGui::Button(labels[i], ImVec2(btn_w, btn_h))) {
      if (!active) {
        selected_idx = static_cast<int>(i);
        changed = true;
      }
    }
    if (active) {
      ImGui::PopStyleColor(2);
    }
  }
  ImGui::PopID();
  return changed;
}

}  // namespace

std::unique_ptr<rex::ui::IDialog> TouchOverlay::Create(rex::ui::IUISystem& ui) {
  return std::unique_ptr<rex::ui::IDialog>(new TouchOverlay(ui));
}

void TouchOverlay::ApplyTouchSettings() {
  const std::string& text = Settings().layout.Get();
  if (text != applied_layout_) {
    applied_layout_ = text;
    Layout layout = DefaultLayout();
    if (!text.empty()) {
      if (auto parsed = LayoutFromJson(text)) {
        layout = *parsed;
      } else {
        REXLOG_WARN("touch: the touch.layout setting is not a layout JSON object; using default");
      }
    }
    controls_.SetLayout(layout);
  }

  TouchSettings& settings = Settings();
  controls_.SetEnabled(settings.enabled.Get());
  controls_.SetStickDeadzone(static_cast<float>(settings.deadzone.Get()));
  controls_.SetCameraSensitivity(static_cast<float>(settings.camera_sensitivity.Get()));

  if (settings.opacity.Get() != controls_.GetLayout().opacity ||
      settings.scale.Get() != controls_.GetLayout().scale ||
      settings.labels.Get() != controls_.GetLayout().labels) {
    Layout layout = controls_.GetLayout();
    layout.opacity = static_cast<float>(settings.opacity.Get());
    layout.scale = static_cast<float>(settings.scale.Get());
    layout.labels = settings.labels.Get();
    controls_.SetLayout(layout);
  }
}

void TouchOverlay::SyncAspectSettings(bool movie_playing) {
  const rex::ui::WindowSize win = ui_->GetWindowSize();
  const wos::hooks::AspectMode mode = wos::hooks::ParseAspectMode(Video().aspect_mode.Get());
  const bool fmv_fill = Video().fmv_fill.Get();
  const wos::hooks::PresentAspectPlan plan = wos::hooks::ComputePresentAspectPlan(
      mode, movie_playing, fmv_fill, static_cast<int32_t>(win.width_px),
      static_cast<int32_t>(win.height_px));

  if (!aspect_initialized_ || plan.letterbox != last_letterbox_) {
    if (WriteSettingText("gpu.xenos.present_letterbox", plan.letterbox ? "true" : "false")) {
      last_letterbox_ = plan.letterbox;
    }
  }
  if (!aspect_initialized_ || plan.present_aspect != last_present_aspect_) {
    if (WriteSettingText("gpu.xenos.present_aspect", plan.present_aspect)) {
      last_present_aspect_ = plan.present_aspect;
    }
  }
  aspect_initialized_ = true;

  const wos::hooks::GuestSnapshot snap = wos::hooks::CurrentGuestSnapshot();
  if (snap.memory_ready) {
    wos::hooks::SyncGuestAspectRatio(plan.guest_aspect);
  }
}

bool TouchOverlay::Draw(ImGuiIO& io) {
  ApplyTouchSettings();

  wos::hooks::RefreshProcessGameState();
  const wos::hooks::GuestSnapshot snapshot = wos::hooks::CurrentGuestSnapshot();
  const bool in_options = wos::hooks::IsInOptionsMenu();
  if (in_options && !was_in_options_) {
    options_collapsed_ = false;
  } else if (!in_options && was_in_options_) {
    options_collapsed_ = false;
  }
  was_in_options_ = in_options;

  SyncAspectSettings(wos::hooks::IsMoviePlaying(snapshot));

  const bool edit_mode = Settings().edit_mode.Get();
  controls_.SetEditingLayout(edit_mode);

  const wos::hooks::GameUiMode observed_mode = wos::hooks::CurrentGameUiMode();
  const wos::hooks::GameUiMode effective_mode =
      (edit_mode || !Settings().auto_hide.Get()) ? wos::hooks::GameUiMode::kGameplay : observed_mode;
  controls_.SetUiContext(effective_mode, snapshot);

  const rex::ui::WindowSize window = ui_->GetWindowSize();
  if (window.width_px > 0 && window.height_px > 0) {
    controls_.SetWindowSize(static_cast<float>(window.width_px),
                            static_cast<float>(window.height_px));
  }
  const DrawList list = controls_.Snapshot();
  if (list.width <= 0.0f || list.height <= 0.0f || io.DisplaySize.x <= 0.0f) {
    return true;
  }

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

  if (Settings().enabled.Get()) {
    if (!size_logged_) {
      size_logged_ = true;
      REXLOG_INFO("touch: controls laid out for a {}x{} window, drawn at {}x{} ({:.2f}x scale)",
                  static_cast<int>(list.width), static_cast<int>(list.height),
                  static_cast<int>(io.DisplaySize.x), static_cast<int>(io.DisplaySize.y), sx);
    }
    if (logical.ui_mode == wos::hooks::GameUiMode::kGameplay) {
      DrawControls(io, logical);
    } else if (logical.ui_mode != wos::hooks::GameUiMode::kUnknown) {
      DrawContextUi(io, logical);
    }
  }

  if (edit_mode) {
    DrawEditor(io, logical);
    DrawEditorBar(io);
  } else if (in_options) {
    DrawOptionsHub(io, in_options);
  } else {
    controls_.SetUiBlockerRect(0.0f, 0.0f, 0.0f, 0.0f);
  }
  return true;
}

void TouchOverlay::DrawControls(ImGuiIO& io, const DrawList& list) {
  ImDrawList& dl = *ImGui::GetForegroundDrawList();
  const float alpha = std::clamp(list.opacity, 0.05f, 1.0f);
  const float rim = std::max(2.0f, 3.0f * io.DisplayFramebufferScale.x);
  const float font_size = ImGui::GetFontSize() * 1.05f;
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
      const float flash = item.pressed ? 1.0f : std::clamp(item.press_flash, 0.0f, 1.0f);
      const float r = item.radius * (1.0f + 0.10f * flash);
      dl.AddCircleFilled(center, r,
                         WithAlpha(flash > 0.01f ? kPressedColor : fill,
                                   alpha * (0.45f + 0.45f * flash)));
      dl.AddCircle(center, r, WithAlpha(kControlColor, alpha * (0.8f + 0.2f * flash)), 0, rim);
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
  const float font_size = ImGui::GetFontSize() * 0.95f;
  const bool sprites_ok = atlas_.Ensure();

  if (list.start_ripple_active) {
    const float t = 1.0f - list.start_ripple_alpha;
    const float radius =
        (24.0f + 92.0f * t) * std::max(1.0f, io.DisplayFramebufferScale.x * 0.5f);
    const ImVec2 center(list.start_ripple_nx * w, list.start_ripple_ny * h);
    dl.AddCircle(center, radius,
                 WithAlpha(IM_COL32(120, 210, 255, 255), list.start_ripple_alpha * 0.85f), 0, 3.0f);
    dl.AddCircleFilled(center, 10.0f * std::max(1.0f, io.DisplayFramebufferScale.x * 0.5f),
                       WithAlpha(IM_COL32(255, 255, 255, 255), list.start_ripple_alpha * 0.35f));
  }

  float hud_alpha = std::clamp(list.opacity, 0.35f, 0.95f);
  if (list.ui_mode == wos::hooks::GameUiMode::kCutscene) {
    if (!list.cutscene_hud_visible) {
      return;
    }
    hud_alpha *= list.cutscene_hud_alpha;
  }

  if (list.ui_mode == wos::hooks::GameUiMode::kMenu) {
    // Subtle dark backing under the menu D-pad hub so directional sprites pop over dark menus.
    const ImVec2 dp_center(0.115f * w, 0.780f * h);
    const float dp_bg_r = std::max(54.0f, h * 0.145f);
    dl.AddCircleFilled(dp_center, dp_bg_r, IM_COL32(14, 20, 30, static_cast<int>(hud_alpha * 115.0f)));
    dl.AddCircle(dp_center, dp_bg_r, IM_COL32(220, 234, 255, static_cast<int>(hud_alpha * 70.0f)),
                 0, 1.5f);
  }

  ImFont* font = ImGui::GetFont();

  // Cover the title's baked controller-glyph row with the matching touch legend. Only while touch
  // is the active modality: with a controller the title's own glyphs are the right ones. The
  // entries come from the same pills that are drawn on the right, so the legend can never drift
  // from what the touch UI actually does (or from the current menu's verbs).
  if (list.modality == InputModality::kTouch &&
      (list.ui_mode == wos::hooks::GameUiMode::kMenu ||
       list.ui_mode == wos::hooks::GameUiMode::kLoading)) {
    static constexpr const char* kLegendIds[] = {
        "ui_menu_confirm", "ui_menu_back", "ui_menu_storage",
        "ui_load_continue", "ui_load_back",
    };
    LegendEntry legend[3];
    int legend_count = 0;
    for (const char* id : kLegendIds) {
      if (legend_count >= 3) {
        break;
      }
      for (const UiPill& pill : list.ui_pills) {
        if (pill.id == id && !pill.label.empty()) {
          legend[legend_count].icon = pill.icon.c_str();
          legend[legend_count].label = pill.label.c_str();
          ++legend_count;
          break;
        }
      }
    }
    DrawPromptLegend(dl, atlas_, sprites_ok, w, h, std::clamp(hud_alpha + 0.55f, 0.0f, 1.0f), font,
                     legend, legend_count);
  }

  for (const UiPill& pill : list.ui_pills) {
    const float cx = pill.nx * w;
    const float cy = pill.ny * h;
    const float flash = pill.pressed ? 1.0f : std::clamp(pill.press_flash, 0.0f, 1.0f);

    if (pill.is_dpad) {
      const float dpad_h = std::max(40.0f, pill.nh * h) * (1.0f + 0.16f * flash);
      const float dpad_r = dpad_h * 0.54f;
      if (flash > 0.01f) {
        dl.AddCircleFilled(ImVec2(cx, cy), dpad_r * 1.10f,
                           IM_COL32(72, 178, 255, static_cast<int>(160.0f * flash)));
        dl.AddCircle(ImVec2(cx, cy), dpad_r * (1.14f + 0.18f * (1.0f - flash)),
                     IM_COL32(160, 230, 255, static_cast<int>(245.0f * flash)), 0, 3.0f);
      }
      if (const sprites::Sprite* arrow = sprites_ok ? atlas_.Find(pill.icon) : nullptr) {
        const ImU32 arrow_col =
            flash > 0.01f ? IM_COL32(140, 224, 255, 255)
                          : WithAlpha(kControlColor, std::min(1.0f, hud_alpha + 0.25f));
        DrawSprite(dl, atlas_, *arrow, cx, cy, dpad_h, arrow_col);
        if (flash > 0.01f) {
          if (const sprites::Sprite* glow = atlas_.Find(sprites::HighlightFor(arrow->name))) {
            DrawSprite(dl, atlas_, *glow, cx, cy, dpad_h, Rgb(0xFFFFFF, flash));
          }
        }
      }
      continue;
    }

    const float pw = std::max(96.0f, pill.nw * w) + 8.0f * flash;
    const float ph = std::max(40.0f, pill.nh * h) + 5.0f * flash;
    const float rounding = ph * 0.5f;
    const ImVec2 p0(cx - pw * 0.5f, cy - ph * 0.5f);
    const ImVec2 p1(cx + pw * 0.5f, cy + ph * 0.5f);

    const float base_fill_a = 0.72f * hud_alpha;
    const float active_fill_a = std::max(base_fill_a, 0.94f * flash);
    const int fill_r = static_cast<int>(18.0f + (76.0f - 18.0f) * flash);
    const int fill_g = static_cast<int>(24.0f + (168.0f - 24.0f) * flash);
    const int fill_b = static_cast<int>(36.0f + (255.0f - 36.0f) * flash);
    if (flash > 0.01f) {
      dl.AddRect(ImVec2(p0.x - 5.0f, p0.y - 5.0f), ImVec2(p1.x + 5.0f, p1.y + 5.0f),
                 IM_COL32(130, 220, 255, static_cast<int>(235.0f * flash)), rounding + 5.0f, 0,
                 3.5f);
    }
    dl.AddRectFilled(p0, p1, IM_COL32(fill_r, fill_g, fill_b, static_cast<int>(active_fill_a * 255.0f)),
                     rounding);
    const ImU32 border_col = flash > 0.01f
                                 ? IM_COL32(255, 255, 255, static_cast<int>((0.80f + 0.20f * flash) * 255.0f))
                                 : IM_COL32(228, 238, 255, static_cast<int>(hud_alpha * 225.0f));
    dl.AddRect(p0, p1, border_col, rounding, 0, 1.8f + 1.1f * flash);

    const float icon_size = ph * 0.56f;
    const sprites::Sprite* icon = sprites_ok ? atlas_.Find(pill.icon) : nullptr;
    const ImVec2 text_size = font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, pill.label.c_str());
    const float gap = icon && !pill.label.empty() ? icon_size * 0.34f : 0.0f;
    const float total_w = (icon ? icon_size : 0.0f) + gap + text_size.x;
    const float start_x = cx - total_w * 0.5f;
    if (icon) {
      uint32_t rgb = 0xFFFFFF;
      if (pill.icon == "icon_button_a") {
        rgb = 0x6CCB5F;
      } else if (pill.icon == "icon_button_b") {
        rgb = 0xEB5345;
      } else if (pill.icon == "icon_button_y") {
        rgb = 0xF2C33C;
      }
      DrawSprite(dl, atlas_, *icon, start_x + icon_size * 0.5f, cy, icon_size,
                 Rgb(rgb, std::min(1.0f, hud_alpha + 0.20f)));
    }
    if (!pill.label.empty()) {
      const ImVec2 text_pos(start_x + (icon ? icon_size + gap : 0.0f), cy - text_size.y * 0.5f);
      dl.AddText(
          font, font_size, text_pos,
          IM_COL32(255, 255, 255, static_cast<int>(std::min(1.0f, hud_alpha + 0.20f) * 255.0f)),
          pill.label.c_str());
    }
  }
}

void TouchOverlay::DrawOptionsHub(ImGuiIO& io, bool in_options_menu) {
  if (!in_options_menu) {
    controls_.SetUiBlockerRect(0.0f, 0.0f, 0.0f, 0.0f);
    return;
  }

  const float w = io.DisplaySize.x;
  const float h = io.DisplaySize.y;
  PushNativeCardStyle(io);

  if (options_collapsed_) {
    const float pill_w = std::max(148.0f, w * 0.21f);
    const float pill_h = std::max(34.0f, h * 0.095f);
    const float px = w * 0.62f;
    const float py = h * 0.038f;
    ImGui::SetNextWindowPos(ImVec2(px, py), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(pill_w, pill_h), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 4.0f));
    if (ImGui::Begin("##wos-opt-pill", nullptr, kPanelWindow | ImGuiWindowFlags_NoScrollbar)) {
      ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.42f, 0.84f, 0.96f));
      if (ImGui::Button("Port Video & Touch", ImVec2(-1.0f, -1.0f))) {
        options_collapsed_ = false;
      }
      ImGui::PopStyleColor();
      const ImVec2 wp = ImGui::GetWindowPos();
      const ImVec2 ws = ImGui::GetWindowSize();
      controls_.SetUiBlockerRect(wp.x / w, wp.y / h, (wp.x + ws.x) / w, (wp.y + ws.y) / h);
    }
    ImGui::End();
    ImGui::PopStyleVar();
    PopNativeCardStyle();
    return;
  }

  // Right-docked card leaving the left half open so the player can see & tap the game's Options.
  const float panel_w = std::clamp(w * 0.47f, 320.0f, 540.0f);
  const float panel_x = w - panel_w - std::max(12.0f, w * 0.02f);
  const float panel_y = std::max(44.0f, h * 0.145f);
  const float panel_h = std::max(210.0f, h * 0.72f);
  ImGui::SetNextWindowPos(ImVec2(panel_x, panel_y), ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(panel_w, panel_h), ImGuiCond_Always);

  if (ImGui::Begin("##wos-options-hub", nullptr, kPanelWindow)) {
    const bool sprites_ok = atlas_.Ensure();
    const float tab_h = std::max(30.0f, ImGui::GetFrameHeight() * 1.18f);
    const float hide_w = std::max(64.0f, panel_w * 0.18f);
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float tab_w =
        std::max(72.0f, (ImGui::GetContentRegionAvail().x - hide_w - gap * 2.0f) * 0.5f);

    auto draw_tab = [&](const char* id, const char* label, std::string_view icon_name, HubTab tab) {
      const bool active = active_tab_ == tab;
      if (active) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.46f, 0.88f, 1.0f));
      }
      const ImVec2 pos = ImGui::GetCursorScreenPos();
      const bool clicked = ImGui::Button(id, ImVec2(tab_w, tab_h));
      if (active) {
        ImGui::PopStyleColor();
      }
      if (clicked) {
        active_tab_ = tab;
      }
      ImDrawList& dl = *ImGui::GetWindowDrawList();
      ImFont* font = ImGui::GetFont();
      const float font_sz = ImGui::GetFontSize();
      const ImVec2 tsz = font->CalcTextSizeA(font_sz, FLT_MAX, 0.0f, label);
      const sprites::Sprite* icon = sprites_ok ? atlas_.Find(icon_name) : nullptr;
      const float icon_sz = tab_h * 0.54f;
      const float igap = icon ? icon_sz * 0.30f : 0.0f;
      const float total_w = (icon ? icon_sz : 0.0f) + igap + tsz.x;
      const float start_x = pos.x + (tab_w - total_w) * 0.5f;
      const float cy = pos.y + tab_h * 0.5f;
      if (icon) {
        DrawSprite(dl, atlas_, *icon, start_x + icon_sz * 0.5f, cy, icon_sz, kControlColor);
      }
      dl.AddText(font, font_sz, ImVec2(start_x + (icon ? icon_sz + igap : 0.0f), cy - tsz.y * 0.5f),
                 IM_COL32(242, 247, 255, 255), label);
    };
    draw_tab("##tab_video", "Video & Display", "icon_video", HubTab::kVideo);
    ImGui::SameLine();
    draw_tab("##tab_touch", "Touch Controls", "icon_cog", HubTab::kTouch);
    ImGui::SameLine();
    if (ImGui::Button("Hide", ImVec2(hide_w, tab_h))) {
      options_collapsed_ = true;
    }

    ImGui::Separator();

    ImGui::BeginChild("##wos-opt-scroll", ImVec2(0.0f, 0.0f), false,
                      ImGuiWindowFlags_AlwaysVerticalScrollbar);
    if (active_tab_ == HubTab::kVideo) {
      DrawVideoTab(io);
    } else {
      DrawTouchTab();
    }
    ImGui::EndChild();

    const ImVec2 wp = ImGui::GetWindowPos();
    const ImVec2 ws = ImGui::GetWindowSize();
    controls_.SetUiBlockerRect(wp.x / w, wp.y / h, (wp.x + ws.x) / w, (wp.y + ws.y) / h);
  }
  ImGui::End();
  PopNativeCardStyle();
}

void TouchOverlay::DrawVideoTab(const ImGuiIO& io) {
  const rex::ui::WindowSize win = ui_->GetWindowSize();
  const rex::gpu::FrameStats stats = QueryActiveFrameStats();
  const double fps = stats.fps > 0.1 ? stats.fps : static_cast<double>(io.Framerate);
  const double ft_ms = stats.frame_time_ms > 0.0 ? stats.frame_time_ms
                                                 : (fps > 0.1 ? 1000.0 / fps : 0.0);

  ImGui::Text("Panel: %ux%u  |  FPS: %.1f (%.1f ms)", win.width_px, win.height_px, fps, ft_ms);

  DrawSectionHeader("Display & Aspect");
  int aspect_idx = static_cast<int>(wos::hooks::ParseAspectMode(Video().aspect_mode.Get()));
  if (DrawSegmentedRow("aspect", std::array{"Ultrawide Hor+", "16:9 Classic", "Stretch Fill"},
                       aspect_idx)) {
    const wos::hooks::AspectMode next = static_cast<wos::hooks::AspectMode>(aspect_idx);
    (void)Video().aspect_mode.Set(std::string(wos::hooks::AspectModeName(next)));
  }

  bool fmv_fill = Video().fmv_fill.Get();
  if (ImGui::Checkbox("Expand 16:9 video cutscenes to fill screen", &fmv_fill)) {
    (void)Video().fmv_fill.Set(fmv_fill);
  }

  DrawSectionHeader("Internal Resolution (Restart App)");
  int scale_idx = 0;
  {
    const std::string sx_text = ReadSettingText("gpu.resolution_scale_x", "1");
    if (sx_text == "2") {
      scale_idx = 1;
    } else if (sx_text == "3") {
      scale_idx = 2;
    }
  }
  if (DrawSegmentedRow("res_scale", std::array{"1x (720p)", "2x (1440p)", "3x (2160p)"},
                       scale_idx)) {
    const char* vals[] = {"1", "2", "3"};
    (void)WriteSettingText("gpu.resolution_scale_x", vals[scale_idx]);
    (void)WriteSettingText("gpu.resolution_scale_y", vals[scale_idx]);
    restart_needed_ = true;
  }

  DrawSectionHeader("Anti-Aliasing & Texture Filtering");
  bool msaa = ReadSettingText("gpu.xenos.native_2x_msaa", "true") == "true";
  if (ImGui::Checkbox("Native 2x MSAA", &msaa)) {
    (void)WriteSettingText("gpu.xenos.native_2x_msaa", msaa ? "true" : "false");
  }

  ImGui::TextUnformatted("Post-Process Anti-Aliasing (Restart App)");
  int fxaa_idx = 0;
  {
    const std::string fx = ReadSettingText("gpu.xenos.swap_post_effect", "none");
    if (fx == "fxaa") {
      fxaa_idx = 1;
    } else if (fx == "fxaa_extreme") {
      fxaa_idx = 2;
    }
  }
  if (DrawSegmentedRow("post_fx", std::array{"Off", "FXAA", "FXAA+"}, fxaa_idx)) {
    const char* vals[] = {"none", "fxaa", "fxaa_extreme"};
    (void)WriteSettingText("gpu.xenos.swap_post_effect", vals[fxaa_idx]);
    restart_needed_ = true;
  }

  ImGui::TextUnformatted("Anisotropic Filtering");
  int aniso_idx = 0;
  {
    const std::string an = ReadSettingText("gpu.anisotropic_override", "3");
    if (an == "0") {
      aniso_idx = 1;
    } else if (an == "2") {
      aniso_idx = 2;
    } else if (an == "3") {
      aniso_idx = 3;
    } else if (an == "4") {
      aniso_idx = 4;
    } else if (an == "5") {
      aniso_idx = 5;
    }
  }
  if (DrawSegmentedRow("aniso", std::array{"Auto", "Off", "2x", "4x", "8x", "16x"}, aniso_idx)) {
    const char* vals[] = {"-1", "0", "2", "3", "4", "5"};
    (void)WriteSettingText("gpu.anisotropic_override", vals[aniso_idx]);
  }

  DrawSectionHeader("Frame Pacing & Color");
  bool vsync = ReadSettingText("gpu.vsync", "true") == "true";
  if (ImGui::Checkbox("VSync", &vsync)) {
    (void)WriteSettingText("gpu.vsync", vsync ? "true" : "false");
  }

  ImGui::TextUnformatted("FPS Limit");
  int fps_idx = 0;
  {
    const std::string fl = ReadSettingText("gpu.frame_limit", "0");
    char* end = nullptr;
    const double parsed = std::strtod(fl.c_str(), &end);
    if (end != fl.c_str()) {
      switch (static_cast<int>(std::lround(parsed))) {
        case 30:
          fps_idx = 1;
          break;
        case 45:
          fps_idx = 2;
          break;
        case 60:
          fps_idx = 3;
          break;
        case 90:
          fps_idx = 4;
          break;
        case 120:
          fps_idx = 5;
          break;
        default:
          break;
      }
    }
  }
  if (DrawSegmentedRow("fps_cap", std::array{"Max", "30", "45", "60", "90", "120"}, fps_idx)) {
    const char* vals[] = {"0", "30", "45", "60", "90", "120"};
    (void)WriteSettingText("gpu.frame_limit", vals[fps_idx]);
  }

  if (const auto guest_gamma = wos::hooks::ReadGuestGamma()) {
    float g = *guest_gamma;
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::SliderFloat("##guest_gamma", &g, 0.0f, 1.0f, "In-Game Gamma: %.2f")) {
      (void)wos::hooks::WriteGuestGamma(g);
    }
  }

  bool unorm16 = ReadSettingText("gpu.xenos.gamma_render_target_as_unorm16", "true") == "true";
  if (ImGui::Checkbox("16-bit Gamma Render Target", &unorm16)) {
    (void)WriteSettingText("gpu.xenos.gamma_render_target_as_unorm16", unorm16 ? "true" : "false");
  }

  bool dither = ReadSettingText("gpu.xenos.present_dither", "false") == "true";
  if (ImGui::Checkbox("Swapchain Dithering", &dither)) {
    (void)WriteSettingText("gpu.xenos.present_dither", dither ? "true" : "false");
  }

  if (restart_needed_) {
    ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.28f, 1.0f),
                       "Save config and relaunch to apply resolution / FXAA changes.");
  }

  ImGui::Spacing();
  const float btn_h = std::max(30.0f, ImGui::GetFrameHeight() * 1.15f);
  if (ImGui::Button("Save Video Settings", ImVec2(-1.0f, btn_h))) {
    SaveAllSettingsToConfig();
  }
}

void TouchOverlay::DrawTouchTab() {
  TouchSettings& settings = Settings();
  DrawSectionHeader("Visibility & Feel");

  bool enabled = settings.enabled.Get();
  if (ImGui::Checkbox("Enable On-Screen Touch Controls", &enabled)) {
    (void)settings.enabled.Set(enabled);
  }
  bool auto_hide = settings.auto_hide.Get();
  if (ImGui::Checkbox("Auto-Hide During Menus & Cutscenes", &auto_hide)) {
    (void)settings.auto_hide.Set(auto_hide);
  }
  bool labels = settings.labels.Get();
  if (ImGui::Checkbox("Show Spider-Man Action Icons", &labels)) {
    (void)settings.labels.Set(labels);
  }

  float opacity = static_cast<float>(settings.opacity.Get());
  ImGui::SetNextItemWidth(-1.0f);
  if (ImGui::SliderFloat("##opacity", &opacity, 0.15f, 1.0f, "Button Opacity: %.0f%%")) {
    (void)settings.opacity.Set(opacity);
  }

  float scale = static_cast<float>(settings.scale.Get());
  ImGui::SetNextItemWidth(-1.0f);
  if (ImGui::SliderFloat("##scale", &scale, 0.55f, 2.0f, "Global Control Size: %.2fx")) {
    (void)settings.scale.Set(scale);
  }

  float deadzone = static_cast<float>(settings.deadzone.Get());
  ImGui::SetNextItemWidth(-1.0f);
  if (ImGui::SliderFloat("##deadzone", &deadzone, 0.05f, 0.40f, "Stick Deadzone: %.2f")) {
    (void)settings.deadzone.Set(deadzone);
  }

  float cam_sens = static_cast<float>(settings.camera_sensitivity.Get());
  ImGui::SetNextItemWidth(-1.0f);
  if (ImGui::SliderFloat("##cam_sens", &cam_sens, 0.40f, 2.50f, "Camera Sensitivity: %.2fx")) {
    (void)settings.camera_sensitivity.Set(cam_sens);
  }

  DrawSectionHeader("Button Layout");
  const Layout layout = controls_.GetLayout();
  if (selected_.empty() || layout.Find(selected_) == nullptr) {
    selected_ = layout.controls.empty() ? std::string{} : layout.controls.front().id;
  }
  if (ImGui::BeginCombo("Selected Button", selected_.c_str())) {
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
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::SliderFloat("##btn_radius", &radius, 0.02f, 0.30f, "Button Radius: %.3f")) {
      controls_.ScaleControl(selected_, radius);
    }
    bool visible = c->visible;
    if (ImGui::Checkbox("Show Selected Button", &visible)) {
      Layout edited = controls_.GetLayout();
      if (Control* target = edited.Find(selected_)) {
        target->visible = visible;
      }
      controls_.SetLayout(edited);
    }
  }

  ImGui::Spacing();
  const float btn_h = std::max(30.0f, ImGui::GetFrameHeight() * 1.15f);
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.46f, 0.88f, 1.0f));
  if (ImGui::Button("Drag & Reposition Controls On Screen", ImVec2(-1.0f, btn_h))) {
    (void)settings.enabled.Set(true);
    (void)settings.edit_mode.Set(true);
  }
  ImGui::PopStyleColor();

  const float half_w = std::max(60.0f, (ImGui::GetContentRegionAvail().x -
                                        ImGui::GetStyle().ItemSpacing.x) * 0.5f);
  if (ImGui::Button("Reset Default", ImVec2(half_w, btn_h))) {
    (void)settings.layout.Set(std::string{});
    applied_layout_.clear();
    Layout reset = DefaultLayout();
    reset.opacity = static_cast<float>(settings.opacity.Get());
    reset.scale = static_cast<float>(settings.scale.Get());
    reset.labels = settings.labels.Get();
    controls_.SetLayout(reset);
  }
  ImGui::SameLine();
  if (ImGui::Button("Save Config", ImVec2(half_w, btn_h))) {
    Layout current = controls_.GetLayout();
    current.opacity = static_cast<float>(settings.opacity.Get());
    current.scale = static_cast<float>(settings.scale.Get());
    current.labels = settings.labels.Get();
    if (auto stored = settings.layout.Set(LayoutToJson(current)); !stored) {
      REXLOG_WARN("touch: could not store layout: {}", stored.error().message);
    }
    SaveAllSettingsToConfig();
  }
}

void TouchOverlay::DrawEditorBar(ImGuiIO& io) {
  const float w = io.DisplaySize.x;
  const float h = io.DisplaySize.y;
  PushNativeCardStyle(io);
  const float bar_w = std::clamp(w * 0.72f, 340.0f, 700.0f);
  ImGui::SetNextWindowPos(ImVec2((w - bar_w) * 0.5f, std::max(8.0f, h * 0.02f)),
                          ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(bar_w, 0.0f), ImGuiCond_Always);
  if (ImGui::Begin("##touch-editor-bar", nullptr, kPanelWindow | ImGuiWindowFlags_AlwaysAutoResize)) {
    const Layout layout = controls_.GetLayout();
    const Control* sel = layout.Find(selected_);
    ImGui::Text("Drag buttons to move  |  Selected: %s",
                sel ? (sel->label.empty() ? sel->id.c_str() : sel->label.c_str()) : "<tap one>");
    if (sel) {
      float radius = sel->radius;
      ImGui::SetNextItemWidth(bar_w * 0.42f);
      if (ImGui::SliderFloat("##ed_rad", &radius, 0.02f, 0.30f, "Size %.3f")) {
        controls_.ScaleControl(sel->id, radius);
      }
      ImGui::SameLine();
      bool vis = sel->visible;
      if (ImGui::Checkbox("Visible", &vis)) {
        Layout edited = controls_.GetLayout();
        if (Control* target = edited.Find(sel->id)) {
          target->visible = vis;
        }
        controls_.SetLayout(edited);
      }
    }
    const float btn_h = std::max(28.0f, ImGui::GetFrameHeight() * 1.1f);
    if (ImGui::Button("Reset", ImVec2(bar_w * 0.24f, btn_h))) {
      (void)Settings().layout.Set(std::string{});
      applied_layout_.clear();
      controls_.SetLayout(DefaultLayout());
    }
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.46f, 0.88f, 1.0f));
    if (ImGui::Button("Save & Done", ImVec2(-1.0f, btn_h))) {
      Layout current = controls_.GetLayout();
      current.opacity = static_cast<float>(Settings().opacity.Get());
      current.scale = static_cast<float>(Settings().scale.Get());
      current.labels = Settings().labels.Get();
      (void)Settings().layout.Set(LayoutToJson(current));
      SaveAllSettingsToConfig();
      (void)Settings().edit_mode.Set(false);
    }
    ImGui::PopStyleColor();
    const ImVec2 wp = ImGui::GetWindowPos();
    const ImVec2 ws = ImGui::GetWindowSize();
    controls_.SetUiBlockerRect(wp.x / w, wp.y / h, (wp.x + ws.x) / w, (wp.y + ws.y) / h);
  }
  ImGui::End();
  PopNativeCardStyle();
}

void TouchOverlay::DrawEditor(ImGuiIO& io, const DrawList& list) {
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
        dl.AddCircle(ImVec2(item.x, item.y), item.radius + 4.0f, IM_COL32(120, 200, 255, 255), 0,
                     3.0f);
      }
      ImGui::PopStyleColor(3);
    }
  }
  ImGui::End();
  ImGui::PopStyleVar();
}

}  // namespace wos::touch
