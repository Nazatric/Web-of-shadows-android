# Reverse engineering: how Web of Shadows drives its menus, and how the port's touch controls reach it

This is the record of what was taken apart and what was learned. It exists so the next person does
not have to rediscover it. Everything here is either **observed** (static disassembly of
`game/default.xex`, or a log line from a device run) or explicitly marked **inferred**.

Target: `default.xex`, the Xbox 360 title executable (14.5 MB, PowerPC big-endian, flat virtual
image base `0x82000000`). Tools: Craft Anything's built-in PPC disassembler, Ghidra 12.1.4 ARM64
(`$PREFIX/opt/ghidra/ghidra_12.1.4_PUBLIC`), and the port's own runtime logs in `LOGS/`.

---

## 1. The title's input path (observed)

The game does not read the touchscreen. It reads Xbox 360 pads through XAM, exactly as on the
console:

1. The title calls `XamInputGetState` (and `XamInputGetKeystroke`) once per frame per user index.
2. The emulator's HID input system answers from the drivers listed in `hid.drivers`.
3. On this port the list is `touch,sdl3`:
   - `sdl3` forwards real Bluetooth/USB pads and the loose gamepad bridge.
   - `touch` is a **virtual pad** (`TouchInputDriver`, device id `"TOUCH01"`) whose state is the
     touch model's `PadState`.
4. The title cannot tell the virtual pad from a real one, so menus, QTEs, camera and movement all
   work through the same code path. That is why "a third control system" did not require patching
   the executable: it required a correct pad.

Consequence: **anything that breaks the pad state breaks every menu and every prompt.** The port
must produce a clean, correctly timed `PadState` — not synthesise clicks.

Button bits used by the model (`src/touch/layout.h`, mirrors `rex::hid::PadButton`):

| Bit | Button | Bit | Button |
| --- | ------ | --- | ------ |
| `0x0001` | D-pad up | `0x0100` | Left shoulder (LB) |
| `0x0002` | D-pad down | `0x0200` | Right shoulder (RB) |
| `0x0004` | D-pad left | `0x1000` | A |
| `0x0008` | D-pad right | `0x2000` | B |
| `0x0010` | Start | `0x4000` | X |
| `0x0020` | Back | `0x8000` | Y |
| `0x0040` | Left stick click (L3) | `0x0080` | Right stick click (R3) |

Triggers are reported as analog buttons (left/right trigger axes go to 255 while the touch trigger
is held).

---

## 2. Guest state model (observed)

The overlay has to know which screen the title is on to draw the right prompts. Rather than hook
functions, the port **samples guest memory** on the CPU thread every frame
(`src/hooks/game_state.cpp`, `SampleGuestSnapshot`) and classifies it. All addresses live in
`src/hooks/game_state_model.h` and were confirmed against the disassembly.

### 2.1 Front end

`g_IGOSystemFrontEnd` (`0x82DBBF34`) is `*(g_IGOSystem + 0x2C)` and points at the live
`UIFrontEnd`. Offsets inside it:

| Offset | Meaning | Evidence |
| --- | --- | --- |
| `+0x0E8` | Modal dialog widget | `IGO3DDialogWidget`; `+0x14` is its visible bit |
| `+0x128` | `PauseRoot` | `Show` @ `0x82600810`, `Hide` @ `0x82600AE0` |
| `+0x12C` | Map / upgrades manager | `MapMgr + 0x0D`, `+0x8F90` are its flags |
| `+0x17C` | Start screen widget | visible flag |
| `+0x180` | Legal splash widget | visible flag |
| `+0x184` | `UIMainMenu` (vtable `0x82637B38`) | `+0x194` selected row (`0x8263AE84`), `+0x19C` active row (`0x8263C1E8`), `+0x1A8` subpage (`0x82637EF4`, `-1`/`0..5`) |
| `+0x1E4` | "front end is active" byte | — |
| `+0x27C` | Front-end state machine | `1` = initial startup, `>= 4` = curtain/level load |

`PauseRoot` internals (observed from `0x82600810` / `0x82600AE0`):

| Offset | Meaning |
| --- | --- |
| `+0x10`..`+0x14` | `std::vector<Tab*>`: `[Missions, Skills, Options]` |
| `+0x30` | visible byte (set by `Show`, cleared by `Hide`) |
| `+0x34` | active tab index (`-1` closed, `2` = Options) |

### 2.2 Loading barrier

The title's load machine lives on the game singleton `*(0x82F67430)`:

| Offset | Meaning | Evidence |
| --- | --- | --- |
| `+0x118` | mission state, `4` means "hide the loading screen" | read by four blocks around `LoadingScreen_Hide` |
| `+0x268` | load state, `0..6` | load machine |
| `+0x290` | act-pack substate | — |
| `+0x2D4` | front-end load mask | written by `0x825B8EB8` |

Plus two global gates and a world barrier:

| Address | Meaning |
| --- | --- |
| `0x82CD8BC1` | `world_ready` byte, checked by `0x8282A778` |
| `0x82DBBD55` | curtain / front-end load flag A |
| `0x82DBBD56` | `Curtain_Show` / `Curtain_Hide` flag B |
| `0x82F4EFE8` | district job list head (`+0x04` head, node `+0x10 == 1` means busy) |

### 2.3 Movies and cutscenes

| Address | Meaning |
| --- | --- |
| `0x82DBBDB4` | active Bink stream handle |
| `0x82DBE214` | `MoviePlayer*`; `+0x04` is the movie state (`1` = playing) |
| `0x82F4E3E8` | `CutsceneMgr*`; `+0x0C` is the playing flag |
| `0x82F4E3F0` | cutscene-active byte (set on start, cleared on stop) |
| `0x82E06B5F` | debug byte; non-zero disables the cutscene check |

### 2.4 Options / presentation

| Address | Meaning |
| --- | --- |
| `0x82D587B4` | profile globals; `+0x1B8` → OptionsWrapper; `+0x04` → `OptionsStruct*` |
| `OptionsStruct + 0x6B` | "easy swinging" byte |
| `OptionsStruct + 0x6C` | gamma (`OPT_GAMMA_CORRECTION`, big-endian float) |
| `0x8206E73C` | 16:9 aspect float used by camera projection and viewport |
| `0x82F6CB10 + 0x0A` | `IsWidescreen` byte |

The port writes the aspect float and gamma from its own settings; that is why the presentation
code hooks these addresses instead of touching the GPU pipeline.

---

## 3. UI mode classification (observed rules, port-side)

`ClassifyGuestState` in `src/hooks/game_state_model.cpp` turns the sampled snapshot into one of
six modes. Priority matters, and each rule came from a device log:

1. `memory_ready == false` → `kUnknown`.
2. Movie playing → `kCutscene` (or `kMenu` if a system dialog is over it, e.g. the
   "reconnect controller" prompt).
3. Any of dialog / main menu / pause widget / map-visible → `kMenu`. Menus must win over a
   background cinematic, otherwise pausing a cutscene would look like a cutscene.
4. Start or legal widget visible → `kStartScreen`.
5. Cutscene manager or cutscene byte → `kCutscene`.
6. No front end → `kUnknown`.
7. Front-end state `1` → `kStartScreen`; `>= 4` → `kLoading`; otherwise `kMenu`.
8. Otherwise → `kGameplay`.

The port uses this only for **presentation** (which pills to draw, whether touch is swallowed).
The title's own input handling never consults it.

---

## 4. What was actually wrong with touch (observed + inferred)

The pipeline itself was already correct:

```
SDL finger event ──(SDK patch 0003)──▶ rex::ui::TouchEvent(pointer, kDown/kMove/kUp, px, py)
        │
        ├──▶ TouchListener ──▶ ControlState::PointerDown/Move/Up   (hit test, latches)
        │
        └──▶ touch driver GetDeviceState ──▶ PadState ──▶ title's XamInputGetState
```

Coordinates are physical pixels (`touch.x * SDL_GetWindowSizeInPixels`), and `ControlState` is kept
at that size every frame by the overlay, so the hit test space matches. That was verified by unit
tests and by logs.

Two real defects explained the "tap it five times" behaviour:

1. **`SetUiContext` cleared every active press whenever the UI mode changed.** Every accepted menu
   tap changes the mode (menu → loading, menu → gameplay, dialog → menu). The press was usually
   still down when the next frame's classification changed, so the press was deleted *before the
   title had sampled the pad* — the button never appeared in `XamInputGetState`. Fix: mode changes
   no longer clear presses; only a window resize or a layout change does, because those move the
   controls under the fingers.
2. **A tap that began and ended between two title polls produced nothing.** The touch model counted
   reads of the press, and if the title had not read it yet the release dropped it. Fix: on
   release, a press that was never read is latched for exactly one more read. (A longer latch made
   a second test fail: a fast double-tap could fire twice.)

Additional touch work in the same change:

- The D-pad is a hub: a tap anywhere in a quadrant of the D-pad circle picks that direction, so the
  player does not have to hit a small arrow.
- Cutscene Skip/Pause are hit-testable even while the HUD is auto-hidden; a centre tap only reveals
  the HUD, it does not skip.
- The loading screen used to swallow every touch. It now offers **Continue (A)** and **Back (B)**
  pills. The empty circles the title draws on that screen are its own button-glyph textures, which
  do not load in this port; the pills are the working substitute.
- Every pointer decision is logged (throttled to one line per 150 ms):
  `touch: pointer down in menu -> ui_menu_confirm`, `-> (miss)`, `-> (ignored: no UI in this mode)`.
  That line answers "where did the tap go?" on the next device run.

**Inferred, still open:** whether the loading stall is the title waiting on a guest callback or
simply streaming slowly. The 1 Hz `wos: loading … io_read+=…` line was added to settle it: climbing
`rchar` means real work, flat means a wait. See `AI_HANDOFF.md`.

---

## 5. Things that were checked and ruled out

- **Overlay exclusive input is not the blocker.** `TouchOverlay::WantsExclusiveInput()` returns
  `false`, and `SyncOverlayBlock` only blocks the pad while an exclusive overlay or a prompt is
  open. The UI blocker rectangle is used for the Options panel only.
- **The pad is not zeroed by the UI.** `ui_blocks > 0` zeroes pad state in the input system, but
  that path is not taken for the touch overlay.
- **The `Curl*` stubs are not fatal, but they were wrong.** `__imp__CurlOpenTitleBackingFile` was a
  bare `REX_EXPORT_STUB`, which leaves `r3` untouched — the caller reads garbage as a handle.
  Patch `0012` makes all ten `Curl*` stubs return `0`, matching Xenia. The log line
  `__imp__CurlOpenTitleBackingFile stub` is expected and harmless; the game treats the backing file
  as absent and loads from the disc image.
- **The black screen after `NEW GAME` was the Mali GPU override block**, not input. It was removed
  in `aec32e8`, keeping only `gpu.vulkan.async_skip_incomplete_frames="false"` on Android.

---

## 6. Where the port's control code lives

| File | Role |
| --- | --- |
| `src/touch/state.h` / `state.cpp` | The touch model: hit testing, latches, pulses, contextual pills, input modality. Standard library only, so it compiles in the unit test. |
| `src/touch/layout.h` / `layout.cpp` | `Control`, `Zone`, default layout, JSON round-trip. |
| `src/touch/listener.cpp` | `IUIEventListener`: SDL `TouchEvent` → `ControlState`; focus loss releases everything. |
| `src/touch/driver.cpp` | The virtual pad; also forwards loose-gamepad activity as controller modality. |
| `src/touch/module.cpp` | Registers the driver as `hid.drivers=touch` and installs the diagnostic sink. |
| `src/touch/overlay.cpp` | ImGui overlay: draws controls and pills, layout editor, Options → Touch tab. |
| `src/touch/sprites.cpp`, `kenney_sprites.cpp`, `kenney_atlas.png` | Kenney sprite atlas and lookup. |
| `src/touch/log.h` | Header-only `Diag()` sink so the model stays SDK-free. |
| `src/hooks/game_state_model.h` / `.cpp` | Guest addresses, snapshot struct, UI classification. |
| `src/hooks/game_state.cpp` | Per-frame sampling, mode/load-gate logs, 1 Hz loading diagnostics. |
| `src/wos/loose_gamepad.*` | Bridge for pads that SDL does not expose as a game controller. |

### Contextual pills and input modality

`BuildUiPillsLocked` (in `state.cpp`) produces the clickable prompts for the current mode. Since
this session the glyphs follow **which input the player used last**:

- Touch: `touch_tap`, `touch_tap_double`, `icon_back`, `icon_save`, `icon_prev`/`icon_next`,
  `icon_pause`.
- Controller: `icon_button_a/b/y/l/r`, `icon_menu`.

`ControlState::NotifyTouchInput` is called from every pointer-down; `NotifyControllerInput` is
called by the driver when a real pad reports non-zero state. Controller wins only after 800 ms
without a touch, so stick drift cannot flip the prompts while a finger is on the glass. Touch
always wins immediately.

---

## 7. Reproducing the analysis

- `game/default.xex` is the guest image; base `0x82000000`, so file offset `off` maps to
  `0x82000000 + (off - section_raw_ptr)` for the section containing it.
- Ghidra: `analyzeHeadless` is installed; import the XEX as raw PowerPC big-endian at `0x82000000`,
  then use the addresses above as anchors. Craft Anything's Rust disassembler is enough for
  single functions and is much faster on a phone.
- The port's own logs are the other half of the evidence. `wos: ui mode … -> …` lines include the
  front-end pointer, state and every widget flag, which is what the classification rules were
  derived from.

## 8. Open questions

1. Why does the loading screen stop after `state=4 sub=3 mask=0x8`? Is the load machine waiting on
   a guest callback that the port never runs, or is it streaming? The `io_read+` counter answers
   this.
2. Are the title's empty button-glyph circles on the loading screen a missing texture load or an
   intentionally empty slot? Not required for play (the pills work), but worth knowing.
3. Does the title's Options → Video tab write gamma/aspect back to guest memory in a way that
   fights the port's own sync? Not observed, but untested.
