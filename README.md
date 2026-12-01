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
| `patches/rexglue-sdk/` | Ten patches that make the SDK build and run on Android (platform shims, CMake, Android surface, touch events, module loading, cross builds, the `ucontext` functions bionic lacks for guest fibers, the allocator, the device requirements of Mali GPUs, and the window-size query the touch controls need) |
| `android/` | Gradle project (AGP 8.5.2, NDK r30, arm64-v8a, minSdk 26): the launcher that takes the player's ISO, the disc image reader, and the SDL activity that runs the game |
| `wos_manifest.toml` | Codegen manifest (`game/default.xex` → `generated/wos/`) |
| `.github/workflows/build.yml` | Tests, Android APK, Windows EXE, SHA-256 checksums, release on `v*` |
| `game/` | The Xbox 360 executable the build recompiles (`default.xex`, added to the repository by the owner; other game files stay ignored) |

## Status

Everything below is what CI actually did (latest: run 46748144530 on `0725a7f`, title linked;
see the CI log in `PORT_PROGRESS.md`), and what the owner's device did with the artefacts, not
what the code is expected to do.

| | Android arm64 | Windows x64 |
|---|---|---|
| Port code (this repository) | **BUILD VERIFIED**: compiled with the NDK r30 toolchain for arm64, and again by the Gradle build | **BUILD VERIFIED**: compiled with clang 22 on `windows-latest` |
| SDK on the platform | **BUILD VERIFIED** with the first eight patches: every library and module compiles for arm64; the eighth (the allocator fix) since run 46723287878; the ninth (Mali GPUs, B-07) since run 46731888011, **confirmed on the device** on the fifth run; the tenth (the window-size query for the touch controls, B-08) since run 46748144530 | **BUILD VERIFIED**: every library and module compiles |
| Guest fibers (`ucontext`) | **TEST VERIFIED** on an arm64 Linux runner (`tests/fiber_ucontext_test.cpp`) | not applicable (the SDK's Windows fibers) |
| Touch model | **TEST VERIFIED** (`tests/touch_test.cpp`) | same |
| Codegen on `default.xex` | **TEST VERIFIED**: ran in CI on the executable in `game/` (16 s), and its output compiled into `libmain.so` | same, with a Windows-built tool |
| Packaging | **BUILD VERIFIED**: the release and debug APKs with the recompiled game inside are artefacts of every run (57.6 MB); the launcher checks the player's ISO against the hash of the executable this build recompiled | **BUILD VERIFIED**: the EXE with the SDK's modules, 91 MB |
| First-run ISO import | the reader is **TEST VERIFIED** on the host JVM and on a real disc: the launcher ran on a device, picked and extracted a real ISO, and found `default.xex` in the game folder. The first title-linked APK then failed at SDL's start (`libSDL3.so` not found — fixed), the second crashed in the SDK's argument parsing before any game code ran (an allocator mismatch between the SDK's host side and the recompiled code — fixed, B-05); the third and fourth loaded every module and reached the GPU, where the SDK refused the Poco X7 Pro's Mali over features it lacks (B-07; all three requirements dropped on Android since run 46741479650 — **the fifth run got past every gate and into the game**) |
| Title linked (`default.xex` in `game/`) | **BUILD VERIFIED** (run 46663776776) | **BUILD VERIFIED** (run 46663776776) |
| Run to gameplay | **the game runs and renders on the owner's Poco X7 Pro** (fifth run, `458246d`'s APK): the screenshots show rooftop gameplay and the title screen ("PRESS START"), the Mali accepted with its three fallbacks (B-07 closed). Two defects in that run, both fixed in `5d87e0c` and `0725a7f` and waiting for the sixth run: the panel turned **portrait** (SDL's orientation request overrode the manifest, B-09) and the **on-screen controls were neither drawn nor hit** (the window size never reached them, B-08). Not yet verified on the device: a session played with the touch controls in landscape | not yet (no desktop here) |

Details and task-by-task status: `PORT_PROGRESS.md`. Blockers: `BLOCKERS.md`.

## What the player does

Install the APK and open it. The first screen asks for **All files access** (Android 11+) and then
creates `Internal storage/WOB/` - one folder you can see with a file manager, holding everything
the app makes. Choose the ISO of your own Xbox 360 copy in Android's file picker: the app reads
the disc where it is (nothing is copied or uploaded) and extracts the game into `WOB/game` - have
about 8 GiB free - and the button becomes **Play**. Every launch after that starts the game at
once, and the ISO can be deleted. The executable on the disc is compared with the one the build was
made from, so another version of the game is refused instead of running against mismatched code.

**When something goes wrong, the logs are in `WOB/LOGS/`**: the game's own log, `launcher.log`
(setup, step by step) and `logcat.txt` (the device's log for the app, with the crash's backtrace
when it crashed; the game runs in its own process so the launcher can save it afterwards). Zip
that folder and attach it to a bug report.

The design follows the one port of this kind that already ships, Skate 3 Mobile
(`references/SKATE3_MOBILE_ISO_FLOW.md`).

## Documents

- `PORTING_ANALYSIS.md` — platform identification, method selection, gaps, risks
- `PORTING_PLAN.md` — phases and task IDs
- `PORT_PROGRESS.md` — status per task, with the verification level of each
- `BLOCKERS.md` — what is blocked and why
- `ARCHITECTURE.md` — layers, SDK API, touch pipeline, patches, settings
- `BUILDING.md` — prerequisites, codegen, Windows/Linux/Android builds, tests, CI and secrets
- `references/REFERENCE_ANALYSIS.md`, `references/REUSABLE_COMPONENTS.md`, `references/TOOLS_AND_DEPENDENCIES.md`
- `references/SKATE3_MOBILE_ISO_FLOW.md` — how the Skate 3 Mobile port takes the player's ISO, and what this port takes from it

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
third-party components keep their licenses inside the SDK tree. The on-screen touch controls are
built from Kenney's **Game Input** pack (https://kenney.nl, CC0 1.0; the 96 sprites used are in
`third_party/kenney-mobile-controls/` with the license) — thank you, Kenney. *Spider-Man: Web of Shadows* is a
trademark of its respective owners; this project is unaffiliated and distributes no game content.
