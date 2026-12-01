// Handler for indirect calls to guest addresses that no recompiled function covers.
//
// The Windows recompilation this port follows met such calls in Web of Shadows: leaf functions
// that the executable's function table omits, reached only through pointers. It answered with a
// small PowerPC interpreter (references/REFERENCE_ANALYSIS.md). This port does not carry an
// interpreter: the SDK's codegen finds functions from .pdata, discovery and the manifest's
// [entrypoint.functions] table, so the right fix for a missed function is a manifest entry, which
// the handler's log makes possible by naming the address. Until the executable is available to
// run codegen on, the set of missed functions is unknown (PORT_PROGRESS.md, task WOS-HOOK-02).
//
// SDK patch 0004 adds rex::ppc::SetUnresolvedFunctionHandler; the handler returns null, so the
// SDK's trap function runs and stops the thread with its own diagnostic.

#include <mutex>
#include <unordered_set>

#include <rex/logging/log_category.h>
#include <rex/ppc/kernel_hook.h>
#include <rex/ppc/recompiled_code.h>
#include <rex/types.h>

#include "hooks/hooks.h"

namespace wos::hooks {

namespace {

std::mutex g_seen_mutex;
std::unordered_set<rex::u32> g_seen;

rex::PPCFunc* ResolveUnresolved(rex::u32 guest_address) {
  bool first = false;
  {
    std::lock_guard lock(g_seen_mutex);
    first = g_seen.insert(guest_address).second;
  }
  if (first) {
    REXLOG_ERROR(
        "wos: indirect call to guest address 0x{:08X} reaches no recompiled function. If this repeats, "
        "declare it: [entrypoint.functions] 0x{:08X} = {{ size = <bytes> }} in wos_manifest.toml, "
        "then run codegen again.",
        guest_address, guest_address);
  }
  return nullptr;
}

}  // namespace

void Install(rex::kernel::TitleRuntime& title) {
  REXLOG_INFO("wos: runtime hooks for title {:08X}", title.GetTitleID());
  rex::ppc::SetUnresolvedFunctionHandler(&ResolveUnresolved);
}

void Remove() { rex::ppc::SetUnresolvedFunctionHandler(nullptr); }

}  // namespace wos::hooks
