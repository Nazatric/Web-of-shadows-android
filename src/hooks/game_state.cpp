#include "hooks/game_state.h"

#include <atomic>
#include <mutex>
#include <optional>

#include <rex/kernel/guest_memory.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/types.h>

namespace wos::hooks {

namespace {

std::mutex g_state_mutex;
GuestSnapshot g_snapshot{};
std::atomic<GameUiMode> g_mode{GameUiMode::kUnknown};

std::optional<uint32_t> TryLoadU32(const rex::kernel::GuestMemory& mem, uint32_t addr) noexcept {
  if (!IsPlausibleGuestPtr(addr)) {
    return std::nullopt;
  }
  auto res = mem.Load<rex::be_u32>(addr);
  if (!res) {
    return std::nullopt;
  }
  return static_cast<uint32_t>(*res);
}

std::optional<int32_t> TryLoadI32(const rex::kernel::GuestMemory& mem, uint32_t addr) noexcept {
  if (!IsPlausibleGuestPtr(addr)) {
    return std::nullopt;
  }
  auto res = mem.Load<rex::be_i32>(addr);
  if (!res) {
    return std::nullopt;
  }
  return static_cast<int32_t>(*res);
}

std::optional<uint8_t> TryLoadU8(const rex::kernel::GuestMemory& mem, uint32_t addr) noexcept {
  if (addr < guest_addrs::kGuestMin) {
    return std::nullopt;
  }
  auto res = mem.Load<rex::u8>(addr);
  if (!res) {
    return std::nullopt;
  }
  return *res;
}

bool IsWidgetVisible(const rex::kernel::GuestMemory& mem, uint32_t widget_ptr) noexcept {
  if (!IsPlausibleGuestPtr(widget_ptr)) {
    return false;
  }
  const auto flags = TryLoadU32(mem, widget_ptr + guest_addrs::kWidgetFlagsOffset);
  return flags.has_value() && (*flags & 1u) != 0u;
}

}  // namespace

GuestSnapshot SampleGuestSnapshot(const rex::kernel::GuestMemory& mem) noexcept {
  GuestSnapshot s;
  s.memory_ready = true;

  if (const auto movie_ptr = TryLoadU32(mem, guest_addrs::kMoviePlayerPtr)) {
    s.movie_player_ptr = *movie_ptr;
    if (IsPlausibleGuestPtr(*movie_ptr)) {
      if (const auto st = TryLoadU32(mem, *movie_ptr + guest_addrs::kMovieStateOffset)) {
        s.movie_state = *st;
      }
    }
  }
  if (const auto bink = TryLoadU32(mem, guest_addrs::kBinkStream)) {
    s.bink_stream_handle = *bink;
  }

  if (const auto cs_byte = TryLoadU8(mem, guest_addrs::kCutsceneActiveByte)) {
    s.cutscene_active_byte = *cs_byte;
  }
  if (const auto cs_off = TryLoadU8(mem, guest_addrs::kCutsceneDebugOff)) {
    s.cutscene_debug_off = *cs_off;
  }
  if (const auto cs_mgr = TryLoadU32(mem, guest_addrs::kCutsceneMgrPtr)) {
    s.cutscene_mgr_ptr = *cs_mgr;
    if (IsPlausibleGuestPtr(*cs_mgr)) {
      if (const auto playing = TryLoadU8(mem, *cs_mgr + guest_addrs::kCutsceneMgrPlayingOffset)) {
        s.cutscene_mgr_playing = *playing;
      }
    }
  }

  const auto fe = TryLoadU32(mem, guest_addrs::kIGOSystemFrontEnd);
  if (!fe || !IsPlausibleGuestPtr(*fe)) {
    return s;
  }
  const uint32_t fe_ptr = *fe;
  s.frontend_ptr = fe_ptr;

  if (const auto fe_state = TryLoadU32(mem, fe_ptr + guest_addrs::kFrontEndStateOffset)) {
    s.frontend_state = *fe_state;
  }
  if (const auto fe_active = TryLoadU8(mem, fe_ptr + guest_addrs::kFrontEndActiveOffset)) {
    s.frontend_active = *fe_active;
  }

  if (const auto dialog = TryLoadU32(mem, fe_ptr + guest_addrs::kFrontEndDialogOffset)) {
    s.dialog_visible = IsWidgetVisible(mem, *dialog);
  }
  if (const auto start_w = TryLoadU32(mem, fe_ptr + guest_addrs::kFrontEndStartScreenOffset)) {
    s.start_screen_visible = IsWidgetVisible(mem, *start_w);
  }
  if (const auto legal_w = TryLoadU32(mem, fe_ptr + guest_addrs::kFrontEndLegalScreenOffset)) {
    s.legal_screen_visible = IsWidgetVisible(mem, *legal_w);
  }

  if (const auto pause_root = TryLoadU32(mem, fe_ptr + guest_addrs::kFrontEndPauseRootOffset)) {
    if (const auto inner = TryLoadU32(mem, *pause_root + guest_addrs::kPauseRootInnerPtrOffset)) {
      if (const auto widget = TryLoadU32(mem, *inner + guest_addrs::kPauseInnerWidgetOffset)) {
        s.pause_widget_visible = IsWidgetVisible(mem, *widget);
      }
    }
  }

  if (const auto map_mgr = TryLoadU32(mem, fe_ptr + guest_addrs::kFrontEndMapMgrOffset)) {
    if (IsPlausibleGuestPtr(*map_mgr)) {
      const auto a = TryLoadU8(mem, *map_mgr + guest_addrs::kMapMgrFlagAOffset);
      const auto b = TryLoadU8(mem, *map_mgr + guest_addrs::kMapMgrFlagBOffset);
      s.map_or_upgrade_visible = (a && *a != 0) || (b && *b != 0);
    }
  }

  if (const auto main_menu = TryLoadU32(mem, fe_ptr + guest_addrs::kFrontEndMainMenuOffset)) {
    if (IsWidgetVisible(mem, *main_menu)) {
      s.main_menu_visible = true;
      if (const auto subpage = TryLoadI32(mem, *main_menu + guest_addrs::kMainMenuSubpageOffset)) {
        s.main_menu_subpage = *subpage;
      }
      if (const auto scroll = TryLoadI32(mem, *main_menu + guest_addrs::kMainMenuScrollOffset)) {
        s.main_menu_scroll_top = *scroll;
      }
      if (const auto sel = TryLoadI32(mem, *main_menu + guest_addrs::kMainMenuSelectedOffset)) {
        s.main_menu_selected = *sel;
      }
      int32_t count = 0;
      for (uint32_t i = 0; i < 6; ++i) {
        const auto btn = TryLoadU32(mem, *main_menu + guest_addrs::kMainMenuButtonsOffset + i * 4u);
        if (btn && IsPlausibleGuestPtr(*btn)) {
          ++count;
        }
      }
      s.main_menu_item_count = count;
    }
  }

  return s;
}

void RefreshProcessGameState() noexcept {
  rex::kernel::GuestMemory* mem = REX_GUEST_MEMORY();
  if (!mem) {
    ResetProcessGameState();
    return;
  }

  const GuestSnapshot next = SampleGuestSnapshot(*mem);
  const GameUiMode next_mode = ClassifyGuestState(next);
  const GameUiMode prev_mode = g_mode.exchange(next_mode, std::memory_order_acq_rel);

  {
    std::lock_guard lock(g_state_mutex);
    g_snapshot = next;
  }

  if (next_mode != prev_mode) {
    REXLOG_INFO(
        "wos: ui mode {} -> {} (fe=0x{:08X} state={} start={} legal={} menu={} pause={} map={} "
        "dialog={} movie={}/0x{:X} cs={}/{})",
        GameUiModeName(prev_mode), GameUiModeName(next_mode), next.frontend_ptr, next.frontend_state,
        next.start_screen_visible ? 1 : 0, next.legal_screen_visible ? 1 : 0,
        next.main_menu_visible ? 1 : 0, next.pause_widget_visible ? 1 : 0,
        next.map_or_upgrade_visible ? 1 : 0, next.dialog_visible ? 1 : 0, next.movie_state,
        next.bink_stream_handle, next.cutscene_active_byte, next.cutscene_mgr_playing);
  }
}

void ResetProcessGameState() noexcept {
  g_mode.store(GameUiMode::kUnknown, std::memory_order_release);
  std::lock_guard lock(g_state_mutex);
  g_snapshot = {};
}

GameUiMode CurrentGameUiMode() noexcept {
  return g_mode.load(std::memory_order_acquire);
}

GuestSnapshot CurrentGuestSnapshot() noexcept {
  std::lock_guard lock(g_state_mutex);
  return g_snapshot;
}

}  // namespace wos::hooks
