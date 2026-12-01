# Web-of-shadows-android

A native port of the **Xbox 360** version of *Spider-Man: Web of Shadows* (2008, Title ID 41560815)
to **Android arm64** and **Windows x64** by static recompilation with the
[ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) (v0.12.0, BSD-3-Clause), following the
Windows recompilation by [lukerb52/WebOfShadowsRecomp](https://github.com/lukerb52/WebOfShadowsRecomp)
(which has no license; none of its code is included).

The player supplies their own `default.xex` and game files. Nothing derived from the game is in
this repository.

## What is here

| Path | Content |
|---|---|
| `src/touch/` | Virtual Xbox 360 pad for touch screens: layout model, pointer→pad state machine, SDK input driver (code module), overlay with layout editor, settings |
| `src/hooks/` | Guest-side fixes: guarded hash table lookup (`sub_82A1ACF0`), unresolved indirect-call handler |
| `src/wos/`, `src/main.cpp` | The host app (`rex::app::TitleApp`) and its settings/module/overlay glue |
| `third_party/rexglue-sdk/` | The SDK, pinned at v0.12.0 |
| `patches/rexglue-sdk/` | Six patches that make the SDK build and run on Android (platform shims, CMake, Android surface, touch events, module loading, cross builds) |
| `android/` | Gradle project (AGP 8.5.2, NDK r30, arm64-v8a, minSdk 26) |
| `wos_manifest.toml` | Codegen manifest (`game/default.xex` → `generated/wos/`) |
| `.github/workflows/build.yml` | Tests, Android APK, Windows EXE, SHA-256 checksums, release on `v*` |
| `game/` | Where the game files go (git-ignored) |

## Status

| | Android arm64 APK | Windows x64 EXE |
|---|---|---|
| Port code (this repository) | implemented; compiled in CI for arm64 with the NDK | implemented; compiled in CI with clang |
| SDK on the platform | 6 patches; compiled in CI | upstream-supported platform |
| Title linked (needs `default.xex`) | **blocked on the game files** | **blocked on the game files** |
| Run to gameplay | not yet | not yet |

Details and task-by-task status: `PORT_PROGRESS.md`. Blockers: `BLOCKERS.md`.

## Documents

- `PORTING_ANALYSIS.md` — platform identification, method selection, gaps, risks
- `PORTING_PLAN.md` — phases and task IDs
- `PORT_PROGRESS.md` — status per task, with the verification level of each
- `BLOCKERS.md` — what is blocked and why
- `ARCHITECTURE.md` — layers, SDK API, touch pipeline, patches, settings
- `BUILDING.md` — prerequisites, codegen, Windows/Linux/Android builds, tests, CI and secrets
- `references/REFERENCE_ANALYSIS.md`, `references/REUSABLE_COMPONENTS.md`, `references/TOOLS_AND_DEPENDENCIES.md`

## Quick start

```sh
git submodule update --init --recursive third_party/rexglue-sdk
scripts/apply-sdk-patches.sh
cmake -S . -B out/tests -G Ninja -DWOS_BUILD_TESTS=ON -DWOS_TOUCH_TESTS_ONLY=ON && cmake --build out/tests && ctest --test-dir out/tests
# game files → game/default.xex, then BUILDING.md for the title builds
```

## License and attribution

This repository's own code is provided as-is for the owner's use; the ReXGlue SDK is BSD-3-Clause
(`third_party/rexglue-sdk/LICENSE`); SDL3 (Zlib), Dear ImGui (MIT) and the SDK's other
third-party components keep their licenses inside the SDK tree. *Spider-Man: Web of Shadows* is a
trademark of its respective owners; this project is unaffiliated and distributes no game content.
