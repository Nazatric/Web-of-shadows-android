// Display and runtime video helpers for Web of Shadows: wos.aspect_mode / wos.fmv_fill settings
// and optional frame-stat readout from the active graphics system.

#pragma once

#include <rex/gpu/graphics_system.h>
#include <rex/setting.h>

namespace wos {

class VideoSettings final : public rex::SettingOwner {
 public:
  VideoSettings();

  REX_SETTING(std::string, aspect_mode, "ultrawide",
              "Fullscreen aspect mode: ultrawide (Hor+), 16:9 (classic), or stretch",
              rex::Allowed("ultrawide", "16:9", "stretch"));
  REX_SETTING(bool, fmv_fill, false,
              "Expand 16:9 pre-rendered FMVs to fill ultrawide displays instead of keeping "
              "unstretched 16:9");
};

VideoSettings& Video();

/** Registers the active graphics system for live FPS / frame-time telemetry in Options. */
void SetActiveGraphicsSystem(rex::gpu::IGraphicsSystem* graphics) noexcept;
rex::gpu::FrameStats QueryActiveFrameStats() noexcept;

}  // namespace wos
