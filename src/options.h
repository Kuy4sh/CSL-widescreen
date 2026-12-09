// Runtime options read from csl-widescreen.ini at startup (see main.cpp).
#pragma once

namespace csl {

struct Options {
    // true: the game gets the built-in DirectDraw emulation (borderless window,
    // desktop resolution and refresh rate). false: calls go to the system ddraw.dll.
    bool emulateDirectDraw = false;
};

extern Options g_options;

}  // namespace csl
