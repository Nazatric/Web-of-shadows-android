# AI handoff — Spider-Man: Web of Shadows, Android arm64 port

Written at the end of a session on 2026-12-05. Read this first, then `docs/RE_CONTROLS.md`.
If you are another AI: yes, a previous AI worked here; this file and the zip next to it are the
record of what it found and changed. Do not redo the reverse engineering from scratch.

---

## 1. TL;DR

- Repo: `Nazatric/Web-of-shadows-android`, branch **`android-port`**, HEAD **`8d3c9af`** (this
  session's commits: `433bd47` touch, `581b1bb` docs, `8d3c9af` CPU diagnostic; `4d77331` before).
- The port runs: launcher, ISO extraction, Bink intro, menus, in-engine cutscene, and it renders.
  The Mali black-screen bug is fixed (`aec32e8`).
- The one big blocker: **`NEW GAME` → `LOADING…` does not reach gameplay.** The title sits at
  `load state=4 sub=3 mask=0x8` and the log goes quiet. The next build logs the load machine and
  `/proc/self/io` once a second to tell a real hang from slow streaming. **That log is the next
  thing to read.**
- Touch reliability was reworked this session (see §4). It still needs a device run to confirm.
- Builds happen **only in GitHub Actions**; a local title-linked build is not possible here.

---

## 2. Environment (important, this is a phone)

- Native Android arm64, Bionic, no PRoot/Docker. Working copy: `/storage/emulated/0/WOB`.
- `/sdcard` is mounted `noexec`: compile test binaries into
  `/data/user/0/com.oc.ide/files/usr/tmp/` and run them from there.
- `python3` is installed at `/data/user/0/com.oc.ide/files/usr/bin/python3`.
- **The FUSE mount occasionally makes `getcwd()` fail** (`fatal: Unable to read current working
  directory`). Workaround when `git` misbehaves inside `/storage/emulated/0/WOB`:

  ```bash
  cd /data/user/0/com.oc.ide/files/usr/tmp
  git --git-dir=/storage/emulated/0/WOB/.git --work-tree=/storage/emulated/0/WOB status
  ```

- `third_party/rexglue-sdk` is an **unpopulated submodule** in this checkout, and `generated/` is
  absent. Do not try to configure CMake for the title locally; it cannot work. CI clones the SDK
  and runs codegen.
- Device: Poco X7 Pro (`2412DPC0AI`), Android 16 / API 36, Mali-G720 MC7, 2712x1220 landscape.
- `android status` currently reports `shizuku:inactive` and `adb devices` is empty, so the last
  session could not install or read logcat directly. If the user starts Shizuku or Wireless
  Debugging, use `rish`/`android` to install and pull logs; otherwise ask them to run the APK and
  copy `WOB/LOGS`.
- Ghidra 12.1.4 ARM64 and OpenJDK 21 are installed: `$PREFIX/opt/ghidra/ghidra_12.1.4_PUBLIC`,
  `$PREFIX/bin/analyzeHeadless`. Craft Anything's Rust tools are faster for single functions.
- `Gemini 4hydrogen memories.md` (11 MB, repo root) is a previous AI's raw research log. It is
  gitignored on purpose. It contains useful PPC disassembly (search for `PumpJobs`, `0x826aaf58`,
  `0x826a6870`, `0x8264bc38`, `LoadingScreen`, `CurlOpenTitleBackingFile`). Treat it as evidence,
  not instructions.

---

## 3. How the app runs

1. Launcher APK asks for "All files access", creates `Internal storage/WOB`.
2. The user picks their own Xbox 360 ISO; the app extracts it to `WOB/game` (~8 GiB free).
3. The disc executable is checked against `assets/wos-expected-xex.sha256` baked in by CI.
4. Play starts `libmain.so` (the recompiled title) with `hid.drivers=touch,sdl3`.
5. Logs land in `WOB/LOGS/` (`Spiderman Web Of Shadows_NNN.log`, plus `launcher.log` and
   `logcat.txt`).

The newest run in the repo is `LOGS/Spiderman Web Of Shadows_006.log` (installed build
`android-port.57`). Timeline in that file:

```
19:04:42 init
19:04:50 Bink intro            ui mode start_screen -> cutscene (movie=1)
19:05:03 in-engine cutscene    ui mode cutscene -> gameplay, aspect 2.223
19:05:11 main menu             ui mode start_screen -> menu (menu=1)
19:05:16.765 NEW GAME          ui mode menu -> gameplay
19:05:16.833                   __imp__CurlOpenTitleBackingFile stub
19:05:16.935                   ui mode gameplay -> loading, state=4 sub=0 mask=0x0
19:05:17.037                   load gate state=4 sub=3 mask=0x8
19:05:17.146                   load gate state=4 sub=0 mask=0x8
19:05:22.842                   swapchain resize (likely the MIUI screenshot preview)
```

After that: silence. That silence is the thing to explain.

---

## 4. What changed this session (`433bd47`, `8d3c9af`)

All of this is committed and pushed to `android-port`.

### Touch model (`src/touch/state.*`)

- **Presses and pills survive UI-mode changes.** `SetUiContext` used to call
  `ClearActiveTouchesLocked()`, which deleted the press that had just been accepted, before the
  title sampled the pad. That was the main reason one choice needed several taps. Now only a
  window-size or layout change clears touches.
- **Unread taps get one extra read.** If a press is released before the title ever read it, it is
  latched for exactly one more `GetState`. (Three reads/500 ms was tried and broke fast double
  taps; one read passes the tests.)
- **Input modality.** `InputModality::kTouch`/`kController` drives the pill glyphs and wording:
  touch shows `touch_tap`, `touch_tap_double`, `icon_back`, `icon_save`, `icon_prev/next`,
  `icon_pause`; controller shows `icon_button_a/b/y/l/r`, `icon_menu`. Touch wins immediately;
  controller wins only after 800 ms with no touch, so pad drift cannot flip prompts mid-tap.
- **Loading screen is interactive.** `kLoading` now exposes `Continue` (A) and `Back` (B) pills
  instead of ignoring every touch. The title's own empty button circles on that screen are its
  missing glyph textures, not a port bug.
- **Diagnostics.** `touch: pointer down in <mode> -> <control|(miss)|(ignored…)>` throttled to one
  line per 150 ms; `touch: input switched to touch/controller prompts`.

### Assets

- Nine real touch SVGs (tap, double tap, hold, four swipes, open hand, two fingers) added to
  `scripts/touch/build_wos_kenney_assets.py`; `third_party/kenney-mobile-controls/` and the atlas
  (`src/touch/kenney_atlas.png`, 4096x4140, 136 sprites) regenerated. Alpha coverage verified.

### Loading diagnostics (`src/hooks/game_state.cpp`)

Once a second while the mode is `kLoading`:

```
wos: loading 1234 ms: state=4 sub=3 mission=0 world_ready=1 busy_nodes=0
     fe_flags=0/0 mask=0x8 io_read+=65536 io_write+=0 cpu+=37
```

`io_read+` is the `rchar` delta from `/proc/self/io`; `cpu+` is the process's `utime+stime` delta
from `/proc/self/stat` (ticks, usually 100 per second per core). Together they say which kind of
wait it is:

- `io_read+` climbing → still streaming; the load is slow, not stuck.
- `io_read+` flat, `cpu+` climbing → a guest thread is spinning on a condition that never comes.
- `io_read+` flat, `cpu+` ~0 → blocked on a thread/fence/callback that is never run.

This is the key line for the next session.

### SDK patch (`patches/rexglue-sdk/0012-xam-curl-stubs-return-success.patch`)

The ten `__imp__Curl*` XAM stubs were bare `REX_EXPORT_STUB`, which leaves `r3` untouched, so
callers read garbage as a handle. They now use `REX_EXPORT_STUB_RETURN(..., 0)` (matches Xenia).
Verified to apply cleanly to the pinned SDK tree (`patches/rexglue-sdk/PINNED_COMMIT`) after
0001–0011. The log line `__imp__CurlOpenTitleBackingFile stub` is still expected and harmless.

### Earlier in the same effort

- `aec32e8`: removed the Mali-breaking GPU override block; kept only
  `gpu.vulkan.async_skip_incomplete_frames="false"` on Android. This fixed the black screen.
- `a9c03a0`: first touch-responsiveness pass (latches, read counters, D-pad hub quadrants, menu step
  timing), plus loading/PPC fallback gaps.

---

## 5. Tests

The touch model and the hook tests are standard-library-only and can be compiled on-device. Run
them after any change to `src/touch/` or `src/hooks/`:

```bash
cd /storage/emulated/0/WOB
export PATH="/data/user/0/com.oc.ide/files/usr/bin:$PATH"

clang++ -std=c++23 -O1 -Isrc \
  tests/touch_test.cpp src/touch/json.cpp src/touch/layout.cpp src/touch/state.cpp \
  src/touch/sprites.cpp src/touch/kenney_sprites.cpp src/hooks/game_state_model.cpp \
  -o /data/user/0/com.oc.ide/files/usr/tmp/wos_touch_test \
  && /data/user/0/com.oc.ide/files/usr/tmp/wos_touch_test

clang++ -std=c++23 -O1 -Isrc \
  tests/unresolved_hook_test.cpp src/hooks/ppc_interpreter.cpp src/wos/loose_gamepad.cpp \
  src/hooks/game_state_model.cpp \
  -o /data/user/0/com.oc.ide/files/usr/tmp/wos_runtime_test \
  && /data/user/0/com.oc.ide/files/usr/tmp/wos_runtime_test
```

Both pass at `8d3c9af` (`touch tests passed`, `unresolved_hook_test: all checks passed`).
CI also runs the full SDK build, the touch tests, the fiber tests, the Android unit tests, and the
Windows build.

---

## 6. Build and install

CI is the only build path. Push to `android-port`; the `Build` workflow has six jobs:

- `Touch model tests`
- `Fiber switch tests (arm64 Linux)`
- `Host codegen tool (Linux x64)`
- `Android arm64 APK` (artifact `Spiderman-Web-Of-Shadows-Android-ARM64`)
- `Windows x64 EXE`
- port-sources-only / shell-without-title checks

Get the artifact with the GitHub MCP tools (`actions_list`, `get_job_logs`, download artifact) or
`gh run watch` if the CLI is authenticated. The APK inside is
`Spiderman-Web-Of-Shadows-Android-ARM64.apk`; the `-debug.apk` is the debuggable twin. Install with
`android install <apk>` when Shizuku is active, or ask the user.

Last known good build: `8d3c9af`, CI run `47493036633` (all jobs green). APK 28,336,784 bytes,
SHA-256 `ff2a54f35a18728aaa2b0dc2b9222b1e3951d15b664c306cb40b8af67233f3e5`, staged at
`/sdcard/Download/Spiderman-Web-Of-Shadows-Android-ARM64.apk`. The previous green build (`aec32e8`,
run `46908174187`) was 28,310,116 bytes, SHA-256
`be7444a4a6fd1aa71cfe454c1fa7b3a7c7cfb3fcf27bb0a42c7c2391c0351d25`.

---

## 6b. What the 2026-12-05 evening build changed

Device run `LOGS/Spiderman Web Of Shadows_008.log` (13:18) settled the loading question's shape:
after `NEW GAME` the gate sits at `state=4 sub=0 mask=0x8` for minutes, `io_read+` is ~3 KB/s,
`io_write+` ~7 KB/s and `cpu+` is 400-570 ticks/s — i.e. **four to five host cores spinning, no
streaming**. `sub` touches 3 and falls back to 0 within ~100 ms, so the district-pack load is
issued and then abandoned; state 4 never sees `slot9 -> +0x0C -> +0 -> +0x18 == 4`.

Changes in this build:

- **Menu input no longer loses steps.** `QueueMenuAction` and the menu-row tap path queued their
  D-pad steps with `min_reads = 0`. `PumpPulsesLocked` drops a pulse at the first poll after its
  wall-clock window, so a title polling slower than the 55 ms window silently ate the step. Every
  menu step and release gap is now queued with `min_reads = 1`, so it is delivered to at least one
  poll before it can expire. Menu confirm hold is 160 ms, steps 70 ms, gaps 45 ms.
- **A re-tap always shows a released edge.** The re-tap gap is 50 ms plus one guaranteed read
  (was 35 ms with no read floor), so the title cannot see two taps as one long hold.
- **Every tap draws a ripple**, in every mode (it used to be start-screen only), and a mode change
  no longer cancels it. The title's own transitions take several frames; the ripple is the
  acknowledgement under the finger.
- **New diagnostics** (the point of this build):
  - `wos: loading … threads=<tid>:<comm>:<ticks> …` — the four busiest host threads by CPU delta.
    This names the thread that spins, instead of only knowing that 4.5 cores are busy.
  - `wos: load slots base=0x… words=… jobs=0:- 1:- … 9:2 …` — printed once per loading screen.
    It decodes the leaf accessor at `0x82675680` (`lis`/`addi` + indexed load), recovers the slot
    table base, and prints each slot's job state (`slot -> +0x0C -> +0 -> +0x18`). `9:` is the
    district-pack slot the state-4 gate waits on; `-` means the chain is not a plausible pointer.
    If the accessor does not have that shape, the raw instruction words are printed instead.

### What the job tick actually requires (read this before touching the stall)

`0x826A6870` is the job tick; its switch is on `job + 0x18`:

```
state 1  -> 0x8296BE10 (abort/cleanup path)
state 2  -> 0x826A6928
state 3  -> 0x826A68A8 (runs slot 0 then slot 4)
other    -> return
```

The state-2 branch is the one that matters:

```
lwz  r11,0(r31)        ; job vtable
lwz  r10,0(r11)        ; slot 0 = "do work"
mtctr r10 ; bctrl      ; r3 = job, r4 = owner
rlwinm r9,r3,0,24,31   ; r9 = r3 & 0xFF
cmpwi  r9,0
bne    unlock          ; NON-ZERO -> stay in state 2, try again next tick
stw    4,0x18(r31)     ; ZERO     -> state 4 (finished)
```

So **the job advances to state 4 only when its `slot 0` returns `(r3 & 0xFF) == 0`.** Earlier notes
in this repo said the opposite ("only when non-zero"); that was wrong. `jobs=9:2` in the log means
the district-pack job is calling `slot 0` every tick and being told "not finished / failed". The
job's vtable slot 0 is therefore the function to disassemble, and the value it returns is the
progress/error code to explain. It is not a missing file: `game/packs/MEGACITY.XEPACK` and
`ACT1.XEPACK` both exist, and `amalga.toc` lists them.

Read the two new fields together:

| `jobs=9:…` | `threads=` | Interpretation |
| --- | --- | --- |
| `2` | one thread at ~90% | The pack job is running but its work step keeps returning 0 (the virtual call the earlier research found). The job object and its vtable are then the thing to disassemble. |
| `0` or `-` | several threads spinning | The job was never started or was aborted; find who should set it to 2 (the queueing path in `0x828b3a38`). |
| `4` | — | The job finished but the gate did not advance: a different bug (the state-4 comparison or the `game` pointer). |

`DescribeLoadSlots` is pure guest-memory reading and is safe to keep; delete it once the stall is
fixed if the log noise is unwanted.

### Prompts now speak touch

The `(A) NAVIGATE  (B) SELECT  (Y) STORAGE DEVICE` row in the menu is a **baked glyph texture drawn
by the title**, not our overlay (see `docs/RE_CONTROLS.md`), so it cannot be edited by changing our
pill icons. `TouchOverlay::DrawContextUi` now covers that row, while touch is the active modality,
with a rounded strip at `x 0.190..0.620`, `y 0.842..0.912` (normalized to the game viewport) that
repeats the menu verbs using the icons of the pills that are actually on screen. The entries are
taken from `ui_menu_confirm` / `ui_menu_back` / `ui_menu_storage` (and the loading-screen
`ui_load_*` pills), so the legend follows the current menu and the current input modality instead
of hardcoding labels. With a controller the strip is not drawn: then the title's own glyphs are
correct. A full fix would replace the glyph textures themselves through a texture-upload hook,
which is the remaining cosmetic gap for gameplay HUD prompts (e.g. "(A) Web Swing").

---

## 7. Next steps, in order

1. **Build and run the current HEAD.** The new log lines are the whole point.
2. **Read `wos: loading …` lines.**
   - `io_read+` climbing steadily → the title is streaming; wait longer, and check whether it
     eventually advances (`state`/`sub`/`mask` changing). If it does, the "stall" is just slow I/O
     on the phone; look at read sizes and consider the ISO/extraction path.
   - `io_read+` flat, `cpu+` climbing → a guest spin-wait. Then reverse the load machine:
     the game singleton is `*(0x82F67430)`, load state `+0x268`, substate `+0x290`, mask `+0x2D4`;
     `world_ready` is `0x82CD8BC1` and `fe_flags` are `0x82DBBD55/56`. Prior research in
     `Gemini 4hydrogen memories.md` already disassembled `PumpJobs` (`0x826AAF58`) and
     `0x826AAD08`; continue from there. It found a job whose virtual call returns zero, leaving the
     job state at 2 instead of 4, and slot lookups returning zero during job processing.
   - `io_read+` flat, `cpu+` ~0 → blocked. Look for a missing wake-up: a guest thread that is
     waiting on a callback the port never runs (fiber/thread handoff), or a fence.
3. **Confirm touch on device.** Tap a menu item once and look for
   `touch: pointer down in menu -> ui_menu_confirm`; if the line says `(miss)`, the coordinates or
   the pill layout are wrong; if there is no line at all, the SDL touch event never reached the
   listener. If the line appears but the game does not react, the pad is not being sampled — check
   `hid.drivers` and whether another driver owns user 0.
4. **Verify modality prompts.** Tap the screen, then press a real pad: the pills should switch
   glyph sets and log `touch: input switched to …`.
5. Only after gameplay is reached: tune the in-game layout (`touch.layout` JSON / the Options →
   Touch editor), and check performance.

---

## 8. Diagnostic cheat sheet

| Log line | Meaning |
| --- | --- |
| `wos: ui mode A -> B (fe=… state=… …)` | Classification changed; includes every widget flag. |
| `wos: load gate state=… sub=… mask=…` | A load-barrier field changed. |
| `wos: loading N ms: … io_read+=… cpu+=…` | Once a second on the loading screen; the hang-vs-slow answer. |
| `touch: pointer down in M -> X` | Where a tap went (`(miss)`, `(ignored: no UI in this mode)`). |
| `touch: input switched to touch/controller prompts` | Modality changed. |
| `touch: sprite atlas WxH registered` | Atlas loaded (4096x4140 now). |
| `__imp__CurlOpenTitleBackingFile stub` | Expected; patch 0012 makes it return 0. |
| `unimplemented: IoDismountVolumeByFileHandle` | Expected; disc image path. |
| `VulkanTextureCache: … fallback format` | Expected on Mali; not fatal. |
| `FORTIFY: pthread_mutex_lock … destroyed mutex` | The old pause/resume crash; patch 0011 addresses lifecycle. If it returns, that is a separate bug. |

---

## 9. Rules of engagement

- Fix root causes; do not sprinkle retries or sleeps. The previous sessions' bugs came from
  guessing.
- Keep `src/touch/state.cpp` free of SDK includes — the unit test compiles it with the standard
  library only. Use `touch/log.h` (`Diag()`/`ReportDiag`) for logging from the model.
- Keep the SDK patch series ordered and idempotent; `scripts/apply-sdk-patches.sh` applies
  `0001…0012` in order and skips ones already present.
- Do not commit `game/`, `generated/`, logs, zips, or the Gemini research file.
- The user's priority order: **reach gameplay → responsive touch → context-correct prompts**.
