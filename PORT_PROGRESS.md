# Port progress

Status vocabulary: **NOT STARTED** → **IN PROGRESS** → **IMPLEMENTED** (code written) →
**BUILD VERIFIED** (compiled and linked by CI) → **TEST VERIFIED** (ran on a device/desktop with the
title); **BLOCKED** (with the blocker in BLOCKERS.md). Nothing is marked beyond what was actually
observed. Last updated: 2026-12-01.

## Summary

| Area | State |
|---|---|
| Analysis, references, toolchain | Done (documents) |
| SDK Android patches (6) | IMPLEMENTED, apply cleanly on v0.12.0 (verified locally); BUILD VERIFIED pending the Android CI job's result |
| Host port (CMake, app glue, hooks, settings) | IMPLEMENTED; BUILD VERIFIED pending the Windows/Android CI jobs (port code only, no title) |
| Touch controls | Model TEST VERIFIED by `tests/touch_test` in CI (standard C++); integration (driver, overlay, listener) IMPLEMENTED, BUILD VERIFIED pending CI |
| Android packaging | IMPLEMENTED; APK **blocked** on the game executable |
| Windows x64 | IMPLEMENTED; EXE **blocked** on the game executable |
| CI/CD | Running on every push; iterating on failures |

## Tasks

| ID | Task | Status | Evidence / notes |
|---|---|---|---|
| WOS-A-01 | Platform + method analysis | Done | PORTING_ANALYSIS.md §1–2 |
| WOS-A-02 | Reference repositories analyzed | Done | references/REFERENCE_ANALYSIS.md, REUSABLE_COMPONENTS.md |
| WOS-A-03 | Tools and dependencies | Done | references/TOOLS_AND_DEPENDENCIES.md |
| WOS-A-04 | SDK API study for the host | Done | ARCHITECTURE.md §3 |
| WOS-SDK-01 | SDK submodule at v0.12.0 (80d48f47) | Done | `third_party/rexglue-sdk`, `.gitmodules` |
| WOS-SDK-02 | Patch 0001 base Android shims | IMPLEMENTED | `patches/rexglue-sdk/0001-*.patch`; applies cleanly (local `git apply --check`) |
| WOS-SDK-03 | Patch 0002 CMake Android platform, 16 KiB pages | IMPLEMENTED | idem |
| WOS-SDK-04 | Patch 0003 Android surface + SDL3 touch events | IMPLEMENTED | idem |
| WOS-SDK-05 | Patch 0004 unresolved function handler hook | IMPLEMENTED | idem |
| WOS-SDK-06 | Patch 0005 module dlopen by soname on Android | IMPLEMENTED | idem |
| WOS-SDK-07 | Patch 0006 cross-build host tool option | IMPLEMENTED | idem |
| WOS-SDK-08 | Patch tooling (edit_sdk.py, regenerate.sh, apply script) | Done | `scripts/sdk_patches/`, `scripts/apply-sdk-patches.sh`; series verified to apply in order and idempotently |
| WOS-SDK-09 | SDK compiles for arm64 Android with the NDK r30 toolchain | IN PROGRESS | CI job "Android arm64 APK" builds `wos_common` (SDK included) — see the latest run |
| WOS-HOST-01 | Project CMake + presets | IMPLEMENTED | `CMakeLists.txt`, `CMakePresets.json`; touch-only configure verified locally |
| WOS-HOST-02 | Project manifest | IMPLEMENTED | `wos_manifest.toml` |
| WOS-HOST-03 | App glue (`TitleApp` subclass, port logic) | IMPLEMENTED | `src/main.cpp`, `src/wos/port.cpp`; compile verified by CI (pending) |
| WOS-HOST-04 | Host path actions (Android folders → settings) | IMPLEMENTED | `src/wos/paths.cpp`, `Port::Action` |
| WOS-HOOK-01 | Hash table lookup hook `sub_82A1ACF0` | IMPLEMENTED (not testable without the title) | `src/hooks/hash_table.cpp` |
| WOS-HOOK-02 | Unresolved indirect call handler | IMPLEMENTED | `src/hooks/unresolved.cpp`; needs patch 0004 |
| WOS-SET-01 | Settings defaults and `touch.*` owner | IMPLEMENTED | `src/wos/port.cpp` (title layer), `src/touch/settings.cpp` |
| WOS-TOUCH-01 | Layout model + JSON | TEST VERIFIED | `tests/touch_test.cpp` (round trip, partial layouts, defaults) |
| WOS-TOUCH-02 | Pointer → pad state machine | TEST VERIFIED | `tests/touch_test.cpp` (multi-touch, sticks, deadzone, triggers, enable flag) — also run locally under ASan/UBSan |
| WOS-TOUCH-03 | HID driver + code module | IMPLEMENTED | `src/touch/driver.cpp`, `module.cpp`; compile pending CI |
| WOS-TOUCH-04 | UI event listener | IMPLEMENTED | `src/touch/listener.cpp` |
| WOS-TOUCH-05 | Overlay + layout editor | IMPLEMENTED | `src/touch/overlay.cpp` (ImGui) |
| WOS-TOUCH-06 | Touch model tests in CI | Done | job "Touch model tests" — passed on run 1 |
| WOS-TOUCH-07 | Gamepad alongside touch | IMPLEMENTED (by configuration) | `hid.drivers=touch,sdl3`, `hid.shared_pads=true` |
| WOS-AND-01 | Gradle project | IMPLEMENTED | `android/`; first CI run reached Gradle setup (wrapper validation error, fixed) |
| WOS-AND-02 | Manifest, resources, icon | IMPLEMENTED | `android/app/src/main/` |
| WOS-AND-03 | `MainActivity` | IMPLEMENTED (Java, not compiled yet) | compiled by the Gradle job once a title build runs; syntax reviewed only |
| WOS-AND-04 | Host codegen tool for Android cross builds | IMPLEMENTED (workflow) | CI builds `rexglue` with clang-20 when the game is present |
| WOS-WIN-01 | Windows preset and target | IMPLEMENTED | `CMakePresets.json`, `CMakeLists.txt`; CI job pending |
| WOS-WIN-02 | Windows packaging | IMPLEMENTED | workflow "Package" step |
| WOS-CI-01 | Workflow (tests, Android, Windows, checksums, release) | Done, iterating | `.github/workflows/build.yml` |
| WOS-CI-02 | Optional APK signing from `ANDROID_KEYSTORE_BASE64`/`ANDROID_KEYSTORE_PASSWORD`/`ANDROID_KEY_ALIAS`/`ANDROID_KEY_PASSWORD` | IN PROGRESS | `android/app/build.gradle` reads `WOS_KEYSTORE_FILE` + the three passwords; the workflow step that decodes the base64 secret to the file is being added |
| WOS-CI-03 | Optional title build from the encrypted game asset | IMPLEMENTED | `scripts/fetch-game.sh` |
| WOS-VER-01 | Codegen run on `default.xex` | BLOCKED (B-01) | — |
| WOS-VER-02 | APK and EXE with the title linked | BLOCKED (B-01) | — |
| WOS-VER-03 | Windows run to gameplay | BLOCKED (B-01) | — |
| WOS-VER-04 | Android device run to gameplay with touch and pad | BLOCKED (B-01, B-02) | — |
| WOS-VER-05 | Default tuning | BLOCKED (B-01) | — |

## CI log

| Run | Commit | Tests | Android | Windows | Notes |
|---|---|---|---|---|---|
| 1 (46600902761) | 0cc424a | pass | fail at "Set up Gradle" (wrapper validation of SDL's jar) | fail at "Apply the SDK patches" (CRLF working tree) | checksums failed for lack of artifacts |
| 2 (46606924189) | 4b50f8a | pass | running | running | fixes for run 1 |
