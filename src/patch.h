// Verified in-memory code patches for the running game process.
// A patch is written only when the target bytes exactly match the expected
// original bytes; otherwise it is skipped and the game runs unmodified.
#pragma once
#include <cstddef>
#include <cstdint>

namespace csl {

struct BytePatch {
    const char* name;            // short description for the log
    std::uintptr_t address;      // absolute address in the game image
    const std::uint8_t* original;  // bytes expected at address before patching
    const std::uint8_t* patched;   // bytes to write (same length as original)
    std::size_t length;
};

enum class PatchResult { Applied, AppliedProtectNotRestored, AlreadyApplied, Mismatch, ProtectFailed };

PatchResult ApplyPatch(const BytePatch& patch);

const char* PatchResultText(PatchResult result);

}  // namespace csl
