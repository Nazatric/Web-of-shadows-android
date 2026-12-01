// The host entry point.
//
// Windows and Linux: REX_TITLE_APP_MAIN defines wWinMain / main and hands the steps to RunApp,
// which calls them in the order the SDK documents.
//
// Android: SDL's Java activity loads libmain.so and calls SDL_main on the thread it creates.
// SDL_main.h renames the main() that REX_DETAIL_ENTRY_POINTS defines to SDL_main, so the same
// macro serves both. RunApp first calls the two AndroidInitialize functions the SDK exports
// (rex::memory: ASharedMemory from libandroid.so; rex::platform: pthread_getname_np from
// libc.so), which its memory and thread code use from API 26. The window comes from SDL; SDK
// patch 0003 hands its ANativeWindow to the Vulkan presenter.

#include <rex/app/title_app.h>
#include <rex/cli.h>
#include <rex/memory/virtual_memory.h>
#include <rex/platform/thread.h>
#include <rex/result.h>

#include "generated/wos/wos_init.h"

#include "wos/port.h"

#if defined(__ANDROID__)
#include <SDL3/SDL_main.h>
#endif

namespace {

class WoSApp final : public rex::app::TitleApp {
 public:
  WoSApp() : TitleApp(WOS_GAME_TITLE, kPPCImageConfig) {}

 protected:
  [[nodiscard]] rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    return port_.Configure(settings);
  }
  std::span<const rex::CLIAction> GetActions() const override { return port_.Actions(); }
  [[nodiscard]] rex::Result<void> OnAction(const rex::CLIActionHit& hit) override {
    return port_.Action(hit);
  }
  void OnRegisterModules(std::vector<rex::IModule*>& modules) override {
    port_.RegisterModules(modules);
  }
  [[nodiscard]] rex::Result<void> OnInit() override {
    rex::ui::IUISystem* ui = FindUI();
    return ui ? port_.Init(*ui) : rex::Ok();
  }
  [[nodiscard]] rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    return port_.TitleLaunch(title);
  }
  void OnShutdown() override { port_.Shutdown(); }

 private:
  wos::Port port_;
};

int RunApp(WoSApp& app, const rex::CLIArgList& args) {
#if defined(__ANDROID__)
  // Before any guest memory map or thread: both load the API 26 entry points the SDK dlsym's.
  rex::memory::AndroidInitialize();
  rex::platform::AndroidInitialize();
#endif
  int exit_code = 1;
  if (app.Init(args) && app.LaunchTitle()) {
    app.Run();
  }
  exit_code = app.Shutdown();
#if defined(__ANDROID__)
  rex::platform::AndroidShutdown();
  rex::memory::AndroidShutdown();
#endif
  return exit_code;
}

}  // namespace

REX_TITLE_APP_MAIN(WoSApp, RunApp)
