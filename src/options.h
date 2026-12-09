// Runtime options read from csl-widescreen.ini at startup (see main.cpp).
#pragma once

namespace csl {

struct Options {
    // true: the game gets the built-in DirectDraw emulation (borderless window,
    // desktop resolution and refresh rate). false: calls go to the system ddraw.dll.
    bool emulateDirectDraw = false;
    // Largest screen the game can draw: 1600x1200 unless the large screen
    // patches (largescreen.cpp) were applied.
    long maxWidth = 1600;
    long maxHeight = 1200;
};

// CRT filter settings live in crt.h (CrtConfigure).

extern Options g_options;

}  // namespace csl
