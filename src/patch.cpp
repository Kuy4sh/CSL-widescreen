// Verified in-memory code patches. See patch.h.
#include <windows.h>
#include <cstring>

#include "patch.h"

namespace csl {

PatchResult ApplyPatch(const BytePatch& patch) {
    void* target = reinterpret_cast<void*>(patch.address);

    if (std::memcmp(target, patch.patched, patch.length) == 0) return PatchResult::AlreadyApplied;
    if (std::memcmp(target, patch.original, patch.length) != 0) return PatchResult::Mismatch;

    // Patches are written while the game is still loading (before any game code
    // runs), so the page only needs to be writable, never writable + executable.
    DWORD oldProtect = 0;
    if (!VirtualProtect(target, patch.length, PAGE_READWRITE, &oldProtect)) {
        return PatchResult::ProtectFailed;
    }
    std::memcpy(target, patch.patched, patch.length);
    DWORD ignored = 0;
    const bool restored = VirtualProtect(target, patch.length, oldProtect, &ignored) != 0;
    FlushInstructionCache(GetCurrentProcess(), target, patch.length);
    return restored ? PatchResult::Applied : PatchResult::AppliedProtectNotRestored;
}

const char* PatchResultText(PatchResult result) {
    switch (result) {
        case PatchResult::Applied: return "applied";
        case PatchResult::AppliedProtectNotRestored: return "applied (page protection not restored)";
        case PatchResult::AlreadyApplied: return "already applied";
        case PatchResult::Mismatch: return "skipped (unexpected bytes)";
        case PatchResult::ProtectFailed: return "skipped (VirtualProtect failed)";
    }
    return "unknown";
}

}  // namespace csl
