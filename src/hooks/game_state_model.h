#pragma once

#include <cstdint>

namespace rex::kernel {
class GuestMemory;
}

namespace wos::hooks {

/** Coarse game UI phase derived from Xbox 360 guest memory. */
enum class GameUiMode : uint8_t {
  kUnknown = 0,     // Title memory not mapped or UIFrontEnd not initialized yet.
  kCutscene = 1,    // Bink FMV movie (.bik) or in-engine real-time cutscene playing.
  kStartScreen = 2, // Legal splash or Title "PRESS START" screen.
  kMenu = 3,        // Main Menu, Pause Menu, Map/Upgrades/Scrapbook, or Modal Dialog.
  kGameplay = 4,    // Active NYC free-roam / combat / web-swinging.
};

/**
 * Verified guest addresses in default.xex (PE base 0x82000000, retail XEX2), observed by static
 * disassembly of the decrypted image.
 */
namespace guest_addrs {

inline constexpr uint32_t kGuestMin = 0x00010000u;
inline constexpr uint32_t kGuestMax = 0xFFFFFFFCu;

inline constexpr uint32_t kBinkStream = 0x82DBBDB4u;         // Active Bink audio/stream handle
inline constexpr uint32_t kIGOSystemFrontEnd = 0x82DBBF34u;  // *(g_IGOSystem + 0x2C) -> UIFrontEnd*
inline constexpr uint32_t kMoviePlayerPtr = 0x82DBE214u;     // MoviePlayer*, +0x04 == 1 while playing
inline constexpr uint32_t kCutsceneDebugOff = 0x82E06B5Fu;   // u8, non-zero disables cutscene check
inline constexpr uint32_t kCutsceneMgrPtr = 0x82F4E3E8u;     // CutsceneMgr*, +0x0C is playing flag
inline constexpr uint32_t kCutsceneActiveByte = 0x82F4E3F0u; // u8 set on cutscene_start / cleared on stop

inline constexpr uint32_t kWidgetFlagsOffset = 0x14u;        // IGO3DDialogWidget visibility bit 0
inline constexpr uint32_t kMovieStateOffset = 0x04u;
inline constexpr uint32_t kCutsceneMgrPlayingOffset = 0x0Cu;

inline constexpr uint32_t kFrontEndDialogOffset = 0x0E8u;
inline constexpr uint32_t kFrontEndPauseRootOffset = 0x128u;
inline constexpr uint32_t kFrontEndMapMgrOffset = 0x12Cu;
inline constexpr uint32_t kFrontEndStartScreenOffset = 0x17Cu;
inline constexpr uint32_t kFrontEndLegalScreenOffset = 0x180u;
inline constexpr uint32_t kFrontEndMainMenuOffset = 0x184u;
inline constexpr uint32_t kFrontEndActiveOffset = 0x1E4u;
inline constexpr uint32_t kFrontEndStateOffset = 0x27Cu;

inline constexpr uint32_t kMapMgrFlagAOffset = 0x0Du;
inline constexpr uint32_t kMapMgrFlagBOffset = 0x8F90u;

inline constexpr uint32_t kPauseRootInnerPtrOffset = 0x10u;
inline constexpr uint32_t kPauseInnerWidgetOffset = 0x04u;

inline constexpr uint32_t kMainMenuButtonsOffset = 0x150u;   // 6 pointers on page 0
inline constexpr uint32_t kMainMenuSubpageOffset = 0x184u;
inline constexpr uint32_t kMainMenuScrollOffset = 0x188u;
inline constexpr uint32_t kMainMenuSelectedOffset = 0x18Cu;

}  // namespace guest_addrs

struct GuestSnapshot {
  bool memory_ready = false;

  uint32_t movie_player_ptr = 0;
  uint32_t movie_state = 0;
  uint32_t bink_stream_handle = 0;

  uint8_t cutscene_active_byte = 0;
  uint8_t cutscene_debug_off = 0;
  uint32_t cutscene_mgr_ptr = 0;
  uint8_t cutscene_mgr_playing = 0;

  uint32_t frontend_ptr = 0;
  uint32_t frontend_state = 0;
  uint8_t frontend_active = 0;
  bool start_screen_visible = false;
  bool legal_screen_visible = false;
  bool main_menu_visible = false;
  bool dialog_visible = false;
  bool pause_widget_visible = false;
  bool map_or_upgrade_visible = false;

  int32_t main_menu_subpage = -1;
  int32_t main_menu_scroll_top = 0;
  int32_t main_menu_selected = 0;
  int32_t main_menu_item_count = 0;
};

struct MenuTapAction {
  int dpad_steps = 0;       // Positive = D-pad Down, negative = D-pad Up
  bool send_confirm = false;
};

constexpr bool IsPlausibleGuestPtr(uint32_t addr) noexcept {
  return addr >= guest_addrs::kGuestMin && addr <= guest_addrs::kGuestMax && (addr & 3u) == 0u;
}

GameUiMode ClassifyGuestState(const GuestSnapshot& s) noexcept;
const char* GameUiModeName(GameUiMode mode) noexcept;

/**
 * Translates a normalized finger tap (nx, ny in [0, 1]) in kMenu mode into synthetic D-pad steps
 * and a confirm click when a known menu list is open.
 */
MenuTapAction ResolveMenuTapAction(const GuestSnapshot& s, float nx, float ny) noexcept;

}  // namespace wos::hooks
