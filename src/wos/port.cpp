#include "wos/port.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <string>
#include <string_view>

#include <imgui.h>

#include <rex/logging/log_category.h>
#include <rex/setting.h>
#include <rex/string/text.h>

#include "hooks/hooks.h"
#include "touch/controls.h"
#include "touch/listener.h"
#include "touch/module.h"
#include "touch/overlay.h"
#include "touch/settings.h"
#include "wos/video_settings.h"

namespace wos {

namespace {

const rex::CLIAction kActions[] = {
    {kActionHostRoot, "Folder for the app's files (Android: the internal storage folder)"},
    {kActionHostGame, "Folder with the game files (Android: the shared storage folder)"},
};

void LoadCrispOverlayFont(rex::ui::IUISystem& ui) {
  if (ui.IsHeadless()) {
    return;
  }
  const rex::ui::WindowSize win = ui.GetWindowSize();
  ImGuiIO& io = ui.GetImGuiIO();
  float density = 1.0f;
  if (win.width_px > 0 && io.DisplaySize.x > 0.0f) {
    density = static_cast<float>(win.width_px) / io.DisplaySize.x;
  }
  // imgui_host leaves DisplayFramebufferScale at 1.0 while scaling DisplaySize onto the physical
  // swapchain, so oversampling by the window-to-logical ratio keeps glyphs crisp on QHD+ panels.
  const int oversample = std::clamp(static_cast<int>(std::lround(density)), 2, 4);

  static constexpr std::array<const char*, 7> kFontCandidates = {
#if defined(__ANDROID__)
      "/system/fonts/RobotoStatic-Regular.ttf",
      "/system/fonts/Roboto-Regular.ttf",
      "/system/fonts/DroidSans.ttf",
      "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
      nullptr,
      nullptr,
      nullptr,
#elif defined(_WIN32)
      "C:\\Windows\\Fonts\\segoeui.ttf",
      "C:\\Windows\\Fonts\\arial.ttf",
      nullptr,
      nullptr,
      nullptr,
      nullptr,
      nullptr,
#else
      "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
      "/usr/share/fonts/TTF/DejaVuSans.ttf",
      "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
      "/system/fonts/RobotoStatic-Regular.ttf",
      "/system/fonts/Roboto-Regular.ttf",
      nullptr,
      nullptr,
#endif
  };

  ImFontAtlas& fonts = ui.GetFonts();
  for (const char* path : kFontCandidates) {
    if (!path) {
      continue;
    }
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
      continue;
    }
    ImFontConfig cfg;
    cfg.OversampleH = oversample;
    cfg.OversampleV = oversample;
    cfg.PixelSnapH = false;
    static const ImWchar kLatinRanges[] = {0x0020, 0x00FF, 0};
    if (ImFont* loaded = fonts.AddFontFromFileTTF(path, 15.5f, &cfg, kLatinRanges)) {
      io.FontDefault = loaded;
      REXLOG_INFO("wos: loaded vector UI font '{}' (oversample {}x, density {:.2f}x)", path,
                  oversample, density);
      return;
    }
  }
}

}  // namespace

Port::Port() = default;

Port::~Port() = default;

void Port::SetTitleDefault(rex::SettingsRegistry& settings, std::string_view name,
                           std::string_view text, bool log_failure) {
  if (auto set = settings.SetText(rex::SettingLayer::kTitle, name, text); !set && log_failure) {
    REXLOG_WARN("wos: could not default {}: {}", name, set.error().message);
  }
}

void Port::SetAppRoot(rex::SettingsRegistry& settings, const std::filesystem::path& root) {
  // The SDK's default log folder is <app.root>/logs; the host's folder names it LOGS, so a player
  // with a file manager finds the game's log next to the launcher's.
  SetTitleDefault(settings, "app.root", rex::string::PathToUTF8(root), true);
  SetTitleDefault(settings, "app.log_root", rex::string::PathToUTF8(root / "LOGS"), true);
}

rex::Result<void> Port::Configure(rex::SettingsRegistry& settings) {
  if (auto registered = settings.Register(touch::Settings()); !registered) {
    return registered;
  }
  if (auto registered = settings.Register(Video()); !registered) {
    return registered;
  }

  // The touch pad first in hid.drivers, then the SDK's SDL3 driver for USB and Bluetooth pads.
  // The input system serves a driver a connected code module registers before it looks for a
  // plugin of the same name, so "touch" never reaches a plugin lookup.
#if defined(__ANDROID__)
  SetTitleDefault(settings, "hid.drivers", "touch,sdl3", true);
#elif defined(_WIN32)
  SetTitleDefault(settings, "hid.drivers", WOS_TOUCH_DEFAULT_ENABLED ? "touch,xinput,sdl3" : "xinput,sdl3", true);
  SetTitleDefault(settings, "hid.mnk_mode", "true", false);
  SetTitleDefault(settings, "hid.mnk_mouse", "true", false);
#else
  SetTitleDefault(settings, "hid.drivers", WOS_TOUCH_DEFAULT_ENABLED ? "touch,sdl3" : "sdl3", true);
  SetTitleDefault(settings, "hid.mnk_mode", "true", false);
  SetTitleDefault(settings, "hid.mnk_mouse", "true", false);
#endif
  // Every pad, the touch pad included, feeds user 0: the game has one player.
  SetTitleDefault(settings, "hid.shared_pads", "true", false);

  // Web of Shadows Xenos GPU & backend compatibility defaults.
  SetTitleDefault(settings, "gpu.xenos.allow_invalid_fetch_constants", "true", false);
  SetTitleDefault(settings, "gpu.xenos.readback_resolve", "none", false);
  SetTitleDefault(settings, "gpu.xenos.readback_memexport", "false", false);
  SetTitleDefault(settings, "gpu.xenos.clear_memory_page_state", "false", false);
  SetTitleDefault(settings, "gpu.xenos.occlusion_query_enable", "true", false);
  SetTitleDefault(settings, "gpu.xenos.execute_unclipped_draw_vs_on_cpu", "false", false);
  SetTitleDefault(settings, "gpu.xenos.execute_unclipped_draw_vs_on_cpu_with_scissor", "false", false);
  SetTitleDefault(settings, "gpu.xenos.primitive_processor_cache_min_indices", "4096", false);
  SetTitleDefault(settings, "gpu.xenos.native_2x_msaa", "false", false);
  SetTitleDefault(settings, "gpu.xenos.async_shader_compilation", "true", false);
  SetTitleDefault(settings, "gpu.xenos.store_shaders", "true", false);
  SetTitleDefault(settings, "gpu.xenos.texture_cache_memory_limit_soft_lifetime", "15", false);
#if defined(__ANDROID__)
  SetTitleDefault(settings, "gpu.xenos.texture_cache_memory_limit_soft", "512", false);
  SetTitleDefault(settings, "gpu.xenos.texture_cache_memory_limit_hard", "1024", false);
  SetTitleDefault(settings, "gpu.xenos.texture_cache_memory_limit_render_to_texture", "48", false);
  // Mobile tile GPUs (Arm Mali / Adreno without FSI): force FBO render targets and avoid CPU
  // readbacks; never skip incomplete-shader frames permanently or loading/3D screens turn black.
  SetTitleDefault(settings, "gpu.vulkan.render_target_path", "fbo", false);
  SetTitleDefault(settings, "gpu.vulkan.readback_resolve", "false", false);
  SetTitleDefault(settings, "gpu.vulkan.readback_memexport", "false", false);
  SetTitleDefault(settings, "gpu.vulkan.submit_on_primary_buffer_end", "true", false);
  SetTitleDefault(settings, "gpu.vulkan.async_skip_incomplete_frames", "false", false);
#else
  SetTitleDefault(settings, "gpu.xenos.texture_cache_memory_limit_soft", "768", false);
  SetTitleDefault(settings, "gpu.xenos.texture_cache_memory_limit_hard", "1280", false);
  SetTitleDefault(settings, "gpu.xenos.texture_cache_memory_limit_render_to_texture", "64", false);
#endif
#if defined(_WIN32)
  SetTitleDefault(settings, "gpu.d3d12.render_target_path", "rov", false);
  SetTitleDefault(settings, "gpu.d3d12.readback_resolve", "false", false);
  SetTitleDefault(settings, "gpu.d3d12.readback_memexport", "false", false);
  SetTitleDefault(settings, "gpu.d3d12.use_fuzzy_alpha_epsilon", "true", false);
  SetTitleDefault(settings, "gpu.d3d12.submit_on_primary_buffer_end", "true", false);
  SetTitleDefault(settings, "gpu.d3d12.allow_tearing", "true", false);
#endif

  // Paths reach the settings as UTF-8 text, whatever the native encoding is.
  if (!paths_.app_root.empty()) {
    SetAppRoot(settings, paths_.app_root);
  }
  if (paths_.game_root) {
    SetTitleDefault(settings, "title.game_root", rex::string::PathToUTF8(*paths_.game_root), true);
  } else if (auto game = DesktopGameFolder()) {
    SetTitleDefault(settings, "title.game_root", rex::string::PathToUTF8(*game), false);
  }

  // The launcher's arguments (--wos-host-root, --wos-host-game) arrive after this, in Action.
  REXLOG_INFO("wos: title defaults set (game root '{}', app root '{}' before the command line)",
              paths_.game_root ? rex::string::PathToUTF8(*paths_.game_root) : std::string{"<sdk default>"},
              paths_.app_root.empty() ? std::string{"<sdk default>"} : rex::string::PathToUTF8(paths_.app_root));
  return rex::Ok();
}

std::span<const rex::CLIAction> Port::Actions() const { return kActions; }

rex::Result<void> Port::Action(const rex::CLIActionHit& hit) {
  if (hit.action.name == kActionHostRoot) {
    paths_.app_root = hit.option.value ? std::filesystem::path(*hit.option.value) : std::filesystem::path{};
  } else if (hit.action.name == kActionHostGame) {
    paths_.game_root = hit.option.value ? std::optional<std::filesystem::path>(std::filesystem::path(*hit.option.value))
                                       : std::nullopt;
  } else {
    return rex::Err<void>(rex::ErrorCategory::kConfig,
                          std::string{"unknown action --"} + std::string(hit.action.name));
  }
  // Written after the title layer of OnConfigure, still below the config file, the environment and
  // the command line: the layers are ranks, not the order of the writes.
  rex::SettingsRegistry& settings = REX_SETTINGS();
  if (!paths_.app_root.empty()) {
    SetAppRoot(settings, paths_.app_root);
  }
  if (paths_.game_root) {
    SetTitleDefault(settings, "title.game_root", rex::string::PathToUTF8(*paths_.game_root), true);
  }
  REXLOG_INFO("wos: host folders from the command line: app root '{}', game root '{}'",
              paths_.app_root.empty() ? std::string{"<none>"} : rex::string::PathToUTF8(paths_.app_root),
              paths_.game_root ? rex::string::PathToUTF8(*paths_.game_root) : std::string{"<none>"});
  return rex::Ok();
}

void Port::RegisterModules(std::vector<rex::IModule*>& modules) {
  touch_module_ = touch::MakeTouchInputModule();
  modules.push_back(touch_module_.get());
}

rex::Result<void> Port::Init(rex::ui::IUISystem& ui, rex::gpu::IGraphicsSystem* graphics) {
  SetActiveGraphicsSystem(graphics);
  LoadCrispOverlayFont(ui);
  const rex::ui::OverlayConfig overlays[] = {
      {touch::kOverlayName, rex::KeyChord{}, &touch::TouchOverlay::Create},
  };
  if (auto added = ui.AddOverlays(overlays); !added) {
    return added;
  }
  touch_listener_ = std::make_unique<touch::TouchListener>();
  listener_guard_ = std::make_unique<rex::ScopeGuard>(ui.AddEventListener(*touch_listener_));
  // Keep the overlay registered & active even if touch controls are toggled off so Options-menu
  // integration and dynamic aspect/video sync keep working for physical-controller players too.
  ui.ShowOverlay(touch::kOverlayName, true);

  // The video mode is the size the title renders at (1280x720 on Android); the window is the
  // phone's panel in its current orientation and is known only once the window is up. The overlay
  // reads it from the UI system on every frame and logs it the first time it has it.
  const rex::VideoMode mode = ui.GetVideoMode();
  const rex::ui::WindowSize window = ui.GetWindowSize();
  REXLOG_INFO("wos: video mode {}x{}, window {}x{}, touch controls {}", mode.width, mode.height,
              window.width_px, window.height_px, touch::Settings().enabled.Get() ? "on" : "off");
  return rex::Ok();
}

rex::Result<void> Port::TitleLaunch(rex::kernel::TitleRuntime& title) {
  hooks::Install(title);
  title_loaded_ = true;
  return rex::Ok();
}

void Port::Shutdown() {
  SetActiveGraphicsSystem(nullptr);
  if (title_loaded_) {
    hooks::Remove();
    title_loaded_ = false;
  }
  listener_guard_.reset();
  touch_listener_.reset();
  touch_module_.reset();
}

}  // namespace wos
