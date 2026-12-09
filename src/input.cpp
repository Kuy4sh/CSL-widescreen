// Mouse coordinate translation. See input.h.
#include <windows.h>
#include <windowsx.h>

#include <stddef.h>

#include "crt.h"
#include "ddraw_emu.h"
#include "input.h"
#include "log.h"

namespace csl {
namespace {

struct Mapping {
    HWND window = nullptr;
    RECT image = {};  // where the game image is drawn, in client coordinates
    LONG gameWidth = 0;
    LONG gameHeight = 0;
};

Mapping g_mapping;
volatile LONG g_screenWidth = 0;   // emulated display mode, 0 until SetDisplayMode
volatile LONG g_screenHeight = 0;

using GetCursorPosFn = BOOL(WINAPI*)(LPPOINT);
using SetCursorPosFn = BOOL(WINAPI*)(int, int);
using EnumDisplaySettingsAFn = BOOL(WINAPI*)(LPCSTR, DWORD, DEVMODEA*);
EnumDisplaySettingsAFn g_originalEnumDisplaySettingsA = nullptr;
GetCursorPosFn g_originalGetCursorPos = nullptr;
SetCursorPosFn g_originalSetCursorPos = nullptr;
bool g_importsHooked = false;

HWND g_subclassedWindow = nullptr;
WNDPROC g_originalWindowProc = nullptr;

// Every conversion works on a local copy of the mapping, so a concurrent
// update can never produce a zero-sized image rectangle mid-calculation.
bool IsUsable(const Mapping& m) {
    return m.window && m.gameWidth > 0 && m.gameHeight > 0 && m.image.right > m.image.left &&
           m.image.bottom > m.image.top;
}

LONG Clamp(LONG value, LONG low, LONG high) { return value < low ? low : (value > high ? high : value); }

// Window client pixel -> game pixel (clamped to the game area).
POINT ClientToGame(const Mapping& m, POINT client) {
    const LONG iw = m.image.right - m.image.left;
    const LONG ih = m.image.bottom - m.image.top;
    POINT game;
    game.x = static_cast<LONG>((static_cast<LONGLONG>(client.x - m.image.left) * m.gameWidth) / iw);
    game.y = static_cast<LONG>((static_cast<LONGLONG>(client.y - m.image.top) * m.gameHeight) / ih);
    game.x = Clamp(game.x, 0, m.gameWidth - 1);
    game.y = Clamp(game.y, 0, m.gameHeight - 1);
    return game;
}

// Game pixel -> window client pixel (centre of the scaled game pixel).
POINT GameToClient(const Mapping& m, POINT game) {
    const LONG iw = m.image.right - m.image.left;
    const LONG ih = m.image.bottom - m.image.top;
    POINT client;
    client.x = m.image.left + static_cast<LONG>(((2LL * game.x + 1) * iw) / (2LL * m.gameWidth));
    client.y = m.image.top + static_cast<LONG>(((2LL * game.y + 1) * ih) / (2LL * m.gameHeight));
    return client;
}

// The game marks a resolution as selectable only if EnumDisplaySettingsA lists
// it at 8 bpp (0x0040359A, 0x00452EE3). Modern displays have no 8 bpp modes, so
// list the emulated modes instead. Current/registry settings pass through.
BOOL WINAPI HookedEnumDisplaySettingsA(LPCSTR device, DWORD modeNum, DEVMODEA* mode) {
    if (device || !mode || modeNum == ENUM_CURRENT_SETTINGS || modeNum == ENUM_REGISTRY_SETTINGS) {
        return g_originalEnumDisplaySettingsA(device, modeNum, mode);
    }
    DWORD width = 0, height = 0, refresh = 0;
    if (!GetEmulatedMode(modeNum, &width, &height, &refresh)) return FALSE;
    // Only fields inside the caller's dmSize are written (the game passes 0x94).
    if (mode->dmSize < offsetof(DEVMODEA, dmDisplayFrequency) + sizeof(mode->dmDisplayFrequency)) {
        return g_originalEnumDisplaySettingsA(device, modeNum, mode);
    }
    mode->dmFields = DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
    mode->dmBitsPerPel = 8;
    mode->dmPelsWidth = width;
    mode->dmPelsHeight = height;
    mode->dmDisplayFrequency = refresh;
    return TRUE;
}

BOOL WINAPI HookedGetCursorPos(LPPOINT point) {
    if (!g_originalGetCursorPos(point)) return FALSE;
    const Mapping m = g_mapping;
    if (!IsUsable(m) || !point) return TRUE;
    POINT client = *point;
    if (!ScreenToClient(m.window, &client)) return TRUE;
    *point = ClientToGame(m, client);
    return TRUE;
}

BOOL WINAPI HookedSetCursorPos(int x, int y) {
    const Mapping m = g_mapping;
    if (!IsUsable(m)) return g_originalSetCursorPos(x, y);

    // If the real cursor already lies inside the requested game pixel, leave it
    // where it is: warping to the pixel centre would lose sub-pixel movement.
    POINT current;
    if (g_originalGetCursorPos(&current)) {
        POINT client = current;
        if (ScreenToClient(m.window, &client)) {
            const POINT game = ClientToGame(m, client);
            if (game.x == x && game.y == y) return TRUE;
        }
    }
    POINT screen = GameToClient(m, POINT{x, y});
    if (!ClientToScreen(m.window, &screen)) return g_originalSetCursorPos(x, y);
    return g_originalSetCursorPos(screen.x, screen.y);
}

// Mouse messages carry client coordinates; the game expects game pixels.
// Wheel messages carry screen coordinates and are left unchanged.
LRESULT CALLBACK GameWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    // The game takes its screen size from WM_SIZE (0x00407422) and copies that
    // much from its 8 bpp buffer; report the emulated mode, not the window size.
    if (message == WM_SIZE && wParam != SIZE_MINIMIZED) {
        const LONG w = g_screenWidth;
        const LONG h = g_screenHeight;
        if (w > 0 && h > 0) lParam = MAKELPARAM(static_cast<WORD>(w), static_cast<WORD>(h));
    }
    // Leaving the game (Alt+Tab) closes the CRT menu.
    if (message == WM_ACTIVATEAPP && !wParam && CrtMenuDeactivate()) RepaintEmulatedScreen();
    // Ctrl+F11 opens the CRT menu; clicks and the wheel on it do not reach the game.
    if (message >= WM_KEYFIRST && message <= WM_KEYLAST) {
        bool repaint = false;
        if (CrtMenuHandleKey(message, wParam, lParam, &repaint)) {
            if (repaint) RepaintEmulatedScreen();
            return 0;
        }
    }
    if (message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) {
        bool repaint = false;
        const bool taken = CrtMenuHandleMouse(window, message, wParam, lParam, &repaint);
        if (repaint) RepaintEmulatedScreen();
        if (taken) return 0;
        // The game never saw the press of a click the menu took.
        if (message == WM_MOUSEMOVE && CrtMenuHoldsButton()) wParam &= ~static_cast<WPARAM>(MK_LBUTTON);
    }
    if (message >= WM_MOUSEFIRST && message <= WM_MOUSELAST && message != WM_MOUSEWHEEL &&
        message != WM_MOUSEHWHEEL) {
        const Mapping m = g_mapping;
        if (IsUsable(m) && window == m.window) {
            const POINT game = ClientToGame(m, POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            lParam = MAKELPARAM(game.x, game.y);
        }
    }
    return CallWindowProcA(g_originalWindowProc, window, message, wParam, lParam);
}

// Finds the import address table slot of dll!function in the given module.
void** FindImportSlot(HMODULE module, const char* dll, const char* function) {
    auto base = reinterpret_cast<BYTE*>(module);
    auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!directory.VirtualAddress) return nullptr;
    for (auto d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress); d->Name; ++d) {
        if (lstrcmpiA(reinterpret_cast<const char*>(base + d->Name), dll) != 0) continue;
        if (!d->OriginalFirstThunk) continue;  // no import names to match
        auto names = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + d->OriginalFirstThunk);
        auto slots = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + d->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL32(names->u1.Ordinal)) continue;
            auto byName = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (lstrcmpA(reinterpret_cast<const char*>(byName->Name), function) == 0) {
                return reinterpret_cast<void**>(&slots->u1.Function);
            }
        }
    }
    return nullptr;
}

// Replaces one import slot; the previous value is returned in original.
bool ReplaceImport(void** slot, void* replacement, void** original) {
    DWORD oldProtect = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProtect)) return false;
    *original = *slot;
    *slot = replacement;
    DWORD ignored = 0;
    VirtualProtect(slot, sizeof(void*), oldProtect, &ignored);
    return true;
}

void HookImport(const char* function, void* replacement, void** original) {
    void** slot = FindImportSlot(GetModuleHandleW(nullptr), "USER32.dll", function);
    if (!slot) {
        Log("input: %s import not found, not translated", function);
        return;
    }
    const bool ok = ReplaceImport(slot, replacement, original);
    Log("input: %s import at 0x%08lX %s", function, static_cast<unsigned long>(reinterpret_cast<ULONG_PTR>(slot)),
        ok ? "redirected" : "could not be redirected");
}

}  // namespace

void InstallInputHooks(HWND gameWindow) {
    if (!g_importsHooked) {
        g_importsHooked = true;
        void* original = nullptr;
        HookImport("GetCursorPos", reinterpret_cast<void*>(&HookedGetCursorPos), &original);
        g_originalGetCursorPos = original ? reinterpret_cast<GetCursorPosFn>(original) : &GetCursorPos;
        original = nullptr;
        HookImport("SetCursorPos", reinterpret_cast<void*>(&HookedSetCursorPos), &original);
        g_originalSetCursorPos = original ? reinterpret_cast<SetCursorPosFn>(original) : &SetCursorPos;
        original = nullptr;
        HookImport("EnumDisplaySettingsA", reinterpret_cast<void*>(&HookedEnumDisplaySettingsA), &original);
        g_originalEnumDisplaySettingsA =
            original ? reinterpret_cast<EnumDisplaySettingsAFn>(original) : &EnumDisplaySettingsA;
    }
    // Only the first game window is subclassed (the game uses a single window).
    // A second window keeps its own procedure; its mouse messages stay untranslated.
    if (!gameWindow || gameWindow == g_subclassedWindow || !IsWindow(gameWindow)) return;
    if (g_subclassedWindow) {
        Log("input: another game window appeared; its mouse messages are not translated");
        return;
    }
    const LONG_PTR current = GetWindowLongPtrA(gameWindow, GWLP_WNDPROC);
    if (current == reinterpret_cast<LONG_PTR>(&GameWindowProc)) return;
    WNDPROC previous = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrA(gameWindow, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&GameWindowProc)));
    if (previous) {
        g_originalWindowProc = previous;
        g_subclassedWindow = gameWindow;
        Log("input: game window subclassed");
    }
}

void SetEmulatedScreenSize(LONG width, LONG height) {
    g_screenWidth = width;
    g_screenHeight = height;
}

void UpdateInputMapping(HWND window, const RECT& imageRect, LONG gameWidth, LONG gameHeight) {
    if (g_mapping.window != window || !EqualRect(&g_mapping.image, &imageRect) ||
        g_mapping.gameWidth != gameWidth || g_mapping.gameHeight != gameHeight) {
        Log("input: game %ldx%ld shown at (%ld,%ld)-(%ld,%ld)", gameWidth, gameHeight, imageRect.left,
            imageRect.top, imageRect.right, imageRect.bottom);
    }
    g_mapping.window = window;
    g_mapping.image = imageRect;
    g_mapping.gameWidth = gameWidth;
    g_mapping.gameHeight = gameHeight;
}

}  // namespace csl
