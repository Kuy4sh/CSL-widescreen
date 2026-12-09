// DirectDraw proxy exports.
// Windows loads this ddraw.dll from the game folder instead of the system one.
// Every export forwards unchanged to the real ddraw.dll in the system folder,
// which is loaded on first use (never from DllMain).
#include <windows.h>

#include <ddraw.h>

#include "ddraw_emu.h"
#include "log.h"
#include "options.h"

namespace {

HMODULE g_realDdraw = nullptr;
INIT_ONCE g_loadOnce = INIT_ONCE_STATIC_INIT;

BOOL CALLBACK LoadRealDdraw(PINIT_ONCE, PVOID, PVOID*) {
    wchar_t path[MAX_PATH];
    UINT length = GetSystemDirectoryW(path, MAX_PATH);
    if (length == 0 || length > MAX_PATH - 12) return TRUE;
    lstrcatW(path, L"\\ddraw.dll");
    g_realDdraw = LoadLibraryW(path);
    csl::Log("system ddraw.dll %s", g_realDdraw ? "loaded" : "could not be loaded");

    // Desktop mode, logged here (first DirectDraw call) rather than in DllMain.
    DEVMODEW mode = {};
    mode.dmSize = sizeof(mode);
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode)) {
        csl::Log("desktop: %lux%lu, %lu bpp, %lu Hz", mode.dmPelsWidth, mode.dmPelsHeight,
                 mode.dmBitsPerPel, mode.dmDisplayFrequency);
    }
    return TRUE;
}

FARPROC RealProc(const char* name) {
    InitOnceExecuteOnce(&g_loadOnce, LoadRealDdraw, nullptr, nullptr);
    return g_realDdraw ? GetProcAddress(g_realDdraw, name) : nullptr;
}

constexpr HRESULT kGenericError = static_cast<HRESULT>(0x80004005L);  // E_FAIL

}  // namespace

// The system library is never freed: the game may still hold DirectDraw
// objects while the process shuts down.

// The exported names are mapped to these functions in ddraw.def.
extern "C" {

HRESULT WINAPI Proxy_DirectDrawCreate(void* guid, void** directDraw, void* outer) {
    using Fn = HRESULT(WINAPI*)(void*, void**, void*);
    auto real = reinterpret_cast<Fn>(RealProc("DirectDrawCreate"));
    return real ? real(guid, directDraw, outer) : kGenericError;
}

HRESULT WINAPI Proxy_DirectDrawCreateEx(void* guid, void** directDraw, const void* iid, void* outer) {
    if (csl::g_options.emulateDirectDraw) {
        if (!directDraw || !iid || outer) return DDERR_INVALIDPARAMS;
        if (*static_cast<const IID*>(iid) != IID_IDirectDraw7) {
            csl::Log("DirectDrawCreateEx: unexpected interface, emulation not used");
        } else {
            return csl::CreateEmulatedDirectDraw(directDraw);
        }
    }
    using Fn = HRESULT(WINAPI*)(void*, void**, const void*, void*);
    auto real = reinterpret_cast<Fn>(RealProc("DirectDrawCreateEx"));
    return real ? real(guid, directDraw, iid, outer) : kGenericError;
}

HRESULT WINAPI Proxy_DirectDrawCreateClipper(DWORD flags, void** clipper, void* outer) {
    using Fn = HRESULT(WINAPI*)(DWORD, void**, void*);
    auto real = reinterpret_cast<Fn>(RealProc("DirectDrawCreateClipper"));
    return real ? real(flags, clipper, outer) : kGenericError;
}

HRESULT WINAPI Proxy_DirectDrawEnumerateA(void* callback, void* context) {
    using Fn = HRESULT(WINAPI*)(void*, void*);
    auto real = reinterpret_cast<Fn>(RealProc("DirectDrawEnumerateA"));
    return real ? real(callback, context) : kGenericError;
}

HRESULT WINAPI Proxy_DirectDrawEnumerateW(void* callback, void* context) {
    using Fn = HRESULT(WINAPI*)(void*, void*);
    auto real = reinterpret_cast<Fn>(RealProc("DirectDrawEnumerateW"));
    return real ? real(callback, context) : kGenericError;
}

HRESULT WINAPI Proxy_DirectDrawEnumerateExA(void* callback, void* context, DWORD flags) {
    using Fn = HRESULT(WINAPI*)(void*, void*, DWORD);
    auto real = reinterpret_cast<Fn>(RealProc("DirectDrawEnumerateExA"));
    return real ? real(callback, context, flags) : kGenericError;
}

HRESULT WINAPI Proxy_DirectDrawEnumerateExW(void* callback, void* context, DWORD flags) {
    using Fn = HRESULT(WINAPI*)(void*, void*, DWORD);
    auto real = reinterpret_cast<Fn>(RealProc("DirectDrawEnumerateExW"));
    return real ? real(callback, context, flags) : kGenericError;
}

}  // extern "C"
