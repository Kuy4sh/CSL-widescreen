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
    int scanSize = 0;     // 0 = automatic (follows the scale), 1-3 = scanline width
};

void CrtConfigure(const CrtSettings& settings);
bool CrtEnabled();
// Runtime switch (Ctrl+F11). Does nothing unless the filter was configured.
void CrtToggle();

// Draws the 8 bpp image (sw x sh, palette of 256 colors) scaled to dw x dh into a
// top-down 32 bpp buffer (pitch in bytes, 0x00RRGGBB per pixel).
void CrtRender(const BYTE* source, int sourcePitch, int sw, int sh, const RGBQUAD* palette, int dw, int dh,
               BYTE* dest, int destPitch);

}  // namespace csl
