// Built-in DirectDraw 7 emulation. See ddraw_emu.h for the overall design.
//
// Objects: DirectDraw (IDirectDraw7), Surface (IDirectDrawSurface7, 8 bpp DIB
// section), Palette (IDirectDrawPalette) and Clipper (IDirectDrawClipper).
// Child objects hold a reference to the DirectDraw object, as in DirectDraw 7.
// Calls the game is not expected to need return DDERR_UNSUPPORTED and are
// written to the log once, so missing features show up in test logs.
#include <windows.h>
#include <ddraw.h>
#include <dwmapi.h>
#include <cstring>

#include "crt.h"
#include "ddraw_emu.h"
#include "input.h"
#include "log.h"
#include "options.h"

namespace csl {
namespace {

// ---------------------------------------------------------------- helpers

void LogUnsupportedOnce(const char* name) {
    static const char* seen[128];
    static int seenCount = 0;
    for (int i = 0; i < seenCount; ++i) {
        if (seen[i] == name) return;
    }
    if (seenCount < 128) seen[seenCount++] = name;
    Log("unsupported DirectDraw call: %s", name);
}

// Logs the first use of a feature (to learn which calls the game really makes).
void LogFirstUse(const char* name) {
    static const char* seen[64];
    static int seenCount = 0;
    for (int i = 0; i < seenCount; ++i) {
        if (seen[i] == name) return;
    }
    if (seenCount < 64) seen[seenCount++] = name;
    Log("first use: %s", name);
}

// Palette contents version, shared by all palettes so a new palette never
// repeats the version of a freed one at the same address.
unsigned g_paletteVersion = 0;

#define CSL_UNSUPPORTED(name)        \
    do {                             \
        LogUnsupportedOnce(name);    \
        return DDERR_UNSUPPORTED;    \
    } while (0)

void* AllocBytes(size_t size) { return HeapAlloc(GetProcessHeap(), 0, size); }
void FreeBytes(void* p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

void FillPixelFormat8(DDPIXELFORMAT* format) {
    std::memset(format, 0, sizeof(*format));
    format->dwSize = sizeof(*format);
    format->dwFlags = DDPF_RGB | DDPF_PALETTEINDEXED8;
    format->dwRGBBitCount = 8;
}

struct DesktopMode {
    DWORD width;
    DWORD height;
    DWORD refreshRate;
};

// Physical desktop size (not DPI-scaled) and refresh rate of the main display.
DesktopMode QueryDesktopMode() {
    DesktopMode mode = {static_cast<DWORD>(GetSystemMetrics(SM_CXSCREEN)),
                        static_cast<DWORD>(GetSystemMetrics(SM_CYSCREEN)), 60};
    DEVMODEW dm = {};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm)) {
        if (dm.dmPelsWidth && dm.dmPelsHeight) {
            mode.width = dm.dmPelsWidth;
            mode.height = dm.dmPelsHeight;
        }
        if (dm.dmDisplayFrequency > 1) mode.refreshRate = dm.dmDisplayFrequency;
    }
    return mode;
}

class DirectDraw;
DirectDraw* g_current = nullptr;  // object that owns the shown primary surface (for repaints)
class Surface;

// ---------------------------------------------------------------- Palette

class Palette final : public IDirectDrawPalette {
public:
    Palette(DirectDraw* owner, DWORD caps, const PALETTEENTRY* entries);
    ~Palette();

    STDMETHODIMP QueryInterface(REFIID riid, LPVOID* object) override {
        if (!object) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IDirectDrawPalette) {
            *object = this;
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG refs = --refs_;
        if (refs == 0) delete this;
        return refs;
    }

    STDMETHODIMP GetCaps(LPDWORD caps) override {
        if (!caps) return DDERR_INVALIDPARAMS;
        *caps = caps_;
        return DD_OK;
    }
    STDMETHODIMP GetEntries(DWORD, DWORD start, DWORD count, LPPALETTEENTRY entries) override {
        if (!entries || start >= 256 || count > 256 - start) return DDERR_INVALIDPARAMS;
        std::memcpy(entries, entries_ + start, count * sizeof(PALETTEENTRY));
        return DD_OK;
    }
    STDMETHODIMP Initialize(LPDIRECTDRAW, DWORD, LPPALETTEENTRY) override { return DDERR_ALREADYINITIALIZED; }
    STDMETHODIMP SetEntries(DWORD, DWORD start, DWORD count, LPPALETTEENTRY entries) override;

    const PALETTEENTRY* Entries() const { return entries_; }
    unsigned Version() const { return version_; }

private:
    ULONG refs_ = 1;
    DirectDraw* owner_;
    DWORD caps_;
    PALETTEENTRY entries_[256];
    unsigned version_ = ++g_paletteVersion;
};

// ---------------------------------------------------------------- Clipper

class Clipper final : public IDirectDrawClipper {
public:
    explicit Clipper(DirectDraw* owner);
    ~Clipper();

    STDMETHODIMP QueryInterface(REFIID riid, LPVOID* object) override {
        if (!object) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IDirectDrawClipper) {
            *object = this;
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG refs = --refs_;
        if (refs == 0) delete this;
        return refs;
    }

    STDMETHODIMP GetClipList(LPRECT, LPRGNDATA, LPDWORD) override { CSL_UNSUPPORTED("Clipper::GetClipList"); }
    STDMETHODIMP GetHWnd(HWND* window) override {
        if (!window) return DDERR_INVALIDPARAMS;
        *window = window_;
        return DD_OK;
    }
    STDMETHODIMP Initialize(LPDIRECTDRAW, DWORD) override { return DDERR_ALREADYINITIALIZED; }
    STDMETHODIMP IsClipListChanged(BOOL* changed) override {
        if (!changed) return DDERR_INVALIDPARAMS;
        *changed = FALSE;
        return DD_OK;
    }
    STDMETHODIMP SetClipList(LPRGNDATA, DWORD) override { CSL_UNSUPPORTED("Clipper::SetClipList"); }
    STDMETHODIMP SetHWnd(DWORD, HWND window) override {
        window_ = window;
        return DD_OK;
    }

private:
    ULONG refs_ = 1;
    DirectDraw* owner_;
    HWND window_ = nullptr;
};

// ---------------------------------------------------------------- DirectDraw

class DirectDraw final : public IDirectDraw7 {
public:
    DirectDraw() : desktop_(QueryDesktopMode()) {
        Log("DirectDraw emulation: desktop %lux%lu at %lu Hz", desktop_.width, desktop_.height,
            desktop_.refreshRate);
    }

    STDMETHODIMP QueryInterface(REFIID riid, LPVOID* object) override {
        if (!object) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IDirectDraw7) {
            *object = this;
            AddRef();
            return S_OK;
        }
        LogUnsupportedOnce("DirectDraw::QueryInterface (older interface)");
        *object = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG refs = --refs_;
        if (refs == 0) {
            Log("DirectDraw object released");
            delete this;
        }
        return refs;
    }

    STDMETHODIMP Compact() override { return DD_OK; }
    STDMETHODIMP CreateClipper(DWORD, LPDIRECTDRAWCLIPPER* clipper, IUnknown* outer) override {
        if (!clipper) return DDERR_INVALIDPARAMS;
        if (outer) return CLASS_E_NOAGGREGATION;
        *clipper = new Clipper(this);
        return DD_OK;
    }
    STDMETHODIMP CreatePalette(DWORD flags, LPPALETTEENTRY entries, LPDIRECTDRAWPALETTE* palette,
                               IUnknown* outer) override {
        if (!palette || !entries) return DDERR_INVALIDPARAMS;
        if (outer) return CLASS_E_NOAGGREGATION;
        if (!(flags & DDPCAPS_8BIT)) {
            LogUnsupportedOnce("DirectDraw::CreatePalette (not 8 bit)");
            return DDERR_INVALIDPARAMS;
        }
        *palette = new Palette(this, flags, entries);
        return DD_OK;
    }
    STDMETHODIMP CreateSurface(LPDDSURFACEDESC2 desc, LPDIRECTDRAWSURFACE7* surface, IUnknown* outer) override;
    STDMETHODIMP DuplicateSurface(LPDIRECTDRAWSURFACE7, LPDIRECTDRAWSURFACE7*) override {
        CSL_UNSUPPORTED("DirectDraw::DuplicateSurface");
    }
    STDMETHODIMP EnumDisplayModes(DWORD flags, LPDDSURFACEDESC2 filter, LPVOID context,
                                  LPDDENUMMODESCALLBACK2 callback) override;
    STDMETHODIMP EnumSurfaces(DWORD, LPDDSURFACEDESC2, LPVOID, LPDDENUMSURFACESCALLBACK7) override {
        CSL_UNSUPPORTED("DirectDraw::EnumSurfaces");
    }
    STDMETHODIMP FlipToGDISurface() override {
        Log("FlipToGDISurface");
        return DD_OK;
    }
    STDMETHODIMP GetCaps(LPDDCAPS driverCaps, LPDDCAPS emulationCaps) override {
        Log("GetCaps(%s%s)", driverCaps ? "driver" : "", emulationCaps ? " emulation" : "");
        FillCaps(driverCaps);
        FillCaps(emulationCaps);
        return DD_OK;
    }
    STDMETHODIMP GetDisplayMode(LPDDSURFACEDESC2 desc) override;
    STDMETHODIMP GetFourCCCodes(LPDWORD count, LPDWORD) override {
        if (!count) return DDERR_INVALIDPARAMS;
        *count = 0;
        return DD_OK;
    }
    STDMETHODIMP GetGDISurface(LPDIRECTDRAWSURFACE7*) override { CSL_UNSUPPORTED("DirectDraw::GetGDISurface"); }
    STDMETHODIMP GetMonitorFrequency(LPDWORD frequency) override {
        if (!frequency) return DDERR_INVALIDPARAMS;
        *frequency = desktop_.refreshRate;
        return DD_OK;
    }
    STDMETHODIMP GetScanLine(LPDWORD) override { CSL_UNSUPPORTED("DirectDraw::GetScanLine"); }
    STDMETHODIMP GetVerticalBlankStatus(LPBOOL inBlank) override {
        if (!inBlank) return DDERR_INVALIDPARAMS;
        // Alternate, so loops waiting for the blank to start or to end both finish.
        vblankToggle_ = !vblankToggle_;
        *inBlank = vblankToggle_ ? TRUE : FALSE;
        return DD_OK;
    }
    STDMETHODIMP Initialize(GUID*) override { return DDERR_ALREADYINITIALIZED; }
    STDMETHODIMP RestoreDisplayMode() override {
        Log("RestoreDisplayMode");
        return DD_OK;
    }
    STDMETHODIMP SetCooperativeLevel(HWND window, DWORD flags) override {
        if (window) window_ = window;
        Log("SetCooperativeLevel(flags=0x%lX)", flags);
        if (window) InstallInputHooks(window);
        return DD_OK;
    }
    STDMETHODIMP SetDisplayMode(DWORD width, DWORD height, DWORD bpp, DWORD, DWORD) override {
        if (width == 0 || height == 0) return DDERR_INVALIDPARAMS;
        if (bpp != 8) {
            Log("SetDisplayMode %lux%lu %lu bpp rejected (only 8 bpp is emulated)", width, height, bpp);
            return DDERR_INVALIDMODE;
        }
        if (static_cast<long>(width) > g_options.maxWidth || static_cast<long>(height) > g_options.maxHeight) {
            // Larger than the game's dirty-rectangle grid (see GetEmulatedMode).
            Log("SetDisplayMode %lux%lu rejected (the game draws at most %ldx%ld)", width, height,
                g_options.maxWidth, g_options.maxHeight);
            return DDERR_INVALIDMODE;
        }
        modeWidth_ = width;
        modeHeight_ = height;
        clearWindow_ = true;
        Log("SetDisplayMode %lux%lu 8 bpp (emulated, real display unchanged)", width, height);
        SetEmulatedScreenSize(static_cast<LONG>(width), static_cast<LONG>(height));
        // Update the mouse mapping now, not only at the next present.
        RECT dest;
        if (ComputeImageRect(static_cast<LONG>(width), static_cast<LONG>(height), &dest)) {
            UpdateInputMapping(window_, dest, static_cast<LONG>(width), static_cast<LONG>(height));
        }
        // A real mode change resizes the maximized game window, and the game
        // learns its screen size only from WM_SIZE (0x00407422). Send the new size.
        if (window_ && IsWindow(window_) && !IsIconic(window_)) {
            SendMessageA(window_, WM_SIZE, SIZE_RESTORED,
                         MAKELPARAM(static_cast<WORD>(width), static_cast<WORD>(height)));
        }
        return DD_OK;
    }
    STDMETHODIMP WaitForVerticalBlank(DWORD, HANDLE) override {
        LogFirstUse("DirectDraw::WaitForVerticalBlank");
        FlushPending();
        DwmFlush();  // waits for the next desktop composition (one refresh interval)
        return DD_OK;
    }
    STDMETHODIMP GetAvailableVidMem(LPDDSCAPS2, LPDWORD total, LPDWORD free) override {
        if (total) *total = 256u << 20;
        if (free) *free = 256u << 20;
        return DD_OK;
    }
    STDMETHODIMP GetSurfaceFromDC(HDC, LPDIRECTDRAWSURFACE7*) override {
        CSL_UNSUPPORTED("DirectDraw::GetSurfaceFromDC");
    }
    STDMETHODIMP RestoreAllSurfaces() override {
        Log("RestoreAllSurfaces");
        return DD_OK;
    }
    STDMETHODIMP TestCooperativeLevel() override { return DD_OK; }
    STDMETHODIMP GetDeviceIdentifier(LPDDDEVICEIDENTIFIER2, DWORD) override {
        CSL_UNSUPPORTED("DirectDraw::GetDeviceIdentifier");
    }
    STDMETHODIMP StartModeTest(LPSIZE, DWORD, DWORD) override { CSL_UNSUPPORTED("DirectDraw::StartModeTest"); }
    STDMETHODIMP EvaluateMode(DWORD, DWORD*) override { CSL_UNSUPPORTED("DirectDraw::EvaluateMode"); }

    // Used by surfaces and palettes. Present() shows the primary surface at most
    // once per display refresh; a skipped update stays pending and is shown by
    // the next Present(), Flip or WaitForVerticalBlank.
    void Present(Surface* surface);
    void PresentNow(Surface* surface);
    void Repaint() {
        if (!primary_) return;
        // Only on the thread that owns the window (the game's drawing thread);
        // otherwise leave it to the next present.
        if (!window_ || GetWindowThreadProcessId(window_, nullptr) != GetCurrentThreadId()) {
            pending_ = true;
            return;
        }
        PresentNow(primary_);
    }
    // Where a w x h game image goes in the window (client coordinates).
    bool ComputeImageRect(LONG w, LONG h, RECT* dest);
    void FlushPending() {
        if (pending_ && primary_) PresentNow(primary_);
    }
    void OnPaletteChanged(Palette* palette);
    void OnSurfaceDestroyed(Surface* surface) {
        if (primary_ == surface) primary_ = nullptr;
    }
    Palette* PrimaryPalette() const;

private:
    ~DirectDraw() {
        if (g_current == this) g_current = nullptr;
        if (crtDc_ && crtOld_) SelectObject(crtDc_, crtOld_);
        if (crtDib_) DeleteObject(crtDib_);
        if (crtDc_) DeleteDC(crtDc_);
    }

    static void FillCaps(LPDDCAPS caps) {
        if (!caps || caps->dwSize < 0x40) return;
        const DWORD size = caps->dwSize < sizeof(DDCAPS) ? caps->dwSize : sizeof(DDCAPS);
        std::memset(caps, 0, size);
        caps->dwSize = size;
        caps->dwCaps = DDCAPS_BLT | DDCAPS_BLTCOLORFILL | DDCAPS_BLTSTRETCH | DDCAPS_COLORKEY | DDCAPS_PALETTE;
        caps->dwCKeyCaps = DDCKEYCAPS_SRCBLT;
        caps->dwPalCaps = DDPCAPS_8BIT | DDPCAPS_PRIMARYSURFACE;
    }

    ULONG refs_ = 1;
    DesktopMode desktop_;
    HWND window_ = nullptr;
    DWORD modeWidth_ = 0;
    DWORD modeHeight_ = 0;
    Surface* primary_ = nullptr;  // not owned
    bool clearWindow_ = true;
    RECT lastDest_ = {};
    LONG clientWidth_ = 0;
    LONG clientHeight_ = 0;
    bool pending_ = false;
    bool vblankToggle_ = false;
    LONGLONG lastPresent_ = 0;

    // CRT filter: 32 bpp image at window size (see crt.h), kept between frames.
    bool PresentFiltered(HDC window, Surface* surface, const RECT& dest);
    HDC crtDc_ = nullptr;
    HBITMAP crtDib_ = nullptr;
    HGDIOBJ crtOld_ = nullptr;
    BYTE* crtBits_ = nullptr;
    LONG crtWidth_ = 0;
    LONG crtHeight_ = 0;
};

// ---------------------------------------------------------------- Surface

class Surface final : public IDirectDrawSurface7 {
public:
    Surface(DirectDraw* owner, DWORD caps, LONG width, LONG height)
        : owner_(owner), caps_(caps), width_(width), height_(height), pitch_((width + 3) & ~3) {
        owner_->AddRef();
        struct {
            BITMAPINFOHEADER header;
            RGBQUAD colors[256];
        } info = {};
        info.header.biSize = sizeof(BITMAPINFOHEADER);
        info.header.biWidth = width;
        // Top-down, like DirectDraw memory. One spare row at the end: when the
        // width is a multiple of 64 the game's row copy (0x00405CA3) can touch
        // one 64-pixel cell right of the screen, 64 bytes past the last row.
        info.header.biHeight = -(height + 1);
        info.header.biPlanes = 1;
        info.header.biBitCount = 8;
        info.header.biCompression = BI_RGB;
        info.header.biClrUsed = 256;
        for (int i = 0; i < 256; ++i) {
            info.colors[i].rgbRed = info.colors[i].rgbGreen = info.colors[i].rgbBlue = static_cast<BYTE>(i);
        }
        void* bits = nullptr;
        dib_ = CreateDIBSection(nullptr, reinterpret_cast<BITMAPINFO*>(&info), DIB_RGB_COLORS, &bits, nullptr, 0);
        bits_ = static_cast<BYTE*>(bits);
        if (bits_) std::memset(bits_, 0, static_cast<size_t>(pitch_) * height_);
    }

    bool IsValid() const { return dib_ != nullptr && bits_ != nullptr; }
    bool IsPrimary() const { return (caps_ & DDSCAPS_PRIMARYSURFACE) != 0; }
    LONG Width() const { return width_; }
    LONG Height() const { return height_; }

    void AttachBackBuffer(Surface* back) { back_ = back; }  // takes the reference

    // Selects the DIB into a memory DC (created once) and applies the palette.
    HDC PrepareDc(Palette* palette) {
        if (!dc_) {
            dc_ = CreateCompatibleDC(nullptr);
            if (!dc_) return nullptr;
            oldBitmap_ = SelectObject(dc_, dib_);
        }
        if (palette && (palette != tablePalette_ || palette->Version() != tableVersion_)) {
            RGBQUAD colors[256];
            const PALETTEENTRY* entries = palette->Entries();
            for (int i = 0; i < 256; ++i) {
                colors[i].rgbRed = entries[i].peRed;
                colors[i].rgbGreen = entries[i].peGreen;
                colors[i].rgbBlue = entries[i].peBlue;
                colors[i].rgbReserved = 0;
            }
            SetDIBColorTable(dc_, 0, 256, colors);
            tablePalette_ = palette;
            tableVersion_ = palette->Version();
        }
        return dc_;
    }

    STDMETHODIMP QueryInterface(REFIID riid, LPVOID* object) override {
        if (!object) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IDirectDrawSurface7) {
            *object = this;
            AddRef();
            return S_OK;
        }
        LogUnsupportedOnce("Surface::QueryInterface (other interface)");
        *object = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG refs = --refs_;
        if (refs == 0) delete this;
        return refs;
    }

    STDMETHODIMP AddAttachedSurface(LPDIRECTDRAWSURFACE7) override { CSL_UNSUPPORTED("Surface::AddAttachedSurface"); }
    STDMETHODIMP AddOverlayDirtyRect(LPRECT) override { CSL_UNSUPPORTED("Surface::AddOverlayDirtyRect"); }
    STDMETHODIMP Blt(LPRECT destRect, LPDIRECTDRAWSURFACE7 source, LPRECT sourceRect, DWORD flags,
                     LPDDBLTFX effects) override;
    STDMETHODIMP BltBatch(LPDDBLTBATCH, DWORD, DWORD) override { CSL_UNSUPPORTED("Surface::BltBatch"); }
    STDMETHODIMP BltFast(DWORD x, DWORD y, LPDIRECTDRAWSURFACE7 source, LPRECT sourceRect, DWORD flags) override;
    STDMETHODIMP DeleteAttachedSurface(DWORD, LPDIRECTDRAWSURFACE7) override {
        CSL_UNSUPPORTED("Surface::DeleteAttachedSurface");
    }
    STDMETHODIMP EnumAttachedSurfaces(LPVOID context, LPDDENUMSURFACESCALLBACK7 callback) override {
        if (!callback) return DDERR_INVALIDPARAMS;
        if (back_) {
            back_->AddRef();
            DDSURFACEDESC2 desc = {};
            desc.dwSize = sizeof(desc);
            back_->FillDesc(&desc);
            callback(back_, &desc, context);
        }
        return DD_OK;
    }
    STDMETHODIMP EnumOverlayZOrders(DWORD, LPVOID, LPDDENUMSURFACESCALLBACK7) override {
        CSL_UNSUPPORTED("Surface::EnumOverlayZOrders");
    }
    STDMETHODIMP Flip(LPDIRECTDRAWSURFACE7 target, DWORD flags) override;
    STDMETHODIMP GetAttachedSurface(LPDDSCAPS2 caps, LPDIRECTDRAWSURFACE7* surface) override {
        if (!caps || !surface) return DDERR_INVALIDPARAMS;
        if (!back_ || !(caps->dwCaps & DDSCAPS_BACKBUFFER)) return DDERR_NOTFOUND;
        back_->AddRef();
        *surface = back_;
        return DD_OK;
    }
    STDMETHODIMP GetBltStatus(DWORD) override { return DD_OK; }
    STDMETHODIMP GetCaps(LPDDSCAPS2 caps) override {
        if (!caps) return DDERR_INVALIDPARAMS;
        std::memset(caps, 0, sizeof(*caps));
        caps->dwCaps = caps_;
        return DD_OK;
    }
    STDMETHODIMP GetClipper(LPDIRECTDRAWCLIPPER* clipper) override {
        if (!clipper) return DDERR_INVALIDPARAMS;
        if (!clipper_) return DDERR_NOCLIPPERATTACHED;
        clipper_->AddRef();
        *clipper = clipper_;
        return DD_OK;
    }
    STDMETHODIMP GetColorKey(DWORD flags, LPDDCOLORKEY key) override {
        if (!key) return DDERR_INVALIDPARAMS;
        if (!(flags & DDCKEY_SRCBLT) || !hasSourceKey_) return DDERR_NOCOLORKEY;
        *key = sourceKey_;
        return DD_OK;
    }
    STDMETHODIMP GetDC(HDC* dc) override {
        if (!dc) return DDERR_INVALIDPARAMS;
        LogFirstUse(IsPrimary() ? "Surface::GetDC (primary)" : "Surface::GetDC (other)");
        Palette* palette = palette_ ? palette_ : owner_->PrimaryPalette();
        *dc = PrepareDc(palette);
        return *dc ? DD_OK : DDERR_GENERIC;
    }
    STDMETHODIMP GetFlipStatus(DWORD) override { return DD_OK; }
    STDMETHODIMP GetOverlayPosition(LPLONG, LPLONG) override { CSL_UNSUPPORTED("Surface::GetOverlayPosition"); }
    STDMETHODIMP GetPalette(LPDIRECTDRAWPALETTE* palette) override {
        if (!palette) return DDERR_INVALIDPARAMS;
        if (!palette_) return DDERR_NOPALETTEATTACHED;
        palette_->AddRef();
        *palette = palette_;
        return DD_OK;
    }
    STDMETHODIMP GetPixelFormat(LPDDPIXELFORMAT format) override {
        if (!format) return DDERR_INVALIDPARAMS;
        FillPixelFormat8(format);
        return DD_OK;
    }
    STDMETHODIMP GetSurfaceDesc(LPDDSURFACEDESC2 desc) override {
        if (!desc) return DDERR_INVALIDPARAMS;
        FillDesc(desc);
        return DD_OK;
    }
    STDMETHODIMP Initialize(LPDIRECTDRAW, LPDDSURFACEDESC2) override { return DDERR_ALREADYINITIALIZED; }
    STDMETHODIMP IsLost() override { return DD_OK; }
    STDMETHODIMP Lock(LPRECT rect, LPDDSURFACEDESC2 desc, DWORD, HANDLE) override {
        if (!desc) return DDERR_INVALIDPARAMS;
        GdiFlush();  // finish pending GDI drawing into the DIB first
        LONG left = 0;
        LONG top = 0;
        if (rect) {
            if (rect->left < 0 || rect->top < 0 || rect->right > width_ || rect->bottom > height_ ||
                rect->left >= rect->right || rect->top >= rect->bottom) {
                return DDERR_INVALIDRECT;
            }
            left = rect->left;
            top = rect->top;
        }
        LogFirstUse(IsPrimary() ? "Surface::Lock (primary)" : "Surface::Lock (other)");
        FillDesc(desc);
        desc->dwFlags |= DDSD_LPSURFACE;
        desc->lpSurface = bits_ + static_cast<size_t>(top) * pitch_ + left;
        return DD_OK;
    }
    STDMETHODIMP ReleaseDC(HDC) override {
        GdiFlush();
        if (IsPrimary()) owner_->Present(this);
        return DD_OK;
    }
    STDMETHODIMP Restore() override { return DD_OK; }
    STDMETHODIMP SetClipper(LPDIRECTDRAWCLIPPER clipper) override {
        if (clipper) clipper->AddRef();
        if (clipper_) clipper_->Release();
        clipper_ = clipper;
        return DD_OK;
    }
    STDMETHODIMP SetColorKey(DWORD flags, LPDDCOLORKEY key) override {
        if (!(flags & DDCKEY_SRCBLT)) {
            LogUnsupportedOnce("Surface::SetColorKey (non source key)");
            return DD_OK;
        }
        hasSourceKey_ = key != nullptr;
        if (key) sourceKey_ = *key;
        return DD_OK;
    }
    STDMETHODIMP SetOverlayPosition(LONG, LONG) override { CSL_UNSUPPORTED("Surface::SetOverlayPosition"); }
    STDMETHODIMP SetPalette(LPDIRECTDRAWPALETTE palette) override {
        if (palette) palette->AddRef();
        if (palette_) palette_->Release();
        palette_ = static_cast<Palette*>(palette);
        if (IsPrimary()) owner_->Present(this);
        return DD_OK;
    }
    STDMETHODIMP Unlock(LPRECT) override {
        if (IsPrimary()) owner_->Present(this);
        return DD_OK;
    }
    STDMETHODIMP UpdateOverlay(LPRECT, LPDIRECTDRAWSURFACE7, LPRECT, DWORD, LPDDOVERLAYFX) override {
        CSL_UNSUPPORTED("Surface::UpdateOverlay");
    }
    STDMETHODIMP UpdateOverlayDisplay(DWORD) override { CSL_UNSUPPORTED("Surface::UpdateOverlayDisplay"); }
    STDMETHODIMP UpdateOverlayZOrder(DWORD, LPDIRECTDRAWSURFACE7) override {
        CSL_UNSUPPORTED("Surface::UpdateOverlayZOrder");
    }
    STDMETHODIMP GetDDInterface(LPVOID* directDraw) override {
        if (!directDraw) return DDERR_INVALIDPARAMS;
        owner_->AddRef();
        *directDraw = owner_;
        return DD_OK;
    }
    STDMETHODIMP PageLock(DWORD) override { return DD_OK; }
    STDMETHODIMP PageUnlock(DWORD) override { return DD_OK; }
    STDMETHODIMP SetSurfaceDesc(LPDDSURFACEDESC2, DWORD) override { CSL_UNSUPPORTED("Surface::SetSurfaceDesc"); }
    STDMETHODIMP SetPrivateData(REFGUID, LPVOID, DWORD, DWORD) override { CSL_UNSUPPORTED("Surface::SetPrivateData"); }
    STDMETHODIMP GetPrivateData(REFGUID, LPVOID, LPDWORD) override { CSL_UNSUPPORTED("Surface::GetPrivateData"); }
    STDMETHODIMP FreePrivateData(REFGUID) override { CSL_UNSUPPORTED("Surface::FreePrivateData"); }
    STDMETHODIMP GetUniquenessValue(LPDWORD value) override {
        if (!value) return DDERR_INVALIDPARAMS;
        *value = 0;
        return DD_OK;
    }
    STDMETHODIMP ChangeUniquenessValue() override { return DD_OK; }
    STDMETHODIMP SetPriority(DWORD) override { return DD_OK; }
    STDMETHODIMP GetPriority(LPDWORD) override { CSL_UNSUPPORTED("Surface::GetPriority"); }
    STDMETHODIMP SetLOD(DWORD) override { return DD_OK; }
    STDMETHODIMP GetLOD(LPDWORD) override { CSL_UNSUPPORTED("Surface::GetLOD"); }

private:
    ~Surface() {
        if (IsPrimary()) Log("primary surface released");
        owner_->OnSurfaceDestroyed(this);
        if (dc_) {
            SelectObject(dc_, oldBitmap_);
            DeleteDC(dc_);
        }
        if (dib_) DeleteObject(dib_);
        if (back_) back_->Release();
        if (palette_) palette_->Release();
        if (clipper_) clipper_->Release();
        owner_->Release();
    }

    void FillDesc(LPDDSURFACEDESC2 desc) const {
        std::memset(desc, 0, sizeof(*desc));
        desc->dwSize = sizeof(*desc);
        desc->dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_PIXELFORMAT;
        desc->dwWidth = static_cast<DWORD>(width_);
        desc->dwHeight = static_cast<DWORD>(height_);
        desc->lPitch = pitch_;
        desc->ddsCaps.dwCaps = caps_;
        FillPixelFormat8(&desc->ddpfPixelFormat);
        if (back_) {
            desc->dwFlags |= DDSD_BACKBUFFERCOUNT;
            desc->dwBackBufferCount = 1;
        }
        if (hasSourceKey_) {
            desc->dwFlags |= DDSD_CKSRCBLT;
            desc->ddckCKSrcBlt = sourceKey_;
        }
    }

    // Copies sourceRect of source into destRect of this surface (nearest-neighbour
    // when the sizes differ). Destination pixels outside the surface are skipped.
    HRESULT CopyFrom(const RECT& destRect, Surface* source, const RECT& sourceRect, bool useKey, BYTE key);
    void FillRect(const RECT& rect, BYTE color);

    ULONG refs_ = 1;
    DirectDraw* owner_;
    DWORD caps_;
    LONG width_;
    LONG height_;
    LONG pitch_;
    HBITMAP dib_ = nullptr;
    BYTE* bits_ = nullptr;
    HDC dc_ = nullptr;
    HGDIOBJ oldBitmap_ = nullptr;
    Palette* tablePalette_ = nullptr;  // palette last written into the DIB color table (not owned)
    unsigned tableVersion_ = 0;
    Surface* back_ = nullptr;       // owned reference
    Palette* palette_ = nullptr;    // owned reference
    IDirectDrawClipper* clipper_ = nullptr;  // owned reference
    bool hasSourceKey_ = false;
    DDCOLORKEY sourceKey_ = {};

    friend class DirectDraw;
};

// ---------------------------------------------------------------- Surface: drawing

void Surface::FillRect(const RECT& rect, BYTE color) {
    const LONG left = rect.left < 0 ? 0 : rect.left;
    const LONG top = rect.top < 0 ? 0 : rect.top;
    const LONG right = rect.right > width_ ? width_ : rect.right;
    const LONG bottom = rect.bottom > height_ ? height_ : rect.bottom;
    if (left >= right || top >= bottom) return;
    for (LONG y = top; y < bottom; ++y) {
        std::memset(bits_ + static_cast<size_t>(y) * pitch_ + left, color, static_cast<size_t>(right - left));
    }
}

HRESULT Surface::CopyFrom(const RECT& destRect, Surface* source, const RECT& sourceRect, bool useKey, BYTE key) {
    const LONG dw = destRect.right - destRect.left;
    const LONG dh = destRect.bottom - destRect.top;
    const LONG sw = sourceRect.right - sourceRect.left;
    const LONG sh = sourceRect.bottom - sourceRect.top;
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return DD_OK;
    if (sourceRect.left < 0 || sourceRect.top < 0 || sourceRect.right > source->width_ ||
        sourceRect.bottom > source->height_) {
        return DDERR_INVALIDRECT;
    }

    // Reading and writing the same surface: copy the source block first.
    const BYTE* sourceBits = source->bits_;
    LONG sourcePitch = source->pitch_;
    LONG sx0 = sourceRect.left;
    LONG sy0 = sourceRect.top;
    BYTE* temp = nullptr;
    if (source == this) {
        temp = static_cast<BYTE*>(AllocBytes(static_cast<size_t>(sw) * sh));
        if (!temp) return DDERR_OUTOFMEMORY;
        for (LONG y = 0; y < sh; ++y) {
            std::memcpy(temp + static_cast<size_t>(y) * sw,
                        bits_ + static_cast<size_t>(sy0 + y) * pitch_ + sx0, static_cast<size_t>(sw));
        }
        sourceBits = temp;
        sourcePitch = sw;
        sx0 = 0;
        sy0 = 0;
    }

    for (LONG y = 0; y < dh; ++y) {
        const LONG dy = destRect.top + y;
        if (dy < 0 || dy >= height_) continue;
        const LONG sy = sy0 + static_cast<LONG>((static_cast<LONGLONG>(y) * sh) / dh);
        const BYTE* sourceRow = sourceBits + static_cast<size_t>(sy) * sourcePitch;
        BYTE* destRow = bits_ + static_cast<size_t>(dy) * pitch_;

        if (dw == sw && !useKey) {  // fast path: same width, no transparency
            LONG from = destRect.left < 0 ? -destRect.left : 0;
            LONG to = destRect.right > width_ ? dw - (destRect.right - width_) : dw;
            if (from < to) {
                std::memcpy(destRow + destRect.left + from, sourceRow + sx0 + from, static_cast<size_t>(to - from));
            }
            continue;
        }
        for (LONG x = 0; x < dw; ++x) {
            const LONG dx = destRect.left + x;
            if (dx < 0 || dx >= width_) continue;
            const BYTE pixel = sourceRow[sx0 + static_cast<LONG>((static_cast<LONGLONG>(x) * sw) / dw)];
            if (useKey && pixel == key) continue;
            destRow[dx] = pixel;
        }
    }
    FreeBytes(temp);
    return DD_OK;
}

STDMETHODIMP Surface::Blt(LPRECT destRect, LPDIRECTDRAWSURFACE7 source, LPRECT sourceRect, DWORD flags,
                          LPDDBLTFX effects) {
    GdiFlush();
    LogFirstUse(IsPrimary() ? "Surface::Blt (to primary)" : "Surface::Blt (to other)");
    const RECT full = {0, 0, width_, height_};
    const RECT dest = destRect ? *destRect : full;
    HRESULT result = DD_OK;

    if (flags & DDBLT_COLORFILL) {
        if (!effects) return DDERR_INVALIDPARAMS;
        FillRect(dest, static_cast<BYTE>(effects->dwFillColor));
    } else if (source) {
        Surface* from = static_cast<Surface*>(source);
        const RECT sourceFull = {0, 0, from->width_, from->height_};
        bool useKey = false;
        BYTE key = 0;
        if ((flags & DDBLT_KEYSRCOVERRIDE) && effects) {
            useKey = true;
            key = static_cast<BYTE>(effects->ddckSrcColorkey.dwColorSpaceLowValue);
        } else if ((flags & DDBLT_KEYSRC) && from->hasSourceKey_) {
            useKey = true;
            key = static_cast<BYTE>(from->sourceKey_.dwColorSpaceLowValue);
        }
        result = CopyFrom(dest, from, sourceRect ? *sourceRect : sourceFull, useKey, key);
    } else {
        LogUnsupportedOnce("Surface::Blt (flags without source)");
        return DDERR_UNSUPPORTED;
    }

    if (IsPrimary() && SUCCEEDED(result)) owner_->Present(this);
    return result;
}

STDMETHODIMP Surface::BltFast(DWORD x, DWORD y, LPDIRECTDRAWSURFACE7 source, LPRECT sourceRect, DWORD flags) {
    if (!source) return DDERR_INVALIDPARAMS;
    GdiFlush();
    LogFirstUse(IsPrimary() ? "Surface::BltFast (to primary)" : "Surface::BltFast (to other)");
    Surface* from = static_cast<Surface*>(source);
    const RECT sourceFull = {0, 0, from->width_, from->height_};
    const RECT src = sourceRect ? *sourceRect : sourceFull;
    const RECT dest = {static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x) + (src.right - src.left),
                       static_cast<LONG>(y) + (src.bottom - src.top)};
    const bool useKey = (flags & DDBLTFAST_SRCCOLORKEY) && from->hasSourceKey_;
    const BYTE key = static_cast<BYTE>(from->sourceKey_.dwColorSpaceLowValue);
    const HRESULT result = CopyFrom(dest, from, src, useKey, key);
    if (IsPrimary() && SUCCEEDED(result)) owner_->Present(this);
    return result;
}

STDMETHODIMP Surface::Flip(LPDIRECTDRAWSURFACE7, DWORD) {
    if (!back_) return DDERR_NOTFLIPPABLE;
    GdiFlush();
    // Swap the pixel memory of the front and back buffer, as a hardware flip does.
    Surface* b = back_;
    HBITMAP dib = dib_; dib_ = b->dib_; b->dib_ = dib;
    BYTE* bits = bits_; bits_ = b->bits_; b->bits_ = bits;
    HDC dc = dc_; dc_ = b->dc_; b->dc_ = dc;
    HGDIOBJ old = oldBitmap_; oldBitmap_ = b->oldBitmap_; b->oldBitmap_ = old;
    Palette* tp = tablePalette_; tablePalette_ = b->tablePalette_; b->tablePalette_ = tp;
    unsigned tv = tableVersion_; tableVersion_ = b->tableVersion_; b->tableVersion_ = tv;
    LogFirstUse("Surface::Flip");
    owner_->PresentNow(this);
    return DD_OK;
}

// ---------------------------------------------------------------- Palette / Clipper bodies

Palette::Palette(DirectDraw* owner, DWORD caps, const PALETTEENTRY* entries) : owner_(owner), caps_(caps) {
    owner_->AddRef();
    std::memcpy(entries_, entries, sizeof(entries_));
}

Palette::~Palette() {
    Log("palette released");
    owner_->Release();
}

STDMETHODIMP Palette::SetEntries(DWORD, DWORD start, DWORD count, LPPALETTEENTRY entries) {
    if (!entries || start >= 256 || count > 256 - start) return DDERR_INVALIDPARAMS;
    std::memcpy(entries_ + start, entries, count * sizeof(PALETTEENTRY));
    version_ = ++g_paletteVersion;
    owner_->OnPaletteChanged(this);
    return DD_OK;
}

Clipper::Clipper(DirectDraw* owner) : owner_(owner) { owner_->AddRef(); }
Clipper::~Clipper() {
    Log("clipper released");
    owner_->Release();
}

// ---------------------------------------------------------------- DirectDraw bodies

Palette* DirectDraw::PrimaryPalette() const { return primary_ ? primary_->palette_ : nullptr; }

void DirectDraw::OnPaletteChanged(Palette* palette) {
    if (primary_ && primary_->palette_ == palette) Present(primary_);
}

void DirectDraw::Present(Surface* surface) {
    if (surface != primary_) return;
    LARGE_INTEGER now;
    LARGE_INTEGER frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    const LONGLONG interval = frequency.QuadPart / (desktop_.refreshRate ? desktop_.refreshRate : 60);
    if (now.QuadPart - lastPresent_ < interval) {
        pending_ = true;
        return;
    }
    PresentNow(surface);
}

bool DirectDraw::ComputeImageRect(LONG w, LONG h, RECT* dest) {
    RECT client;
    if (!window_ || w <= 0 || h <= 0 || !GetClientRect(window_, &client)) return false;
    const LONG cw = client.right - client.left;
    const LONG ch = client.bottom - client.top;
    if (cw <= 0 || ch <= 0) return false;
    clientWidth_ = cw;
    clientHeight_ = ch;

    // Keep the aspect ratio: fit the game image into the window, centered.
    LONG dw = cw;
    LONG dh = static_cast<LONG>((static_cast<LONGLONG>(h) * cw) / w);
    if (dh > ch) {
        dh = ch;
        dw = static_cast<LONG>((static_cast<LONGLONG>(w) * ch) / h);
    }
    *dest = RECT{(cw - dw) / 2, (ch - dh) / 2, (cw - dw) / 2 + dw, (ch - dh) / 2 + dh};
    return true;
}

void DirectDraw::PresentNow(Surface* surface) {
    pending_ = false;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    lastPresent_ = now.QuadPart;
    if (surface != primary_ || !window_ || !IsWindow(window_)) return;
    HDC source = surface->PrepareDc(surface->palette_);
    if (!source) return;

    const LONG w = surface->Width();
    const LONG h = surface->Height();
    RECT dest;
    if (!ComputeImageRect(w, h, &dest)) return;
    const LONG cw = clientWidth_;
    const LONG ch = clientHeight_;
    const LONG dw = dest.right - dest.left;
    const LONG dh = dest.bottom - dest.top;
    UpdateInputMapping(window_, dest, w, h);

    HDC window = ::GetDC(window_);
    if (!window) return;
    if (clearWindow_ || !EqualRect(&dest, &lastDest_)) {
        PatBlt(window, 0, 0, cw, ch, BLACKNESS);
        lastDest_ = dest;
        clearWindow_ = false;
    }
    const bool filtered = (CrtEnabled() || CrtMenuOpen()) && PresentFiltered(window, surface, dest);
    // A menu that cannot be shown must not keep the keyboard: close it.
    if (!filtered && CrtMenuOpen()) CrtMenuClose();
    if (filtered) {
        // drawn by the filter
    } else if (dw == w && dh == h) {
        BitBlt(window, dest.left, dest.top, w, h, source, 0, 0, SRCCOPY);
    } else {
        SetStretchBltMode(window, COLORONCOLOR);
        StretchBlt(window, dest.left, dest.top, dw, dh, source, 0, 0, w, h, SRCCOPY);
    }
    ::ReleaseDC(window_, window);
}

bool DirectDraw::PresentFiltered(HDC window, Surface* surface, const RECT& dest) {
    const LONG dw = dest.right - dest.left;
    const LONG dh = dest.bottom - dest.top;
    if (!surface->bits_ || !surface->palette_ || dw <= 0 || dh <= 0) return false;
    if (!crtDib_ || crtWidth_ != dw || crtHeight_ != dh) {
        if (crtDc_ && crtOld_) SelectObject(crtDc_, crtOld_);
        if (crtDib_) DeleteObject(crtDib_);
        crtDib_ = nullptr;
        crtBits_ = nullptr;
        crtOld_ = nullptr;
        BITMAPINFO info = {};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = dw;
        info.bmiHeader.biHeight = -dh;  // top-down
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        crtDib_ = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        crtBits_ = static_cast<BYTE*>(bits);
        if (!crtDc_) crtDc_ = CreateCompatibleDC(nullptr);
        if (!crtDib_ || !crtBits_ || !crtDc_) return false;
        crtOld_ = SelectObject(crtDc_, crtDib_);
        crtWidth_ = dw;
        crtHeight_ = dh;
        Log("CRT filter buffer %ldx%ld", dw, dh);
    }
    if (!crtDib_ || !crtBits_ || !crtDc_) return false;
    RGBQUAD colors[256];
    const PALETTEENTRY* entries = surface->palette_->Entries();
    for (int i = 0; i < 256; ++i) {
        colors[i].rgbRed = entries[i].peRed;
        colors[i].rgbGreen = entries[i].peGreen;
        colors[i].rgbBlue = entries[i].peBlue;
        colors[i].rgbReserved = 0;
    }
    GdiFlush();  // GDI drawing of the last frame (menu text) must be done before the CPU writes
    CrtRender(surface->bits_, surface->pitch_, surface->Width(), surface->Height(), colors, dw, dh, crtBits_,
              dw * 4);
    CrtMenuDraw(crtDc_, crtBits_, dw, dh, dw * 4, dest.left, dest.top);
    BitBlt(window, dest.left, dest.top, dw, dh, crtDc_, 0, 0, SRCCOPY);
    return true;
}

STDMETHODIMP DirectDraw::CreateSurface(LPDDSURFACEDESC2 desc, LPDIRECTDRAWSURFACE7* surface, IUnknown* outer) {
    if (!desc || !surface) return DDERR_INVALIDPARAMS;
    if (outer) return CLASS_E_NOAGGREGATION;
    *surface = nullptr;
    const DWORD caps = (desc->dwFlags & DDSD_CAPS) ? desc->ddsCaps.dwCaps : 0;

    if ((desc->dwFlags & DDSD_PIXELFORMAT) && desc->ddpfPixelFormat.dwRGBBitCount != 8) {
        Log("CreateSurface with %lu bpp rejected (only 8 bpp is emulated)", desc->ddpfPixelFormat.dwRGBBitCount);
        return DDERR_INVALIDPIXELFORMAT;
    }

    if (caps & DDSCAPS_PRIMARYSURFACE) {
        const LONG width = static_cast<LONG>(modeWidth_ ? modeWidth_ : desktop_.width);
        const LONG height = static_cast<LONG>(modeHeight_ ? modeHeight_ : desktop_.height);
        Surface* primary = new Surface(this, caps | DDSCAPS_FRONTBUFFER | DDSCAPS_VISIBLE, width, height);
        if (!primary->IsValid()) {
            primary->Release();
            return DDERR_OUTOFMEMORY;
        }
        if ((desc->dwFlags & DDSD_BACKBUFFERCOUNT) && desc->dwBackBufferCount > 0) {
            if (desc->dwBackBufferCount > 1) Log("CreateSurface: %lu back buffers requested, 1 emulated",
                                                 desc->dwBackBufferCount);
            const DWORD backCaps = (caps & ~(DDSCAPS_PRIMARYSURFACE | DDSCAPS_VISIBLE)) | DDSCAPS_BACKBUFFER;
            Surface* back = new Surface(this, backCaps, width, height);
            if (!back->IsValid()) {
                back->Release();
                primary->Release();
                return DDERR_OUTOFMEMORY;
            }
            primary->AttachBackBuffer(back);
        }
        primary_ = primary;
        g_current = this;
        clearWindow_ = true;
        Log("CreateSurface: primary %ldx%ld%s", width, height, primary->back_ ? " + back buffer" : "");
        *surface = primary;
        return DD_OK;
    }

    if (!(desc->dwFlags & DDSD_WIDTH) || !(desc->dwFlags & DDSD_HEIGHT) || desc->dwWidth == 0 ||
        desc->dwHeight == 0 || desc->dwWidth > 16384 || desc->dwHeight > 16384) {
        return DDERR_INVALIDPARAMS;
    }
    Surface* plain = new Surface(this, caps | DDSCAPS_SYSTEMMEMORY, static_cast<LONG>(desc->dwWidth),
                                 static_cast<LONG>(desc->dwHeight));
    if (!plain->IsValid()) {
        plain->Release();
        return DDERR_OUTOFMEMORY;
    }
    if (desc->dwFlags & DDSD_CKSRCBLT) plain->SetColorKey(DDCKEY_SRCBLT, &desc->ddckCKSrcBlt);
    Log("CreateSurface: %lux%lu caps=0x%lX", desc->dwWidth, desc->dwHeight, caps);
    *surface = plain;
    return DD_OK;
}

STDMETHODIMP DirectDraw::GetDisplayMode(LPDDSURFACEDESC2 desc) {
    if (!desc) return DDERR_INVALIDPARAMS;
    std::memset(desc, 0, sizeof(*desc));
    desc->dwSize = sizeof(*desc);
    desc->dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_PIXELFORMAT | DDSD_REFRESHRATE;
    desc->dwWidth = modeWidth_ ? modeWidth_ : desktop_.width;
    desc->dwHeight = modeHeight_ ? modeHeight_ : desktop_.height;
    desc->lPitch = static_cast<LONG>((desc->dwWidth + 3) & ~3u);
    desc->dwRefreshRate = desktop_.refreshRate;
    FillPixelFormat8(&desc->ddpfPixelFormat);
    return DD_OK;
}

STDMETHODIMP DirectDraw::EnumDisplayModes(DWORD, LPDDSURFACEDESC2, LPVOID context, LPDDENUMMODESCALLBACK2 callback) {
    if (!callback) return DDERR_INVALIDPARAMS;
    Log("EnumDisplayModes");
    DWORD width = 0, height = 0, refresh = 0;
    for (DWORD i = 0; GetEmulatedMode(i, &width, &height, &refresh); ++i) {
        DDSURFACEDESC2 desc = {};
        desc.dwSize = sizeof(desc);
        desc.dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_PIXELFORMAT | DDSD_REFRESHRATE;
        desc.dwWidth = width;
        desc.dwHeight = height;
        desc.lPitch = static_cast<LONG>((width + 3) & ~3u);
        desc.dwRefreshRate = refresh;
        FillPixelFormat8(&desc.ddpfPixelFormat);
        if (callback(&desc, context) == DDENUMRET_CANCEL) break;
    }
    return DD_OK;
}

}  // namespace

bool GetEmulatedMode(DWORD index, DWORD* width, DWORD* height, DWORD* refreshRate) {
    // Common sizes that fit on the desktop, then the desktop size itself (last).
    static const DWORD kSizes[][2] = {
        {640, 480},   {800, 600},   {1024, 768},  {1152, 864},  {1280, 720},  {1280, 800},
        {1280, 960},  {1280, 1024}, {1366, 768},  {1440, 900},  {1536, 864},  {1600, 900},
        {1600, 1000}, {1600, 1200},
        {1680, 1050}, {1920, 1080}, {1920, 1200}, {2560, 1080}, {2560, 1440}, {3440, 1440},
        {3840, 2160}, {5120, 1440},
    };
    // The game's dirty-rectangle grid at 0x010C0E40 is 25 x 150 cells of 64 x 8
    // pixels, so it can draw at most 1600 x 1200 (3840 x 2160 with the large
    // screen patches); its menu (0x004C2510) applies the same limits and wants
    // width % 32 == 0 and height % 8 == 0. Larger modes would overrun the grid,
    // so they are never offered.
    auto fitsGame = [](DWORD w, DWORD h) {
        return w >= 640 && static_cast<long>(w) <= g_options.maxWidth && h >= 480 &&
               static_cast<long>(h) <= g_options.maxHeight && w % 32 == 0 && h % 8 == 0;
    };
    const DesktopMode desktop = QueryDesktopMode();
    DWORD n = 0;
    for (const auto& size : kSizes) {
        if (size[0] > desktop.width || size[1] > desktop.height || !fitsGame(size[0], size[1])) continue;
        if (size[0] == desktop.width && size[1] == desktop.height) continue;  // listed last
        if (n++ == index) {
            *width = size[0];
            *height = size[1];
            *refreshRate = desktop.refreshRate;
            return true;
        }
    }
    if (n != index || !fitsGame(desktop.width, desktop.height)) return false;
    *width = desktop.width;
    *height = desktop.height;
    *refreshRate = desktop.refreshRate;
    return true;
}

void RepaintEmulatedScreen() {
    if (g_current) g_current->Repaint();
}

HRESULT CreateEmulatedDirectDraw(void** directDraw) {
    if (!directDraw) return DDERR_INVALIDPARAMS;
    // Redirect the game's cursor and display-mode imports before it lists modes.
    InstallInputHooks(nullptr);
    *directDraw = static_cast<IDirectDraw7*>(new DirectDraw());
    return DD_OK;
}

}  // namespace csl
