#include "hooks/game_state.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <rex/kernel/guest_memory.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/types.h>

namespace wos::hooks {

namespace {

std::mutex g_state_mutex;
GuestSnapshot g_snapshot{};
std::atomic<GameUiMode> g_mode{GameUiMode::kUnknown};
std::atomic<bool> g_in_options{false};
std::mutex g_aspect_mutex;
bool g_aspect_protected = false;
float g_last_aspect = 16.0f / 9.0f;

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

std::optional<uint32_t> ResolveOptionsStructPtr(const rex::kernel::GuestMemory& mem) noexcept {
  const auto mgr = TryLoadU32(mem, guest_addrs::kProfileGlobalsAddr);
  if (!mgr || !IsPlausibleGuestPtr(*mgr)) {
    return std::nullopt;
  }
  const auto wrapper = TryLoadU32(mem, *mgr + guest_addrs::kProfileOptionsWrapperOffset);
  if (!wrapper || !IsPlausibleGuestPtr(*wrapper)) {
    return std::nullopt;
  }
  const auto opts = TryLoadU32(mem, *wrapper + guest_addrs::kOptionsWrapperStructOffset);
  if (!opts || !IsPlausibleGuestPtr(*opts)) {
    return std::nullopt;
  }
  return *opts;
}

// Bytes this process has read/written through syscalls (from /proc/self/io) and the CPU ticks it
// has burned (utime+stime from /proc/self/stat). A loading screen that keeps reading is working;
// one whose counts do not move is waiting on something else. CPU ticks separate the two kinds of
// wait: climbing ticks mean a guest thread is spinning on a condition, flat ticks mean it is
// blocked (fence, thread, or a callback that is never run). Returns zeros where /proc is absent.
struct ProcIo {
  uint64_t read_chars = 0;
  uint64_t write_chars = 0;
  uint64_t cpu_ticks = 0;
};

ProcIo SampleProcIo() noexcept {
  ProcIo io;
  std::ifstream file("/proc/self/io");
  if (!file) {
    return io;
  }
  std::string key;
  uint64_t value = 0;
  while (file >> key >> value) {
    if (key == "rchar:") {
      io.read_chars = value;
    } else if (key == "wchar:") {
      io.write_chars = value;
    }
  }
  // /proc/self/stat: the comm field is in parentheses and may contain spaces, so parse after the
  // last ')'. utime and stime are the 12th and 13th space-separated fields after it.
  std::ifstream stat_file("/proc/self/stat");
  std::string line;
  if (stat_file && std::getline(stat_file, line)) {
    const std::size_t close = line.rfind(')');
    if (close != std::string::npos) {
      std::istringstream fields(line.substr(close + 1));
      std::string field;
      for (int index = 0; index < 13 && fields >> field; ++index) {
        if (index == 11 || index == 12) {
          io.cpu_ticks += std::strtoull(field.c_str(), nullptr, 10);
        }
      }
    }
  }
  return io;
}

// CPU ticks per host thread, busiest first, as "tid:name:ticks". The loading gate waits on a guest
// job, and a job that never completes is almost always a worker thread that spins or sleeps
// forever. Naming the busy threads separates "the loader thread is running but its work returns
// nothing" from "the loader thread is blocked and a different thread is spinning". Empty where
// /proc is absent.
std::string SampleThreadCpu() noexcept {
  struct Entry {
    int tid = 0;
    std::string name;
    uint64_t ticks = 0;
  };
  static std::unordered_map<int, uint64_t> last_ticks;
  std::vector<Entry> busy;
  std::error_code ec;
  const std::filesystem::path task_dir("/proc/self/task");
  for (auto it = std::filesystem::directory_iterator(task_dir, ec);
       !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
    const std::string dir_name = it->path().filename().string();
    const int tid = std::atoi(dir_name.c_str());
    if (tid <= 0) {
      continue;
    }
    std::ifstream stat_file(it->path() / "stat");
    std::string line;
    if (!stat_file || !std::getline(stat_file, line)) {
      continue;
    }
    const std::size_t open = line.find('(');
    const std::size_t close = line.rfind(')');
    if (open == std::string::npos || close == std::string::npos || close < open) {
      continue;
    }
    uint64_t ticks = 0;
    std::istringstream fields(line.substr(close + 1));
    std::string field;
    for (int index = 0; index < 13 && fields >> field; ++index) {
      if (index == 11 || index == 12) {
        ticks += std::strtoull(field.c_str(), nullptr, 10);
      }
    }
    const auto prev = last_ticks.find(tid);
    const uint64_t delta = prev == last_ticks.end() ? 0 : ticks - prev->second;
    last_ticks[tid] = ticks;
    if (delta == 0) {
      continue;
    }
    Entry entry;
    entry.tid = tid;
    entry.name = line.substr(open + 1, close - open - 1);
    entry.ticks = delta;
    busy.push_back(std::move(entry));
  }
  std::sort(busy.begin(), busy.end(),
            [](const Entry& a, const Entry& b) { return a.ticks > b.ticks; });
  std::string out;
  for (std::size_t index = 0; index < busy.size() && index < 4; ++index) {
    if (!out.empty()) {
      out += ' ';
    }
    out += std::to_string(busy[index].tid);
    out += ':';
    out += busy[index].name;
    out += ':';
    out += std::to_string(busy[index].ticks);
  }
  return out;
}

// The title's slot accessor 0x82675680 takes a slot index (0..15) and returns a pointer to the
// slot. The load gate at state 4 polls slot 9 (the district pack) and waits for
// `slot[+0x0C] -> [+0] -> [+0x18] == 4`. The accessor is a leaf built from `lis`/`addi` plus an
// indexed load, so recovering its base lets the log print every slot's job state without a
// disassembler. Returns an empty string when the code does not look like that shape.
std::string DescribeLoadSlots(const rex::kernel::GuestMemory& mem) noexcept {
  constexpr uint32_t kSlotAccessor = 0x82675680u;
  uint32_t base = 0;
  bool have_base = false;
  std::string words;
  for (int index = 0; index < 6; ++index) {
    const auto word = TryLoadU32(mem, kSlotAccessor + static_cast<uint32_t>(index) * 4u);
    if (!word) {
      break;
    }
    if (!words.empty()) {
      words += ' ';
    }
    char hex[16];
    std::snprintf(hex, sizeof(hex), "%08X", *word);
    words += hex;
    const uint32_t insn = *word;
    const uint32_t op = insn >> 26;
    const uint32_t rd = (insn >> 21) & 31u;
    const uint32_t ra = (insn >> 16) & 31u;
    const auto imm = static_cast<int32_t>(static_cast<int16_t>(insn & 0xFFFFu));
    if (op == 15 && !have_base) {
      base = static_cast<uint32_t>(imm) << 16;
      have_base = true;
    } else if (op == 14 && have_base && ra == rd) {
      base = static_cast<uint32_t>(static_cast<int32_t>(base) + imm);
      break;
    } else if (op != 14) {
      break;
    }
  }
  if (!have_base) {
    return "wos: load slots: accessor words " + words;
  }
  char head[64];
  std::snprintf(head, sizeof(head), "wos: load slots base=0x%08X words=", base);
  std::string out = std::string(head) + words + " jobs=";
  for (uint32_t index = 0; index < 16; ++index) {
    if (index != 0) {
      out += ' ';
    }
    out += std::to_string(index);
    out += ':';
    const auto slot = TryLoadU32(mem, base + index * 4u);
    const auto object = slot ? TryLoadU32(mem, *slot + 12u) : std::nullopt;
    const auto job = object ? TryLoadU32(mem, *object) : std::nullopt;
    const auto state = job ? TryLoadU32(mem, *job + 24u) : std::nullopt;
    if (slot && object && job && state && *state <= 8u) {
      out += std::to_string(*state);
    } else {
      out += '-';
    }
  }
  return out;
}

}  // namespace

GuestSnapshot SampleGuestSnapshot(const rex::kernel::GuestMemory& mem) noexcept {
  GuestSnapshot s;
  s.memory_ready = true;

  if (const auto widescreen = TryLoadU8(
          mem, guest_addrs::kVideoGlobalsAddr + guest_addrs::kVideoGlobalsWidescreenOffset)) {
    s.is_widescreen = (*widescreen != 0);
  }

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

  if (const auto wr = TryLoadU8(mem, guest_addrs::kWorldReadyByteAddr)) {
    s.world_ready_byte = *wr;
  }
  if (const auto fa = TryLoadU8(mem, guest_addrs::kFrontEndLoadFlagA)) {
    s.fe_load_flag_a = *fa;
  }
  if (const auto fb = TryLoadU8(mem, guest_addrs::kFrontEndLoadFlagB)) {
    s.fe_load_flag_b = *fb;
  }
  if (const auto game_ptr = TryLoadU32(mem, guest_addrs::kGameSingletonPtr)) {
    s.game_ptr = *game_ptr;
    if (IsPlausibleGuestPtr(*game_ptr)) {
      if (const auto lst = TryLoadU32(mem, *game_ptr + guest_addrs::kGameLoadStateOffset)) {
        s.game_load_state = *lst;
      }
      if (const auto sst = TryLoadU32(mem, *game_ptr + guest_addrs::kGameSubStateOffset)) {
        s.game_sub_state = *sst;
      }
      if (const auto mst = TryLoadU32(mem, *game_ptr + guest_addrs::kGameMissionStateOffset)) {
        s.game_mission_state = *mst;
      }
    }
  }
  if (const auto head = TryLoadU32(mem, guest_addrs::kDistrictJobListHead + 4u)) {
    if (IsPlausibleGuestPtr(*head)) {
      uint32_t cur = 0;
      if (const auto first = TryLoadU32(mem, *head)) {
        cur = *first;
      }
      for (int i = 0; i < 64 && IsPlausibleGuestPtr(cur) && cur != *head; ++i) {
        if (const auto busy = TryLoadU32(mem, cur + 16u); busy && *busy == 1u) {
          ++s.world_busy_nodes;
        }
        const auto next_node = TryLoadU32(mem, cur);
        if (!next_node || *next_node == cur) {
          break;
        }
        cur = *next_node;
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
  if (const auto fe_mask = TryLoadU32(mem, fe_ptr + guest_addrs::kFrontEndLoadMaskOffset)) {
    s.fe_load_mask = *fe_mask;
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

  // PauseRoot (+0x128): require both the Show/Hide flag (+0x30 != 0) and a valid active tab
  // index (+0x34 in [0, tab_count)) backed by a non-null tab pointer.
  if (const auto pause_root = TryLoadU32(mem, fe_ptr + guest_addrs::kFrontEndPauseRootOffset)) {
    if (IsPlausibleGuestPtr(*pause_root)) {
      if (const auto vis = TryLoadU8(mem, *pause_root + guest_addrs::kPauseRootVisibleOffset)) {
        s.pause_visible_byte = *vis;
      }
      if (const auto tab = TryLoadI32(mem, *pause_root + guest_addrs::kPauseRootActiveTabOffset)) {
        s.pause_active_tab = *tab;
      }
      const auto tabs_begin = TryLoadU32(mem, *pause_root + guest_addrs::kPauseRootTabsBeginOffset);
      const auto tabs_end = TryLoadU32(mem, *pause_root + guest_addrs::kPauseRootTabsEndOffset);
      int32_t tab_count = 0;
      if (tabs_begin && tabs_end && IsPlausibleGuestPtr(*tabs_begin) &&
          *tabs_end >= *tabs_begin) {
        const uint32_t span_bytes = *tabs_end - *tabs_begin;
        tab_count = static_cast<int32_t>(std::min<uint32_t>(span_bytes / 4u, 8u));
      }
      if (s.pause_visible_byte != 0 && s.pause_active_tab >= 0 &&
          s.pause_active_tab < tab_count) {
        const auto active_tab_ptr =
            TryLoadU32(mem, *tabs_begin + static_cast<uint32_t>(s.pause_active_tab) * 4u);
        if (active_tab_ptr && IsPlausibleGuestPtr(*active_tab_ptr)) {
          s.pause_widget_visible = true;
          s.in_options_menu = (s.pause_active_tab == guest_addrs::kPauseOptionsTabIndex);
        }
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
      if (const auto sel = TryLoadI32(mem, *main_menu + guest_addrs::kMainMenuSelectedOffset)) {
        s.main_menu_selected = *sel;
      }
      s.main_menu_scroll_top = 0;
      s.main_menu_item_count = (s.main_menu_subpage == 0) ? 5 : 0;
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
  const bool prev_opt = g_in_options.exchange(next.in_options_menu, std::memory_order_acq_rel);

  GuestSnapshot prev_snapshot{};
  {
    std::lock_guard lock(g_state_mutex);
    prev_snapshot = g_snapshot;
    g_snapshot = next;
  }

  if (next_mode != prev_mode || next.in_options_menu != prev_opt) {
    REXLOG_INFO(
        "wos: ui mode {} -> {} (fe=0x{:08X} state={} start={} legal={} menu={} pause={} "
        "tab={} opt={} map={} dialog={} movie={}/0x{:X} cs={}/{})",
        GameUiModeName(prev_mode), GameUiModeName(next_mode), next.frontend_ptr, next.frontend_state,
        next.start_screen_visible ? 1 : 0, next.legal_screen_visible ? 1 : 0,
        next.main_menu_visible ? 1 : 0, next.pause_widget_visible ? 1 : 0, next.pause_active_tab,
        next.in_options_menu ? 1 : 0, next.map_or_upgrade_visible ? 1 : 0,
        next.dialog_visible ? 1 : 0, next.movie_state, next.bink_stream_handle,
        next.cutscene_active_byte, next.cutscene_mgr_playing);
  }
  const bool load_gate_changed =
      next.game_ptr != prev_snapshot.game_ptr ||
      next.game_load_state != prev_snapshot.game_load_state ||
      next.game_sub_state != prev_snapshot.game_sub_state ||
      next.game_mission_state != prev_snapshot.game_mission_state ||
      next.world_ready_byte != prev_snapshot.world_ready_byte ||
      next.world_busy_nodes != prev_snapshot.world_busy_nodes ||
      next.fe_load_flag_a != prev_snapshot.fe_load_flag_a ||
      next.fe_load_flag_b != prev_snapshot.fe_load_flag_b ||
      next.fe_load_mask != prev_snapshot.fe_load_mask;
  if ((next_mode == GameUiMode::kLoading || prev_mode == GameUiMode::kLoading) &&
      (next_mode != prev_mode || load_gate_changed)) {
    REXLOG_INFO(
        "wos: load gate state={} sub={} mission={} world_ready={} busy_nodes={} fe_flags={}/{} "
        "mask=0x{:X} game=0x{:08X}",
        next.game_load_state, next.game_sub_state, next.game_mission_state, next.world_ready_byte,
        next.world_busy_nodes, next.fe_load_flag_a, next.fe_load_flag_b, next.fe_load_mask,
        next.game_ptr);
  }

  // While the title sits on a loading screen, report once a second even when no guest field
  // changes: the process I/O counters tell apart "still streaming level data" (rchar climbing)
  // from "waiting on something that never completes" (rchar flat). Without this the log stops at
  // the first loading frame and the next run cannot tell the two apart.
  if (next_mode == GameUiMode::kLoading) {
    using clock = std::chrono::steady_clock;
    static clock::time_point loading_since{};
    static clock::time_point last_report{};
    static bool logged_slots = false;
    const clock::time_point now = clock::now();
    if (prev_mode != GameUiMode::kLoading) {
      loading_since = now;
      last_report = clock::time_point{};
      logged_slots = false;
    }
    if (now - last_report >= std::chrono::seconds(1)) {
      const auto held_ms =
          std::chrono::duration_cast<std::chrono::milliseconds>(now - loading_since).count();
      const ProcIo io = SampleProcIo();
      static ProcIo last_io{};
      static bool have_last_io = false;
      const uint64_t read_delta = have_last_io ? io.read_chars - last_io.read_chars : 0;
      const uint64_t write_delta = have_last_io ? io.write_chars - last_io.write_chars : 0;
      const uint64_t cpu_delta = have_last_io ? io.cpu_ticks - last_io.cpu_ticks : 0;
      last_io = io;
      have_last_io = true;
      last_report = now;
      const std::string threads = SampleThreadCpu();
      REXLOG_INFO(
          "wos: loading {} ms: state={} sub={} mission={} world_ready={} busy_nodes={} "
          "fe_flags={}/{} mask=0x{:X} io_read+={} io_write+={} cpu+={} threads={}",
          held_ms, next.game_load_state, next.game_sub_state, next.game_mission_state,
          next.world_ready_byte, next.world_busy_nodes, next.fe_load_flag_a, next.fe_load_flag_b,
          next.fe_load_mask, read_delta, write_delta, cpu_delta, threads);
      // Print the slot table once per loading screen: the gate's decision is a single job state
      // and this names it, so the next run does not need another round of reverse engineering.
      if (!logged_slots) {
        logged_slots = true;
        if (rex::kernel::GuestMemory* mem = REX_GUEST_MEMORY()) {
          const std::string slots = DescribeLoadSlots(*mem);
          if (!slots.empty()) {
            REXLOG_INFO("{}", slots);
          }
        }
      }
    }
  }
}

void ResetProcessGameState() noexcept {
  g_mode.store(GameUiMode::kUnknown, std::memory_order_release);
  g_in_options.store(false, std::memory_order_release);
  {
    std::lock_guard lock(g_state_mutex);
    g_snapshot = {};
  }
  {
    std::lock_guard lock(g_aspect_mutex);
    g_aspect_protected = false;
    g_last_aspect = 16.0f / 9.0f;
  }
}

GameUiMode CurrentGameUiMode() noexcept {
  return g_mode.load(std::memory_order_acquire);
}

bool IsInOptionsMenu() noexcept {
  return g_in_options.load(std::memory_order_acquire);
}

GuestSnapshot CurrentGuestSnapshot() noexcept {
  std::lock_guard lock(g_state_mutex);
  return g_snapshot;
}

void SyncGuestAspectRatio(float aspect) noexcept {
  if (!(aspect > 0.5f && aspect < 5.0f)) {
    return;
  }
  rex::kernel::GuestMemory* mem = REX_GUEST_MEMORY();
  if (!mem) {
    return;
  }
  std::lock_guard lock(g_aspect_mutex);
  if (std::fabs(aspect - g_last_aspect) < 1e-4f && g_aspect_protected) {
    return;
  }
  if (!g_aspect_protected) {
    if (!mem->Protect(guest_addrs::kAspectRatio16x9Addr, 4, rex::kernel::GuestProtect::kReadWrite)) {
      return;
    }
    g_aspect_protected = true;
  }
  if (mem->Store<rex::be_f32>(guest_addrs::kAspectRatio16x9Addr, rex::be_f32(aspect))) {
    if (std::fabs(aspect - g_last_aspect) >= 1e-3f) {
      REXLOG_INFO("wos: synced guest 3D aspect ratio -> {:.4f}", aspect);
    }
    g_last_aspect = aspect;
  }
}

std::optional<float> ReadGuestGamma() noexcept {
  rex::kernel::GuestMemory* mem = REX_GUEST_MEMORY();
  if (!mem) {
    return std::nullopt;
  }
  const auto opts = ResolveOptionsStructPtr(*mem);
  if (!opts) {
    return std::nullopt;
  }
  auto gamma = mem->Load<rex::be_f32>(*opts + guest_addrs::kOptionsGammaOffset);
  if (!gamma) {
    return std::nullopt;
  }
  return static_cast<float>(*gamma);
}

bool WriteGuestGamma(float gamma) noexcept {
  rex::kernel::GuestMemory* mem = REX_GUEST_MEMORY();
  if (!mem) {
    return false;
  }
  const auto opts = ResolveOptionsStructPtr(*mem);
  if (!opts) {
    return false;
  }
  const float clamped = std::clamp(gamma, 0.0f, 1.0f);
  return static_cast<bool>(
      mem->Store<rex::be_f32>(*opts + guest_addrs::kOptionsGammaOffset, rex::be_f32(clamped)));
}

}  // namespace wos::hooks
