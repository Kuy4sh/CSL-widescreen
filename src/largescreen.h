// Raises the game's maximum screen size from 1600x1200 to 3840x2160.
// The game tracks screen updates in a fixed 25 x 150 grid of 64 x 8 pixel
// cells (0x010C0E40). The patches move it to a larger grid owned by this DLL,
// widen its row stride to 60 cells and lift the 1600x1200 limits of the mode
// setter and the resolution menu. All sites are verified first; if any of
// them differs, nothing is patched.
#pragma once

namespace csl {

constexpr long kOriginalMaxWidth = 1600;
constexpr long kOriginalMaxHeight = 1200;
constexpr long kLargeMaxWidth = 3840;
constexpr long kLargeMaxHeight = 2160;

// Must run before any game code (from DllMain of the statically imported DLL).
// Returns true if every patch was applied.
bool ApplyLargeScreenPatches();

}  // namespace csl
