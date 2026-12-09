// Optional CRT monitor filter (scanlines, aperture grille mask, vignette).
// Applied by the presenter to the scaled image; the game itself is unchanged.
#pragma once
#include <windows.h>

namespace csl {

struct CrtSettings {
    bool enabled = false;
    int scanlines = 15;   // 0-100: darkness of the gap between scanlines
    int mask = 4;         // 0-100: strength of the red/green/blue column mask
    int vignette = 15;    // 0-100: darkening towards the corners
    int scanSize = 0;     // 0 = automatic, 1-3 = fixed (larger = wider or more spaced lines)
};

// Limits used by the ini reader and the menu.
constexpr int kCrtMaxAmount = 100;
constexpr int kCrtMaxScanSize = 3;

void CrtConfigure(const CrtSettings& settings);
bool CrtEnabled();
// Current settings (enabled = filter on now) and runtime change from the menu.
CrtSettings CrtGetSettings();
void CrtSetSettings(const CrtSettings& settings);

// Draws the 8 bpp image (sw x sh, palette of 256 colors) scaled to dw x dh into a
// top-down 32 bpp buffer (pitch in bytes, 0x00RRGGBB per pixel).
void CrtRender(const BYTE* source, int sourcePitch, int sw, int sh, const RGBQUAD* palette, int dw, int dh,
               BYTE* dest, int destPitch);

// ---- In-game menu (crt_menu.cpp): Ctrl+F11 opens and closes it, the mouse
// changes the values (the game reads keys through DirectInput as well).

// Where the menu saves the [CRT] section when it closes (copied).
void CrtMenuSetIniPath(const wchar_t* path);
bool CrtMenuOpen();
// Closes the menu and saves (no-op when closed).
void CrtMenuClose();
// The game window lost the focus: closes the menu, forgets a held click.
// Returns true when the menu was open (image must be drawn again).
bool CrtMenuDeactivate();
// True while a left click taken by the menu is held (its moves must not look
// like a drag to the game).
bool CrtMenuHoldsButton();
// Called by the game window procedure for keyboard and mouse messages (mouse in
// client coordinates, before any translation). Returns true when the message
// belongs to the menu and must not reach the game; *repaint is set when the
// image has to be drawn again.
bool CrtMenuHandleKey(UINT message, WPARAM key, LPARAM lParam, bool* repaint);
bool CrtMenuHandleMouse(HWND window, UINT message, WPARAM wParam, LPARAM lParam, bool* repaint);
// Draws the menu into the 32 bpp top-down image (dc has it selected); the
// image is shown at originX/originY of the window client area.
void CrtMenuDraw(HDC dc, BYTE* bits, int width, int height, int pitch, int originX, int originY);

}  // namespace csl
