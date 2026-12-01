// Runtime guest-memory sampler that inspects Spider-Man: Web of Shadows global singletons
// safely via rex::kernel::GuestMemory to classify the active UI phase (Start Screen, Menu,
// Cutscene/Movie, or Gameplay).

#pragma once

#include "hooks/game_state_model.h"

namespace rex::kernel {
class GuestMemory;
}

namespace wos::hooks {

/** Samples all verified guest state addresses from the supplied memory view. */
GuestSnapshot SampleGuestSnapshot(const rex::kernel::GuestMemory& memory) noexcept;

/** Refreshes the cached snapshot from REX_GUEST_MEMORY() if a title is active. */
void RefreshProcessGameState() noexcept;

/** Clears cached state (call when unloading or shutting down the title). */
void ResetProcessGameState() noexcept;

/** Latest cached UI mode derived from guest memory. */
GameUiMode CurrentGameUiMode() noexcept;

/** Latest cached guest snapshot (used for UIMainMenu hit-testing and menu navigation). */
GuestSnapshot CurrentGuestSnapshot() noexcept;

}  // namespace wos::hooks
