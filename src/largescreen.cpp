// Larger screen-update grid. See largescreen.h.
#include <windows.h>
#include <cstdint>
#include <cstring>

#include "largescreen.h"
#include "log.h"
#include "patch.h"

namespace csl {
namespace {

constexpr int kCellWidth = 64;
constexpr int kCellHeight = 8;
constexpr int kColumns = kLargeMaxWidth / kCellWidth;   // 60 (original 25)
constexpr int kRows = kLargeMaxHeight / kCellHeight;    // 270 (original 150)
constexpr int kGridBytes = kColumns * kRows;            // 16200, a multiple of 4
static_assert(kGridBytes % 4 == 0, "the clear loop writes whole dwords");
static_assert(kColumns <= 0x7F, "the stride is an 8-bit signed immediate");

// The marking code (0x00405800) clips to x <= width and y <= height and counts
// cells inclusively, so it can mark row kRows and column kColumns (one past the
// screen). The clear (rep stosd + one stosw) writes 2 bytes past its count.
// Size for both: (kRows + 1) full rows plus one cell, plus spare room.
alignas(16) std::uint8_t g_grid[(kRows + 1) * kColumns + kColumns + 16];

struct Site {
    const char* name;
    std::uintptr_t address;
    std::uint8_t original[8];
    std::uint8_t patched[8];
    std::size_t length;
};

void Put32(std::uint8_t* out, std::uint32_t value) { std::memcpy(out, &value, sizeof(value)); }

}  // namespace

bool ApplyLargeScreenPatches() {
    const std::uint32_t grid = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(g_grid));
    const std::uint8_t c = static_cast<std::uint8_t>(kColumns);
    const std::uint32_t clearDwords = kGridBytes / 4;

    Site sites[] = {
        // Grid base address (imm32 0x010C0E40), every reference in the image.
        {"grid ref 0x004058C7", 0x004058C7, {0x40, 0x0E, 0x0C, 0x01}, {}, 4},
        {"grid ref 0x00405964", 0x00405964, {0x40, 0x0E, 0x0C, 0x01}, {}, 4},
        {"grid ref 0x00405A23", 0x00405A23, {0x40, 0x0E, 0x0C, 0x01}, {}, 4},
        {"grid ref 0x00405AF7", 0x00405AF7, {0x40, 0x0E, 0x0C, 0x01}, {}, 4},
        {"grid ref 0x00405CB9", 0x00405CB9, {0x40, 0x0E, 0x0C, 0x01}, {}, 4},
        {"grid ref 0x00405E16", 0x00405E16, {0x40, 0x0E, 0x0C, 0x01}, {}, 4},
        {"grid ref 0x0040602B", 0x0040602B, {0x40, 0x0E, 0x0C, 0x01}, {}, 4},
        {"grid ref 0x004060D5", 0x004060D5, {0x40, 0x0E, 0x0C, 0x01}, {}, 4},
        // Row stride 25 -> 60.
        {"stride imul", 0x0040589A, {0x6B, 0xF6, 0x19}, {0x6B, 0xF6, c}, 3},
        {"stride push", 0x004058AC, {0x6A, 0x19}, {0x6A, c}, 2},
        {"stride 0x00405A81", 0x00405A81, {0x83, 0xC7, 0x19}, {0x83, 0xC7, c}, 3},
        {"stride 0x00405AB1", 0x00405AB1, {0x83, 0xC7, 0x19}, {0x83, 0xC7, c}, 3},
        {"stride 0x00405EA6", 0x00405EA6, {0x83, 0xC2, 0x19}, {0x83, 0xC2, c}, 3},
        {"stride 0x00405F28", 0x00405F28, {0x83, 0xC2, 0x19}, {0x83, 0xC2, c}, 3},
        {"stride 0x0040611B", 0x0040611B, {0x83, 0xC7, 0x19}, {0x83, 0xC7, c}, 3},
        {"stride 0x00406155", 0x00406155, {0x83, 0xC7, 0x19}, {0x83, 0xC7, c}, 3},
        // Grid clear: mov ecx, dword count.
        {"grid clear size", 0x0040595C, {0xB9, 0xA9, 0x03, 0x00, 0x00}, {0xB9}, 5},
        // Loops that walk a whole grid row as 1600 pixels / 64 (implicit stride).
        {"row width 0x00405B2B", 0x00405B2B, {0xBF, 0x40, 0x06, 0x00, 0x00}, {0xBF}, 5},
        {"row width 0x00405D2E", 0x00405D2E, {0xB9, 0x40, 0x06, 0x00, 0x00}, {0xB9}, 5},
        {"row width 0x00405DB9", 0x00405DB9, {0x81, 0x7D, 0xFC, 0x40, 0x06, 0x00, 0x00}, {0x81, 0x7D, 0xFC}, 7},
        {"row width 0x00406045", 0x00406045, {0xBF, 0x40, 0x06, 0x00, 0x00}, {0xBF}, 5},
        // Mode setter clamps width/height to 1600x1200.
        {"mode max width", 0x00405786, {0xB8, 0x40, 0x06, 0x00, 0x00}, {0xB8}, 5},
        {"mode max height", 0x00405791, {0xB8, 0xB0, 0x04, 0x00, 0x00}, {0xB8}, 5},
        // Resolution menu filter (cmp ax,1600 / cmp dx,1200).
        {"menu max width", 0x004C2521, {0x66, 0x3D, 0x40, 0x06}, {0x66, 0x3D}, 4},
        {"menu max height", 0x004C252E, {0x66, 0x81, 0xFA, 0xB0, 0x04}, {0x66, 0x81, 0xFA}, 5},
    };

    // Fill in the replacement values.
    for (int i = 0; i < 8; ++i) Put32(sites[i].patched, grid);
    for (Site& s : sites) {
        if (s.address == 0x0040595C) Put32(s.patched + 1, clearDwords);
        if (s.address == 0x00405B2B || s.address == 0x00405D2E || s.address == 0x00406045 ||
            s.address == 0x00405786) {
            Put32(s.patched + 1, static_cast<std::uint32_t>(kColumns * kCellWidth));
        }
        if (s.address == 0x00405DB9) Put32(s.patched + 3, static_cast<std::uint32_t>(kColumns * kCellWidth));
        if (s.address == 0x00405791) Put32(s.patched + 1, static_cast<std::uint32_t>(kLargeMaxHeight));
        if (s.address == 0x004C2521) {
            s.patched[2] = static_cast<std::uint8_t>(kLargeMaxWidth & 0xFF);
            s.patched[3] = static_cast<std::uint8_t>(kLargeMaxWidth >> 8);
        }
        if (s.address == 0x004C252E) {
            s.patched[3] = static_cast<std::uint8_t>(kLargeMaxHeight & 0xFF);
            s.patched[4] = static_cast<std::uint8_t>(kLargeMaxHeight >> 8);
        }
    }

    // Verify every site before touching any of them.
    for (const Site& s : sites) {
        if (std::memcmp(reinterpret_cast<const void*>(s.address), s.original, s.length) != 0) {
            Log("large screen: %s has unexpected bytes, nothing patched (max 1600x1200)", s.name);
            return false;
        }
    }

    // The sites only work together: if one cannot be written, undo the others.
    std::size_t applied = 0;
    const std::size_t count = sizeof(sites) / sizeof(sites[0]);
    for (; applied < count; ++applied) {
        const Site& s = sites[applied];
        const BytePatch patch = {s.name, s.address, s.original, s.patched, s.length};
        const PatchResult result = ApplyPatch(patch);
        if (result == PatchResult::Applied) continue;
        // A code page left without execute permission would crash under DEP,
        // so a failed protection restore counts as a failure and is undone too.
        if (result == PatchResult::AppliedProtectNotRestored) ++applied;
        Log("large screen: %s %s, undoing the patches (max 1600x1200)", s.name, PatchResultText(result));
        while (applied > 0) {
            const Site& u = sites[--applied];
            const BytePatch undo = {u.name, u.address, u.patched, u.original, u.length};
            const PatchResult undone = ApplyPatch(undo);
            if (undone != PatchResult::Applied) Log("large screen: undo %s %s", u.name, PatchResultText(undone));
            // .text is execute-read; make sure no undone page stays non-executable.
            DWORD previous = 0;
            VirtualProtect(reinterpret_cast<void*>(u.address), u.length, PAGE_EXECUTE_READ, &previous);
        }
        return false;
    }
    Log("large screen: %u patches applied, grid %dx%d at 0x%08lX (max %ldx%ld)",
        static_cast<unsigned>(count), kColumns, kRows, static_cast<unsigned long>(grid),
        kLargeMaxWidth, kLargeMaxHeight);
    return true;
}

}  // namespace csl
