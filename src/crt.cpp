// CRT monitor filter. See crt.h.
#include "crt.h"

#include <cstdint>
#include <vector>

namespace csl {
namespace {

CrtSettings g_settings;
volatile LONG g_active = 0;  // 1 while the filter is on (toggled from the window thread)

int Clamp(int value, int low, int high) { return value < low ? low : (value > high ? high : value); }

// Lookup tables, rebuilt only when the image geometry or the settings change.
struct Tables {
    int sw = 0, sh = 0, dw = 0, dh = 0;
    CrtSettings settings;
    std::vector<int> xmap;       // dest column -> source column
    std::vector<int> ymap;       // dest row -> source row
    std::vector<int> rowScale;   // 0-256: scanline brightness of a dest row
    std::vector<int> rowVignette;  // 0-256: darkening term of a dest row
    std::vector<int> colVignette;  // 0-256: darkening term of a dest column
    int mask[3][3] = {};         // [x % 3][r,g,b] 0-256
};

Tables g_tables;

void Rebuild(Tables& t, int sw, int sh, int dw, int dh, const CrtSettings& s) {
    t.sw = sw; t.sh = sh; t.dw = dw; t.dh = dh; t.settings = s;
    t.xmap.resize(dw);
    t.ymap.resize(dh);
    t.rowScale.resize(dh);
    t.rowVignette.resize(dh);
    t.colVignette.resize(dw);

    for (int x = 0; x < dw; ++x) t.xmap[x] = Clamp(static_cast<int>(static_cast<long long>(x) * sw / dw), 0, sw - 1);

    // Scanline width: automatic = one step wider for every full 2x of scale.
    int size = s.scanSize;
    if (size < 1 || size > 3) {
        const int scale = dh / sh;
        size = scale >= 4 ? 3 : (scale >= 3 ? 2 : 1);
    }
    const int strength = Clamp(s.scanlines, 0, 100);
    for (int y = 0; y < dh; ++y) {
        const long long position = static_cast<long long>(y) * sh * 256 / dh;  // game row * 256
        t.ymap[y] = Clamp(static_cast<int>(position >> 8), 0, sh - 1);
        const int fraction = static_cast<int>(position & 255);
        const int distance = (fraction > 128 ? fraction - 128 : 128 - fraction) * 2;  // 0 centre .. 255 edge
        // Darkness grows towards the edge of the game row; larger size = wider dark band.
        int dark = distance;
        for (int i = 1; i < 4 - size; ++i) dark = dark * distance / 255;  // size 1: cubic, 2: square, 3: linear
        t.rowScale[y] =256 - dark * strength * 256 / (255 * 100);
    }

    const int vignette = Clamp(s.vignette, 0, 100);
    for (int y = 0; y < dh; ++y) {
        const int n = dh > 1 ? (y * 2 - (dh - 1)) * 256 / (dh - 1) : 0;  // -256..256
        t.rowVignette[y] = n * n / 256;                                    // 0..256 (n^2)
    }
    for (int x = 0; x < dw; ++x) {
        const int n = dw > 1 ? (x * 2 - (dw - 1)) * 256 / (dw - 1) : 0;
        t.colVignette[x] = n * n / 256;
    }
    // Pre-scale so that the corners (sum 512) lose `vignette` percent.
    for (int& v : t.rowVignette) v = v * vignette * 256 / (512 * 100);
    for (int& v : t.colVignette) v = v * vignette * 256 / (512 * 100);

    const int maskLoss = Clamp(s.mask, 0, 100) * 256 / 100;
    for (int phase = 0; phase < 3; ++phase) {
        for (int channel = 0; channel < 3; ++channel) {
            t.mask[phase][channel] = channel == phase ? 256 : 256 - maskLoss;
        }
    }
}

bool SameSettings(const CrtSettings& a, const CrtSettings& b) {
    return a.scanlines == b.scanlines && a.mask == b.mask && a.vignette == b.vignette && a.scanSize == b.scanSize;
}

}  // namespace

void CrtConfigure(const CrtSettings& settings) {
    g_settings = settings;
    InterlockedExchange(&g_active, settings.enabled ? 1 : 0);
}

bool CrtEnabled() { return g_active != 0; }

void CrtToggle() { InterlockedExchange(&g_active, g_active ? 0 : 1); }

void CrtRender(const BYTE* source, int sourcePitch, int sw, int sh, const RGBQUAD* palette, int dw, int dh,
               BYTE* dest, int destPitch) {
    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    Tables& t = g_tables;
    if (t.sw != sw || t.sh != sh || t.dw != dw || t.dh != dh || !SameSettings(t.settings, g_settings)) {
        Rebuild(t, sw, sh, dw, dh, g_settings);
    }

    // 0x00RRGGBB per palette entry.
    std::uint32_t colors[256];
    for (int i = 0; i < 256; ++i) {
        colors[i] = (static_cast<std::uint32_t>(palette[i].rgbRed) << 16) |
                    (static_cast<std::uint32_t>(palette[i].rgbGreen) << 8) | palette[i].rgbBlue;
    }

    for (int y = 0; y < dh; ++y) {
        const BYTE* row = source + static_cast<size_t>(t.ymap[y]) * sourcePitch;
        auto out = reinterpret_cast<std::uint32_t*>(dest + static_cast<size_t>(y) * destPitch);
        const int rowScale = t.rowScale[y];
        const int rowVignette = t.rowVignette[y];
        for (int x = 0; x < dw; ++x) {
            const std::uint32_t color = colors[row[t.xmap[x]]];
            int level = 256 - t.colVignette[x] - rowVignette;
            if (level < 0) level = 0;
            level = level * rowScale >> 8;
            const int(&mask)[3] = t.mask[x % 3];
            const int r = (((color >> 16) & 255) * level >> 8) * mask[0] >> 8;
            const int g = (((color >> 8) & 255) * level >> 8) * mask[1] >> 8;
            const int b = ((color & 255) * level >> 8) * mask[2] >> 8;
            out[x] = (static_cast<std::uint32_t>(r) << 16) | (static_cast<std::uint32_t>(g) << 8) |
                     static_cast<std::uint32_t>(b);
        }
    }
}

}  // namespace csl
