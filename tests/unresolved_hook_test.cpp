// Unit tests for runtime safety helpers:
// 1. Clean-room scalar PowerPC fallback interpreter (instructions, branches, memory load/store,
//    rotates, condition register logic, nested calls, unmapped memory safety).
// 2. MIUI/HyperOS loose-gamepad bridge state mapping and release behavior.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <unordered_map>

#include "hooks/game_state_model.h"
#include "hooks/ppc_interpreter.h"
#include "wos/loose_gamepad.h"

namespace {

int g_failures = 0;

void Check(bool condition, const char* what) {
  if (!condition) {
    ++g_failures;
    std::fprintf(stderr, "FAIL: %s\n", what);
  }
}

class MapMemory final : public wos::hooks::ppc_interp::GuestMemoryInterface {
 public:
  void PutInsn(uint32_t addr, uint32_t insn) { (void)WriteU32(addr, insn); }

  std::optional<uint8_t> ReadU8(uint32_t addr) const override {
    auto it = bytes.find(addr);
    if (it == bytes.end()) return std::nullopt;
    return it->second;
  }

  std::optional<uint16_t> ReadU16(uint32_t addr) const override {
    auto b0 = ReadU8(addr);
    auto b1 = ReadU8(addr + 1);
    if (!b0 || !b1) return std::nullopt;
    return static_cast<uint16_t>((static_cast<uint16_t>(*b0) << 8) | *b1);
  }

  std::optional<uint32_t> ReadU32(uint32_t addr) const override {
    auto h0 = ReadU16(addr);
    auto h1 = ReadU16(addr + 2);
    if (!h0 || !h1) return std::nullopt;
    return (static_cast<uint32_t>(*h0) << 16) | *h1;
  }

  std::optional<uint64_t> ReadU64(uint32_t addr) const override {
    auto w0 = ReadU32(addr);
    auto w1 = ReadU32(addr + 4);
    if (!w0 || !w1) return std::nullopt;
    return (static_cast<uint64_t>(*w0) << 32) | *w1;
  }

  bool WriteU8(uint32_t addr, uint8_t value) const override {
    bytes[addr] = value;
    return true;
  }

  bool WriteU16(uint32_t addr, uint16_t value) const override {
    return WriteU8(addr, static_cast<uint8_t>((value >> 8) & 0xFFu)) &&
           WriteU8(addr + 1, static_cast<uint8_t>(value & 0xFFu));
  }

  bool WriteU32(uint32_t addr, uint32_t value) const override {
    return WriteU16(addr, static_cast<uint16_t>((value >> 16) & 0xFFFFu)) &&
           WriteU16(addr + 2, static_cast<uint16_t>(value & 0xFFFFu));
  }

  bool WriteU64(uint32_t addr, uint64_t value) const override {
    return WriteU32(addr, static_cast<uint32_t>((value >> 32) & 0xFFFFFFFFu)) &&
           WriteU32(addr + 4, static_cast<uint32_t>(value & 0xFFFFFFFFu));
  }

  bool CallCompiled(uint32_t target, wos::hooks::ppc_interp::GuestState& state) const override {
    if (compiled_helper && target == compiled_addr) {
      compiled_helper(state);
      return true;
    }
    return false;
  }

  mutable std::unordered_map<uint32_t, uint8_t> bytes;
  uint32_t compiled_addr = 0;
  void (*compiled_helper)(wos::hooks::ppc_interp::GuestState&) = nullptr;
};

// Big-endian PowerPC encoders for tests.
constexpr uint32_t PpcAddi(uint32_t rd, uint32_t ra, int16_t simm) {
  return (14u << 26) | (rd << 21) | (ra << 16) | static_cast<uint16_t>(simm);
}
constexpr uint32_t PpcAddis(uint32_t rd, uint32_t ra, int16_t simm) {
  return (15u << 26) | (rd << 21) | (ra << 16) | static_cast<uint16_t>(simm);
}
constexpr uint32_t PpcOri(uint32_t ra, uint32_t rs, uint16_t uimm) {
  return (24u << 26) | (rs << 21) | (ra << 16) | uimm;
}
constexpr uint32_t PpcAdd(uint32_t rd, uint32_t ra, uint32_t rb, bool rc = false) {
  return (31u << 26) | (rd << 21) | (ra << 16) | (rb << 11) | (266u << 1) | (rc ? 1u : 0u);
}
constexpr uint32_t PpcStw(uint32_t rs, uint32_t ra, int16_t disp) {
  return (36u << 26) | (rs << 21) | (ra << 16) | static_cast<uint16_t>(disp);
}
constexpr uint32_t PpcLwz(uint32_t rd, uint32_t ra, int16_t disp) {
  return (32u << 26) | (rd << 21) | (ra << 16) | static_cast<uint16_t>(disp);
}
constexpr uint32_t PpcCmpi(uint32_t crf, bool is64, uint32_t ra, int16_t simm) {
  return (11u << 26) | (crf << 23) | ((is64 ? 1u : 0u) << 21) | (ra << 16) |
         static_cast<uint16_t>(simm);
}
constexpr uint32_t PpcBc(uint32_t bo, uint32_t bi, int16_t rel_bytes) {
  return (16u << 26) | (bo << 21) | (bi << 16) | (static_cast<uint16_t>(rel_bytes) & 0xFFFCu);
}
constexpr uint32_t PpcB(int32_t rel_bytes, bool lk = false) {
  return (18u << 26) | (static_cast<uint32_t>(rel_bytes) & 0x03FFFFFCu) | (lk ? 1u : 0u);
}
constexpr uint32_t PpcRlwinm(uint32_t ra, uint32_t rs, uint32_t sh, uint32_t mb, uint32_t me,
                             bool rc = false) {
  return (21u << 26) | (rs << 21) | (ra << 16) | (sh << 11) | (mb << 6) | (me << 1) |
         (rc ? 1u : 0u);
}
constexpr uint32_t PpcMtspr(uint32_t spr, uint32_t rs) {
  return (31u << 26) | (rs << 21) | ((spr & 31u) << 16) | (((spr >> 5) & 31u) << 11) |
         (467u << 1);
}
constexpr uint32_t PpcBctrl() { return (19u << 26) | (20u << 21) | (528u << 1) | 1u; }
constexpr uint32_t PpcBlr() { return 0x4E800020u; }

void TestInterpreterSumLoop() {
  // Sums r3 down to 1 in r4, stores to [r1+16], loads back into r3, returns.
  MapMemory mem;
  constexpr uint32_t kEntry = 0x82010000u;
  mem.PutInsn(kEntry + 0x00, PpcAddi(4, 0, 0));       // li r4, 0
  mem.PutInsn(kEntry + 0x04, PpcCmpi(0, false, 3, 0));// cmpwi cr0, r3, 0
  mem.PutInsn(kEntry + 0x08, PpcBc(4, 1, 16));        // ble cr0, +16 (to 0x18)
  mem.PutInsn(kEntry + 0x0C, PpcAdd(4, 4, 3));        // add r4, r4, r3
  mem.PutInsn(kEntry + 0x10, PpcAddi(3, 3, -1));      // addi r3, r3, -1
  mem.PutInsn(kEntry + 0x14, PpcB(-16));              // b -16 (to 0x04)
  mem.PutInsn(kEntry + 0x18, PpcStw(4, 1, 16));       // stw r4, 16(r1)
  mem.PutInsn(kEntry + 0x1C, PpcLwz(3, 1, 16));       // lwz r3, 16(r1)
  mem.PutInsn(kEntry + 0x20, PpcBlr());               // blr

  wos::hooks::ppc_interp::GuestState s{};
  s.gpr[1] = 0x70001000u;
  s.gpr[3] = 5;
  s.lr = 0x82999999u;

  const auto res = wos::hooks::ppc_interp::InterpretFunction(s, mem, kEntry);
  Check(res.status == wos::hooks::ppc_interp::InterpretStatus::kReturned,
        "sum loop returned cleanly");
  Check(s.gpr[3] == 15, "sum(1..5) == 15");
  Check(s.lr == 0x82999999u, "caller LR preserved");
  Check(mem.ReadU32(0x70001010u) == 15u, "stored big-endian result in guest stack");
}

void TestInterpreterRotateMaskAndSubroutine() {
  MapMemory mem;
  constexpr uint32_t kLeaf = 0x82020000u;
  constexpr uint32_t kCompiled = 0x82030000u;
  mem.compiled_addr = kCompiled;
  mem.compiled_helper = [](wos::hooks::ppc_interp::GuestState& st) { st.gpr[3] += 100; };

  mem.PutInsn(kLeaf + 0x00, PpcAddis(3, 0, 0x1234));
  mem.PutInsn(kLeaf + 0x04, PpcOri(3, 3, 0x5678));
  mem.PutInsn(kLeaf + 0x08, PpcRlwinm(3, 3, 8, 24, 31));   // extrwi r3, r3, 8, 0 -> 0x12
  mem.PutInsn(kLeaf + 0x0C, PpcRlwinm(4, 3, 0, 28, 3));    // wrap mask 0xF000000F -> 0x2
  mem.PutInsn(kLeaf + 0x10, PpcAddis(12, 0, static_cast<int16_t>(0x8203u)));
  mem.PutInsn(kLeaf + 0x14, PpcMtspr(9, 12));              // mtctr r12
  mem.PutInsn(kLeaf + 0x18, PpcBctrl());                   // bctrl -> CallCompiled -> +100
  mem.PutInsn(kLeaf + 0x1C, PpcBlr());

  wos::hooks::ppc_interp::GuestState s{};
  const auto res = wos::hooks::ppc_interp::InterpretFunction(s, mem, kLeaf);
  Check(res.status == wos::hooks::ppc_interp::InterpretStatus::kReturned,
        "rotate + bctrl leaf returned");
  Check(s.gpr[3] == 0x12u + 100u, "rlwinm extracted high byte 0x12 and bctrl added 100");
  Check(s.gpr[4] == 0x2u, "rlwinm wrap-around mask mb>me kept nibbles 0x2");
}

void TestInterpreterUnmappedSafety() {
  MapMemory mem;
  wos::hooks::ppc_interp::GuestState s{};
  const auto res = wos::hooks::ppc_interp::InterpretFunction(s, mem, 0x82DEAD00u);
  Check(res.status == wos::hooks::ppc_interp::InterpretStatus::kUnmappedFetch,
        "unmapped fetch reports clean fault instead of crashing");
}

void TestLooseGamepadBridge() {
  wos::hid_bridge::LooseGamepadState pad;
  Check(!pad.IsActive(), "loose pad starts inactive");
  pad.OnKey(wos::hid_bridge::kKeyButtonA, true);
  pad.OnKey(wos::hid_bridge::kKeyButtonL1, true);
  pad.OnKey(wos::hid_bridge::kKeyButtonL2, true);
  pad.OnAxes(1.0f, -1.0f, -0.5f, 0.5f, 0.0f, 0.5f, -1.0f, 1.0f);
  Check(pad.IsActive(), "loose pad becomes active on input");

  const auto r = pad.Read();
  Check((r.buttons & 0x1000u) != 0, "A button mapped to kPadA");
  Check((r.buttons & 0x0100u) != 0, "L1 mapped to kPadLeftShoulder");
  Check((r.buttons & 0x0004u) != 0, "hat left mapped to kPadDPadLeft");
  Check((r.buttons & 0x0002u) != 0, "hat down mapped to kPadDPadDown");
  Check(r.left_trigger == 255, "digital L2 trigger sets left_trigger=255");
  Check(r.right_trigger >= 127 && r.right_trigger <= 128, "analog RT=0.5 maps near 128");
  Check(r.thumb_lx == 32767 && r.thumb_ly == 32767, "Android -Y up inverts to Xbox +Y up");
  Check(r.thumb_rx < -16000 && r.thumb_ry < -16000, "right stick inverted on Y");

  pad.ReleaseAll();
  const auto cleared = pad.Read();
  Check(cleared.buttons == 0 && cleared.left_trigger == 0 && cleared.thumb_lx == 0,
        "ReleaseAll zeroes loose pad");
}

void TestGameStateClassificationAndMenuResolution() {
  using namespace wos::hooks;

  Check(IsPlausibleGuestPtr(0x40123400u), "title heap address is plausible");
  Check(IsPlausibleGuestPtr(0x82DBBF34u), "XEX global address is plausible");
  Check(!IsPlausibleGuestPtr(0x0u) && !IsPlausibleGuestPtr(0x82000001u), "null/unaligned rejected");

  GuestSnapshot s{};
  Check(ClassifyGuestState(s) == GameUiMode::kUnknown, "unready memory is kUnknown");

  s.memory_ready = true;
  s.frontend_ptr = 0x40100000u;
  s.frontend_state = 0;
  Check(ClassifyGuestState(s) == GameUiMode::kGameplay, "initialized UIFrontEnd state 0 is gameplay");

  s.cutscene_mgr_ptr = 0x40200000u;
  s.cutscene_mgr_playing = 1;
  Check(ClassifyGuestState(s) == GameUiMode::kCutscene, "in-engine cutscene active -> kCutscene");
  s.pause_widget_visible = true;
  Check(ClassifyGuestState(s) == GameUiMode::kMenu, "pausing a cutscene -> kMenu");
  s.pause_widget_visible = false;
  s.cutscene_mgr_playing = 0;

  s.movie_player_ptr = 0x40300000u;
  s.movie_state = 1;
  Check(ClassifyGuestState(s) == GameUiMode::kCutscene, "Bink movie -> kCutscene");
  s.dialog_visible = true;
  Check(ClassifyGuestState(s) == GameUiMode::kMenu, "dialog over movie -> kMenu");
  s.dialog_visible = false;
  s.movie_state = 0;

  s.start_screen_visible = true;
  Check(ClassifyGuestState(s) == GameUiMode::kStartScreen, "start screen -> kStartScreen");
  s.start_screen_visible = false;

  s.main_menu_visible = true;
  s.main_menu_subpage = 0;
  s.main_menu_item_count = 5;
  s.main_menu_scroll_top = 0;
  s.main_menu_selected = 0;
  Check(ClassifyGuestState(s) == GameUiMode::kMenu, "main menu -> kMenu");
  const MenuTapAction new_game_tap = ResolveMenuTapAction(s, 0.30f, 0.585f);
  Check(new_game_tap.dpad_steps == 0 && new_game_tap.send_confirm,
        "tapping NEW GAME confirms row 0 without stepping away");
  s.main_menu_selected = 1;
  const MenuTapAction tap = ResolveMenuTapAction(s, 0.30f, 0.695f);
  Check(tap.dpad_steps == 3 && tap.send_confirm,
        "tapping CREDITS row steps down 3 slots from row 1 and confirms");
  const MenuTapAction miss_tap = ResolveMenuTapAction(s, 0.30f, 0.85f);
  Check(miss_tap.dpad_steps == 0 && !miss_tap.send_confirm,
        "tapping outside main menu rows does not misfire confirm");
  s.main_menu_visible = false;

  // Loading / ShowCurtain fade states without any menu widget open -> kLoading.
  s.frontend_state = 5;
  Check(ClassifyGuestState(s) == GameUiMode::kLoading,
        "frontend_state >= 4 with no menu widget classifies as kLoading");
  s.frontend_state = 0;

  // PauseRoot tab classification (Missions=0, Skills=1, Options=2).
  s.pause_visible_byte = 1;
  s.pause_active_tab = 2;
  s.pause_widget_visible = true;
  s.in_options_menu = true;
  Check(ClassifyGuestState(s) == GameUiMode::kMenu && s.in_options_menu,
        "PauseRoot tab 2 indicates Options menu open");
  s.pause_visible_byte = 0;
  s.pause_widget_visible = false;
  s.in_options_menu = false;

  // Fullscreen aspect & FMV planning (2712x1220 QHD+ panel).
  const auto uw_play = ComputePresentAspectPlan(AspectMode::kUltrawide, false, false, 2712, 1220);
  Check(uw_play.letterbox && uw_play.present_aspect == "2712:1220" &&
            std::fabs(uw_play.guest_aspect - (2712.0f / 1220.0f)) < 1e-4f,
        "ultrawide gameplay uses native Hor+ panel aspect without side bars or stretching");

  const auto uw_fmv_default = ComputePresentAspectPlan(AspectMode::kUltrawide, true, false, 2712, 1220);
  Check(uw_fmv_default.letterbox && uw_fmv_default.present_aspect == "16:9" &&
            std::fabs(uw_fmv_default.guest_aspect - (16.0f / 9.0f)) < 1e-4f,
        "16:9 FMV videos stay unstretched by default in ultrawide mode");

  const auto uw_fmv_fill = ComputePresentAspectPlan(AspectMode::kUltrawide, true, true, 2712, 1220);
  Check(!uw_fmv_fill.letterbox && uw_fmv_fill.present_aspect.empty(),
        "FMV fill toggle lets pre-rendered movies expand edge-to-edge");

  const auto classic = ComputePresentAspectPlan(AspectMode::k16x9Classic, false, false, 2712, 1220);
  Check(classic.letterbox && classic.present_aspect == "16:9", "16:9 classic preserves 16:9");

  const auto portrait = ComputePresentAspectPlan(AspectMode::kUltrawide, false, false, 1220, 2712);
  Check(portrait.letterbox && portrait.present_aspect == "16:9",
        "pre-rotation portrait size falls back cleanly to 16:9");
}

}  // namespace

int main() {
  TestInterpreterSumLoop();
  TestInterpreterRotateMaskAndSubroutine();
  TestInterpreterUnmappedSafety();
  TestLooseGamepadBridge();
  TestGameStateClassificationAndMenuResolution();
  if (g_failures != 0) {
    std::fprintf(stderr, "%d check(s) failed\n", g_failures);
    return 1;
  }
  std::puts("unresolved_hook_test: all checks passed");
  return 0;
}
