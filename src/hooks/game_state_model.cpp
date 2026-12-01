#include "hooks/game_state_model.h"

#include <algorithm>

namespace wos::hooks {

GameUiMode ClassifyGuestState(const GuestSnapshot& s) noexcept {
  if (!s.memory_ready) {
    return GameUiMode::kUnknown;
  }

  const bool movie_playing =
      (s.movie_player_ptr != 0 && s.movie_state == 1) || s.bink_stream_handle != 0;
  if (movie_playing) {
    // System/error dialogs (for example controller prompt) can overlay a movie.
    return s.dialog_visible ? GameUiMode::kMenu : GameUiMode::kCutscene;
  }

  // Menus & dialogs take precedence over background cinematics (for example pausing a cutscene).
  if (s.dialog_visible || s.main_menu_visible || s.pause_widget_visible ||
      s.map_or_upgrade_visible) {
    return GameUiMode::kMenu;
  }

  if (s.start_screen_visible || s.legal_screen_visible) {
    return GameUiMode::kStartScreen;
  }

  const bool cutscene_playing =
      s.cutscene_active_byte != 0 ||
      (s.cutscene_debug_off == 0 && s.cutscene_mgr_ptr != 0 && s.cutscene_mgr_playing != 0);
  if (cutscene_playing) {
    return GameUiMode::kCutscene;
  }

  if (s.frontend_ptr == 0) {
    return GameUiMode::kUnknown;
  }

  if (s.frontend_state != 0) {
    // State 1 corresponds to initial frontend startup (legal/start screen transition) before
    // the main menu opens.
    return s.frontend_state == 1 ? GameUiMode::kStartScreen : GameUiMode::kMenu;
  }

  return GameUiMode::kGameplay;
}

const char* GameUiModeName(GameUiMode mode) noexcept {
  switch (mode) {
    case GameUiMode::kUnknown:
      return "unknown";
    case GameUiMode::kCutscene:
      return "cutscene";
    case GameUiMode::kStartScreen:
      return "start_screen";
    case GameUiMode::kMenu:
      return "menu";
    case GameUiMode::kGameplay:
      return "gameplay";
  }
  return "unknown";
}

MenuTapAction ResolveMenuTapAction(const GuestSnapshot& s, float nx, float ny) noexcept {
  // UIMainMenu page 0/1 presents a vertical option list (up to 6 visible slots) along the left
  // to center band of the 16:9 screen.
  if (s.main_menu_visible && s.main_menu_subpage < 2 && s.main_menu_item_count > 1 &&
      s.main_menu_selected >= 0) {
    if (nx >= 0.06f && nx <= 0.76f && ny >= 0.34f && ny <= 0.90f) {
      constexpr float kTop = 0.40f;
      constexpr float kBottom = 0.84f;
      const float t = std::clamp((ny - kTop) / (kBottom - kTop), 0.0f, 0.999f);
      const int visible_slots = std::clamp(s.main_menu_item_count, 2, 6);
      const int slot =
          std::clamp(static_cast<int>(t * static_cast<float>(visible_slots)), 0, visible_slots - 1);
      const int target = std::max(0, s.main_menu_scroll_top) + slot;
      return MenuTapAction{
          .dpad_steps = target - s.main_menu_selected,
          .send_confirm = true,
      };
    }
    return MenuTapAction{};
  }

  // On modal dialogs / pause menus / upgrades / map where button coordinates are 3D-projected,
  // tapping in the interactive central area confirms the highlighted item while swipes move cursor.
  if (nx >= 0.16f && nx <= 0.84f && ny >= 0.18f && ny <= 0.84f) {
    return MenuTapAction{
        .dpad_steps = 0,
        .send_confirm = true,
    };
  }
  return MenuTapAction{};
}

}  // namespace wos::hooks
