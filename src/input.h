// Mouse coordinate translation for the scaled borderless window.
// The game reads and sets the cursor in screen pixels, assuming the screen is
// its own resolution (exclusive fullscreen). When the emulated display mode is
// scaled into the window, the cursor APIs and mouse messages are translated
// between window pixels and game pixels.
#pragma once
#include <windows.h>

namespace csl {

// Redirects GetCursorPos/SetCursorPos imported by the game executable and
// subclasses the game window. Safe to call more than once.
void InstallInputHooks(HWND gameWindow);

// Called by the presenter whenever the image placement changes.
// imageRect is in client coordinates of the window; gameWidth/gameHeight is
// the emulated display mode.
// Called by SetDisplayMode: the screen size the game must see in WM_SIZE,
// independent of whether the window can currently be measured.
void SetEmulatedScreenSize(LONG width, LONG height);

void UpdateInputMapping(HWND window, const RECT& imageRect, LONG gameWidth, LONG gameHeight);

}  // namespace csl
