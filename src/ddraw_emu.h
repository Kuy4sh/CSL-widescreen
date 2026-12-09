// Built-in DirectDraw 7 emulation for an 8-bit palettized fullscreen game.
// The game believes it owns an exclusive 8 bpp display. Every surface is kept in
// system memory as an 8 bpp DIB section; the primary surface is converted with
// its palette and drawn into the game window by GDI. The real display mode is
// never changed, so the desktop resolution and refresh rate stay in use.
#pragma once
#include <windows.h>

namespace csl {

// Creates the emulated IDirectDraw7 object (reference count 1).
HRESULT CreateEmulatedDirectDraw(void** directDraw);

// The 8 bpp display modes the emulation offers, index 0 upwards; false past the end.
bool GetEmulatedMode(DWORD index, DWORD* width, DWORD* height, DWORD* refreshRate);

// Draws the current game image again (e.g. after the CRT menu changed).
// Call only from the game window's thread.
void RepaintEmulatedScreen();

}  // namespace csl
