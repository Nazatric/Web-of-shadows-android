#!/usr/bin/env python3
"""Source of the ReXGlue SDK Android enablement patch series.

Run from third_party/rexglue-sdk (a clean checkout of the pinned tag). Each patch_* function applies
one logical change with exact-anchor replacements, so an upstream edit that moves a line fails loudly
instead of skipping. regenerate.sh diffs the tree after each function and stores the result under
patches/rexglue-sdk/. See ARCHITECTURE.md for what each patch is for.
"""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2] / "third_party" / "rexglue-sdk"


def replace(path, old, new, count=1):
    p = ROOT / path
    text = p.read_text()
    if text.count(old) != count:
        sys.exit(f"anchor mismatch in {path}: expected {count} occurrence(s) of\n{old}")
    p.write_text(text.replace(old, new))
    print(f"patched {path}")


def write(path, content):
    p = ROOT / path
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(content)
    print(f"wrote {path}")


def patch_base_android_platform_shims():
    # rex/main_android.h: Xenia's header the SDK still includes under REX_PLATFORM_ANDROID.
    write(
        "include/rex/main_android.h",
        '''/**
 * @file        main_android.h
 * @brief       Android API level query for the runtime's dlopen'd libc/libandroid paths
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

namespace rex {

/**
 * Returns the API level of the Android device the process runs on, 0 off Android.
 */
int GetAndroidAPILevel();

}  // namespace rex
''',
    )

    # Definition next to the only user that dlopens libc for API 26+ symbols.
    replace(
        "src/base/threading_posix.cpp",
        "#if REX_PLATFORM_ANDROID\n#include <dlfcn.h>\n\n#include <rex/main_android.h>\n#endif\n",
        "#if REX_PLATFORM_ANDROID\n#include <dlfcn.h>\n#include <android/api-level.h>\n\n#include <rex/main_android.h>\n#endif\n",
    )
    replace(
        "src/base/threading_posix.cpp",
        "namespace rex::platform {\n\n#if REX_PLATFORM_ANDROID\nstatic void* g_android_libc;",
        "namespace rex {\n\n#if REX_PLATFORM_ANDROID\nint GetAndroidAPILevel() { return android_get_device_api_level(); }\n#endif\n\n}  // namespace rex\n\n"
        "namespace rex::platform {\n\n#if REX_PLATFORM_ANDROID\nstatic void* g_android_libc;",
    )

    # <linux/ashmem.h> is not in every NDK sysroot; the fallback path below API 26 needs three constants.
    replace(
        "src/base/memory_posix.cpp",
        "#include <sys/ioctl.h>\n\n#include <linux/ashmem.h>\n",
        "#include <sys/ioctl.h>\n\n// The kernel's <linux/ashmem.h> values, which not every NDK sysroot ships. Only the pre-API 26\n"
        "// fallback below uses them.\n"
        "#define ASHMEM_NAME_DEF \"ashmem\"\n"
        "#define ASHMEM_NAME_LEN 32\n"
        "#define ASHMEM_SET_NAME 0x41007701  // _IOW('A', 1, char[32])\n"
        "#define ASHMEM_SET_SIZE 0x40087703  // _IOW('A', 2, size_t)\n",
    )

    # bionic has no execinfo.h before API 33.
    replace(
        "src/base/crash_posix.cpp",
        "#include <execinfo.h>\n#include <pthread.h>\n",
        "#if REX_PLATFORM_ANDROID\n#include <unwind.h>\n#else\n#include <execinfo.h>\n#endif\n#include <pthread.h>\n",
    )
    replace(
        "src/base/crash_posix.cpp",
        "void LogBacktrace() {\n  void* frames[kBacktraceFrames] = {};\n  const int count = backtrace(frames, kBacktraceFrames);\n",
        "#if REX_PLATFORM_ANDROID\n// bionic has no execinfo.h before API 33. libunwind's _Unwind_Backtrace is on every level.\n"
        "struct UnwindCapture {\n  void** frames;\n  int capacity;\n  int count = 0;\n};\n\n"
        "_Unwind_Reason_Code UnwindFrame(struct _Unwind_Context* context, void* user) {\n"
        "  auto* capture = static_cast<UnwindCapture*>(user);\n"
        "  if (capture->count >= capture->capacity) {\n    return _URC_END_OF_STACK;\n  }\n"
        "  capture->frames[capture->count++] =\n"
        "      reinterpret_cast<void*>(_Unwind_GetIP(context));\n"
        "  return _URC_NO_REASON;\n}\n\n"
        "int CaptureBacktrace(void** frames, int capacity) {\n  UnwindCapture capture{frames, capacity};\n"
        "  _Unwind_Backtrace(UnwindFrame, &capture);\n  return capture->count;\n}\n#else\n"
        "int CaptureBacktrace(void** frames, int capacity) { return backtrace(frames, capacity); }\n#endif\n\n"
        "void LogBacktrace() {\n  void* frames[kBacktraceFrames] = {};\n  const int count = CaptureBacktrace(frames, kBacktraceFrames);\n",
    )
    replace(
        "src/base/crash_posix.cpp",
        "[[nodiscard]] Result<void> InstallPlatform() {\n  void* primed = nullptr;\n  backtrace(&primed, 1);\n",
        "[[nodiscard]] Result<void> InstallPlatform() {\n  void* primed = nullptr;\n  CaptureBacktrace(&primed, 1);\n",
    )

    # bionic has no iconv. The Linux path already returns the source when no converter opens, which is
    # what the Android build does for every call: the debug text of Japanese titles stays in CP932.
    replace(
        "src/base/utf8_posix.cpp",
        "#include <iconv.h>\n",
        "#if REX_PLATFORM_ANDROID\n// bionic ships no iconv. See the note in Convert.\n#else\n#include <iconv.h>\n#endif\n",
    )
    replace(
        "src/base/utf8_posix.cpp",
        "bool IsInvalidConverter(iconv_t converter) {",
        "[[maybe_unused]] bool IsInvalidConverter(iconv_t converter) {",
    )
    replace(
        "src/base/utf8_posix.cpp",
        "size_t UTF8SequenceLength(u8 lead, size_t available) {",
        "[[maybe_unused]] size_t UTF8SequenceLength(u8 lead, size_t available) {",
    )
    replace(
        "src/base/utf8_posix.cpp",
        "  const iconv_t converter = iconv_open(to, from);\n",
        "#if REX_PLATFORM_ANDROID\n  // Without iconv the text passes through unchanged, as it does below when iconv_open fails.\n"
        "  static_cast<void>(to);\n  static_cast<void>(from);\n  static_cast<void>(utf8_source);\n"
        "  return std::string(source);\n#else\n  const iconv_t converter = iconv_open(to, from);\n",
    )
    replace(
        "src/base/utf8_posix.cpp",
        "  iconv_close(converter);\n  return result;\n}\n",
        "  iconv_close(converter);\n  return result;\n#endif\n}\n",
    )

    # bionic: pthread and dl live in libc, there is no librt, and there is no Iconv package.
    replace(
        "src/base/CMakeLists.txt",
        "elseif (UNIX)\n  target_link_libraries(rexbase PRIVATE pthread rt dl)\nendif ()\n",
        "elseif (ANDROID)\n  target_link_libraries(rexbase PRIVATE log)\nelseif (UNIX)\n  target_link_libraries(rexbase PRIVATE pthread rt dl)\nendif ()\n",
    )
    replace(
        "src/base/CMakeLists.txt",
        "  target_link_libraries(rexbase PRIVATE winmm ws2_32)\nelse ()\n  find_package(Iconv REQUIRED)\n  target_link_libraries(rexbase PUBLIC Iconv::Iconv)\nendif ()\n",
        "  target_link_libraries(rexbase PRIVATE winmm ws2_32)\nelseif (NOT ANDROID)\n  find_package(Iconv REQUIRED)\n  target_link_libraries(rexbase PUBLIC Iconv::Iconv)\nendif ()\n",
    )


def patch_cmake_android_platform():
    # Platform detection: Android is a CMAKE_SYSTEM_NAME of its own, so it never reached a branch.
    replace(
        "CMakeLists.txt",
        "elseif (UNIX AND NOT APPLE)\n  if (REX_TARGET_PROCESSOR MATCHES \"AMD64|x86_64\")\n    set(REX_PLATFORM \"linux-amd64\")",
        "elseif (ANDROID)\n  if (REX_TARGET_PROCESSOR MATCHES \"aarch64|ARM64|arm64\")\n    set(REX_PLATFORM \"android-arm64\")\n  else ()\n"
        "    message(FATAL_ERROR \"Unsupported Android architecture: ${REX_TARGET_PROCESSOR}\")\n  endif ()\n"
        "elseif (UNIX AND NOT APPLE)\n  if (REX_TARGET_PROCESSOR MATCHES \"AMD64|x86_64\")\n    set(REX_PLATFORM \"linux-amd64\")",
    )
    # Android 15+ devices may have 16 KiB pages: every ELF segment aligned for them, with a build id.
    replace(
        "CMakeLists.txt",
        "if (NOT WIN32)\n  # Position-independent code for all targets\n  set(CMAKE_POSITION_INDEPENDENT_CODE ON)\nendif ()\n",
        "if (NOT WIN32)\n  # Position-independent code for all targets\n  set(CMAKE_POSITION_INDEPENDENT_CODE ON)\nendif ()\n\n"
        "if (ANDROID)\n  add_link_options(-Wl,-z,max-page-size=16384 -Wl,--build-id=sha1)\nendif ()\n",
    )
    # The 0xE0000000 view offset: a cross build defaults to OFF; the option lets a 16 KiB page device build
    # turn it on.
    replace(
        "cmake/rexglue_physical_offset.cmake",
        'elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND _rex_offset_arm64)\n  set(_rex_offset_default OFF)\n',
        'elseif ((CMAKE_SYSTEM_NAME STREQUAL "Linux" OR ANDROID) AND _rex_offset_arm64)\n  set(_rex_offset_default OFF)\n',
    )
    # Android surfaces come from ANativeWindow through VK_KHR_android_surface; no X11 or Wayland there.
    replace(
        "src/gpu/CMakeLists.txt",
        "if (NOT WIN32 AND NOT APPLE)\n  find_package(PkgConfig REQUIRED)\n",
        "if (NOT WIN32 AND NOT APPLE AND NOT ANDROID)\n  find_package(PkgConfig REQUIRED)\n",
    )


def patch_android_surface_and_sdl_touch():
    replace(
        "include/rex/platform/native_window.h",
        "    kX11,     /**< window is an X11 Window id stored as an integer and display a Display pointer. */\n  };",
        "    kX11,     /**< window is an X11 Window id stored as an integer and display a Display pointer. */\n"
        "    kAndroid, /**< window is an ANativeWindow pointer, presented through VK_KHR_android_surface. */\n  };",
    )
    replace(
        "src/gpu/xenos/host/surface.h",
        "    kTypeIndexCAMetalLayer, /**< Presented via MoltenVK with VK_EXT_metal_surface. */\n  };",
        "    kTypeIndexCAMetalLayer, /**< Presented via MoltenVK with VK_EXT_metal_surface. */\n"
        "    kTypeIndexAndroidSurface, /**< An ANativeWindow through VK_KHR_android_surface. */\n  };",
    )
    replace(
        "src/gpu/xenos/host/surface.h",
        "    kTypeFlagCAMetalLayer = static_cast<TypeFlags>(1) << kTypeIndexCAMetalLayer,\n  };",
        "    kTypeFlagCAMetalLayer = static_cast<TypeFlags>(1) << kTypeIndexCAMetalLayer,\n"
        "    kTypeFlagAndroidSurface = static_cast<TypeFlags>(1) << kTypeIndexAndroidSurface,\n  };",
    )
    replace(
        "src/gpu/xenos/host/surface.h",
        "  void* GetHWND() const { return window_.window; }\n",
        "  void* GetHWND() const { return window_.window; }\n\n"
        "  /** The ANativeWindow pointer on Android. */\n  void* GetAndroidWindow() const { return window_.window; }\n",
    )
    replace(
        "src/gpu/xenos/host/surface.cpp",
        "    case NativeWindow::Type::kCocoa:\n      return kTypeIndexCAMetalLayer;\n",
        "    case NativeWindow::Type::kCocoa:\n      return kTypeIndexCAMetalLayer;\n"
        "    case NativeWindow::Type::kAndroid:\n      return kTypeIndexAndroidSurface;\n",
    )
    replace(
        "src/gpu/xenos/host/vulkan/vulkan_presenter.cpp",
        "#if REX_PLATFORM_GNU_LINUX\n#include <X11/Xlib-xcb.h>\n#endif\n",
        "#if REX_PLATFORM_GNU_LINUX\n#include <X11/Xlib-xcb.h>\n#endif\n"
        "#if REX_PLATFORM_ANDROID\n#include <android/native_window.h>\n#endif\n",
    )
    replace(
        "src/gpu/xenos/host/vulkan/vulkan_presenter.cpp",
        "#if REX_PLATFORM_WIN32\n  if (instance_extensions.ext_KHR_win32_surface) {\n    type_flags |= gpu::Surface::kTypeFlagWin32HWND;\n  }\n#endif\n",
        "#if REX_PLATFORM_ANDROID\n  if (instance_extensions.ext_KHR_android_surface) {\n    type_flags |= gpu::Surface::kTypeFlagAndroidSurface;\n  }\n#endif\n"
        "#if REX_PLATFORM_WIN32\n  if (instance_extensions.ext_KHR_win32_surface) {\n    type_flags |= gpu::Surface::kTypeFlagWin32HWND;\n  }\n#endif\n",
    )
    replace(
        "src/gpu/xenos/host/vulkan/vulkan_presenter.cpp",
        "#if REX_PLATFORM_WIN32\n      case gpu::Surface::kTypeIndexWin32HWND: {",
        "#if REX_PLATFORM_ANDROID\n      case gpu::Surface::kTypeIndexAndroidSurface: {\n"
        "        auto& android_surface = static_cast<const gpu::NativeSurface&>(new_surface);\n"
        "        VkAndroidSurfaceCreateInfoKHR surface_create_info;\n"
        "        surface_create_info.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;\n"
        "        surface_create_info.pNext = nullptr;\n        surface_create_info.flags = 0;\n"
        "        surface_create_info.window =\n"
        "            static_cast<ANativeWindow*>(android_surface.GetAndroidWindow());\n"
        "        vulkan_surface_create_result = ifn.vkCreateAndroidSurfaceKHR(\n"
        "            instance, &surface_create_info, nullptr, &paint_context_.vulkan_surface);\n      } break;\n#endif\n"
        "#if REX_PLATFORM_WIN32\n      case gpu::Surface::kTypeIndexWin32HWND: {",
    )
    # The SDL3 UI driver: the Android native window, and finger events as TouchEvents for the listeners.
    replace(
        "src/ui/sdl3/sdl3_ui_driver.cpp",
        "  NativeWindow result;\n  result.sdl = s.window;\n  const SDL_PropertiesID props = SDL_GetWindowProperties(s.window);\n",
        "  NativeWindow result;\n  result.sdl = s.window;\n  const SDL_PropertiesID props = SDL_GetWindowProperties(s.window);\n"
        "  if (void* native_window =\n          SDL_GetPointerProperty(props, SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr)) {\n"
        "    result.type = NativeWindow::Type::kAndroid;\n    result.window = native_window;\n    return result;\n  }\n",
    )
    replace(
        "src/ui/sdl3/sdl3_ui_driver.cpp",
        "  void Process(const SDL_Event& event) {\n    if (event.type == wakeup_event) {\n      return;\n    }\n",
        "  void HandleTouch(const SDL_Event& event) const {\n"
        "    TouchEvent::Action action = TouchEvent::Action::kMove;\n"
        "    switch (event.type) {\n      case SDL_EVENT_FINGER_DOWN:\n        action = TouchEvent::Action::kDown;\n        break;\n"
        "      case SDL_EVENT_FINGER_UP:\n        action = TouchEvent::Action::kUp;\n        break;\n"
        "      case SDL_EVENT_FINGER_CANCEL:\n        action = TouchEvent::Action::kCancel;\n        break;\n"
        "      default:\n        break;\n    }\n"
        "    int width = 0;\n    int height = 0;\n    if (window) {\n      SDL_GetWindowSize(window, &width, &height);\n    }\n"
        "    const f32 density = GetPixelDensity();\n"
        "    TouchEvent e(UIEvent::Type::kTouch, static_cast<u32>(event.tfinger.fingerID), action,\n"
        "                 std::trunc(event.tfinger.x * static_cast<f32>(width) * density),\n"
        "                 std::trunc(event.tfinger.y * static_cast<f32>(height) * density));\n"
        "    Deliver(e);\n  }\n\n"
        "  void Process(const SDL_Event& event) {\n    if (event.type == wakeup_event) {\n      return;\n    }\n",
    )
    replace(
        "src/ui/sdl3/sdl3_ui_driver.cpp",
        "      case SDL_EVENT_DROP_FILE:\n        if (event.drop.windowID == window_id) {\n",
        "      case SDL_EVENT_FINGER_DOWN:\n      case SDL_EVENT_FINGER_MOTION:\n      case SDL_EVENT_FINGER_UP:\n      case SDL_EVENT_FINGER_CANCEL:\n"
        "        if (event.tfinger.windowID == window_id) {\n          HandleTouch(event);\n        }\n        break;\n"
        "      case SDL_EVENT_DROP_FILE:\n        if (event.drop.windowID == window_id) {\n",
    )


def patch_ppc_unresolved_function_handler():
    replace(
        "include/rex/ppc/kernel_hook.h",
        "REX_PPC_API void SetKernelHooks(const KernelHooks* hooks);\n",
        "REX_PPC_API void SetKernelHooks(const KernelHooks* hooks);\n\n"
        "/**\n * A project's handler for an indirect call to a guest address that no recompiled function covers,\n"
        " * such as a leaf function that the function table of the image omits. It returns the host function\n"
        " * to run, or null when it has none.\n */\n"
        "using UnresolvedFunctionHandler = PPCFunc* (*)(u32 guest_address);\n\n"
        "/**\n * Sets the handler that ResolveFunction asks after the kernel hooks and before it returns the\n"
        " * trap function.\n *\n * @param handler The handler, null for none.\n */\n"
        "REX_PPC_API void SetUnresolvedFunctionHandler(UnresolvedFunctionHandler handler);\n",
    )
    replace(
        "src/ppc/kernel_hook.cpp",
        "std::atomic<const KernelHooks*> g_hooks{nullptr};\n",
        "std::atomic<const KernelHooks*> g_hooks{nullptr};\nstd::atomic<UnresolvedFunctionHandler> g_unresolved{nullptr};\n",
    )
    replace(
        "src/ppc/kernel_hook.cpp",
        "BoundThread GetBoundThread() {",
        "void SetUnresolvedFunctionHandler(UnresolvedFunctionHandler handler) {\n"
        "  g_unresolved.store(handler, std::memory_order_release);\n}\n\nBoundThread GetBoundThread() {",
    )
    replace(
        "src/ppc/kernel_hook.cpp",
        "    if (PPCFunc* func = hooks->resolve_function(guest_address)) {\n      return func;\n    }\n  }\n  return &InvalidFunctionTrap;\n",
        "    if (PPCFunc* func = hooks->resolve_function(guest_address)) {\n      return func;\n    }\n  }\n"
        "  if (UnresolvedFunctionHandler handler = g_unresolved.load(std::memory_order_acquire)) {\n"
        "    if (PPCFunc* func = handler(guest_address)) {\n      return func;\n    }\n  }\n  return &InvalidFunctionTrap;\n",
    )


def patch_android_module_dlopen():
    # An APK may keep its libraries inside the archive (extractNativeLibs=false). /proc/self/exe then
    # names "base.apk!/lib/arm64-v8a/libmain.so", which no plain path can join a sibling to. The
    # linker does find a bare soname in the application's library folder, so ask it by name.
    replace(
        "src/base/library_name.cpp",
        "  const std::filesystem::path found = rex::detail::FindLibraryFile(file_name, folders);\n"
        "  return Load(found.empty() ? folders.front() / file_name : found, mode);\n",
        "  const std::filesystem::path found = rex::detail::FindLibraryFile(file_name, folders);\n"
        "#if REX_PLATFORM_ANDROID\n"
        "  if (found.empty()) {\n"
        "    return Load(file_name, mode);\n"
        "  }\n"
        "#endif\n"
        "  return Load(found.empty() ? folders.front() / file_name : found, mode);\n",
    )


def patch_cross_compile_host_tool():
    # A cross build (the NDK) cannot run the rexglue codegen tool it builds for the target. Let the
    # project name a host executable with REXGLUE_HOST_TOOL instead of the in-tree target.
    replace(
        "cmake/rexglue_project.cmake",
        "  rexglue_add_codegen(\n    ${name}_codegen\n    MANIFEST \"${CMAKE_CURRENT_SOURCE_DIR}/${name}_manifest.toml\"\n"
        "    OUTPUT_DIR \"${CMAKE_CURRENT_SOURCE_DIR}/${_rexglue_project_OUTPUT_DIR}\"\n"
        "    WORKING_DIRECTORY \"${CMAKE_CURRENT_SOURCE_DIR}\"\n"
        "    TOOL $<TARGET_FILE:rex::rexglue> ${_rexglue_codegen_max_file_size}\n",
        "  if (CMAKE_CROSSCOMPILING)\n"
        "    if (NOT REXGLUE_HOST_TOOL)\n"
        "      # A project that builds without the codegen step (no title yet) never runs the tool.\n"
        "      message(WARNING \"A cross build cannot run the rexglue tool it builds for the target. Set \"\n"
        "                      \"REXGLUE_HOST_TOOL to a host rexglue executable before building a target \"\n"
        "                      \"that depends on codegen.\")\n"
        "    endif ()\n"
        "    set(_rexglue_codegen_tool \"${REXGLUE_HOST_TOOL}\")\n"
        "  else ()\n"
        "    set(_rexglue_codegen_tool \"$<TARGET_FILE:rex::rexglue>\")\n"
        "  endif ()\n"
        "  rexglue_add_codegen(\n    ${name}_codegen\n    MANIFEST \"${CMAKE_CURRENT_SOURCE_DIR}/${name}_manifest.toml\"\n"
        "    OUTPUT_DIR \"${CMAKE_CURRENT_SOURCE_DIR}/${_rexglue_project_OUTPUT_DIR}\"\n"
        "    WORKING_DIRECTORY \"${CMAKE_CURRENT_SOURCE_DIR}\"\n"
        "    TOOL ${_rexglue_codegen_tool} ${_rexglue_codegen_max_file_size}\n",
    )


if __name__ == "__main__":
    globals()[sys.argv[1]]()
