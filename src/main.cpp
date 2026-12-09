// Entry point of the mod (loaded by the game as ddraw.dll).
// On load it reads csl-widescreen.ini and checks that the host is the supported
// Loco.exe build. If the ini file is missing, disabled, or the executable does
// not match, the mod stays passive and only forwards DirectDraw calls to the
// system ddraw.dll.
#include <windows.h>
#include <cstdint>

#include "crashlog.h"
#include "crt.h"
#include "largescreen.h"
#include "log.h"
#include "options.h"

namespace csl {
Options g_options;
}  // namespace csl

namespace {

// Supported executable: Steam Loco.exe, file version 4.2.39.0.
constexpr std::uintptr_t kImageBase = 0x00400000;
constexpr DWORD kTimeDateStamp = 0x40B1CB95;
constexpr DWORD kSizeOfImage = 0x00CCC000;

struct Settings {
    bool enabled = false;
    bool log = false;
    bool borderless = false;
    bool largeScreen = false;
    csl::CrtSettings crt;
};

// Builds "<folder of this DLL>\<fileName>".
bool PathNextToModule(HMODULE module, const wchar_t* fileName, wchar_t* out, DWORD size) {
    DWORD length = GetModuleFileNameW(module, out, size);
    if (length == 0 || length >= size) return false;
    wchar_t* slash = out + length;
    while (slash > out && slash[-1] != L'\\' && slash[-1] != L'/') --slash;
    *slash = L'\0';
    if (lstrlenW(out) + lstrlenW(fileName) >= static_cast<int>(size)) return false;
    lstrcatW(out, fileName);
    return true;
}

Settings ReadSettings(const wchar_t* iniPath) {
    Settings settings;
    if (GetFileAttributesW(iniPath) == INVALID_FILE_ATTRIBUTES) return settings;  // no ini: stay passive
    // Missing or misspelled keys read as 0, so a damaged ini never turns features on.
    settings.enabled = GetPrivateProfileIntW(L"General", L"Enabled", 0, iniPath) == 1;
    settings.log = GetPrivateProfileIntW(L"General", L"Log", 0, iniPath) == 1;
    settings.borderless = GetPrivateProfileIntW(L"Display", L"Borderless", 0, iniPath) == 1;
    settings.largeScreen = GetPrivateProfileIntW(L"Display", L"LargeScreen", 0, iniPath) == 1;
    // CRT filter: off unless Filter=1; the amounts default to the soft preset.
    settings.crt.enabled = GetPrivateProfileIntW(L"CRT", L"Filter", 0, iniPath) == 1;
    settings.crt.scanlines = GetPrivateProfileIntW(L"CRT", L"Scanlines", 15, iniPath);
    settings.crt.mask = GetPrivateProfileIntW(L"CRT", L"Mask", 4, iniPath);
    settings.crt.vignette = GetPrivateProfileIntW(L"CRT", L"Vignette", 15, iniPath);
    settings.crt.scanSize = GetPrivateProfileIntW(L"CRT", L"ScanlineSize", 0, iniPath);
    auto clamp = [](int value, int high) { return value < 0 ? 0 : (value > high ? high : value); };
    settings.crt.scanlines = clamp(settings.crt.scanlines, csl::kCrtMaxAmount);
    settings.crt.mask = clamp(settings.crt.mask, csl::kCrtMaxAmount);
    settings.crt.vignette = clamp(settings.crt.vignette, csl::kCrtMaxAmount);
    settings.crt.scanSize = clamp(settings.crt.scanSize, csl::kCrtMaxScanSize);
    return settings;
}

// Makes the process DPI aware before the game creates its window, so window and
// screen sizes are physical pixels and Windows does not blur-scale the image.
void EnableDpiAwareness() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) return;
    using SetContextFn = BOOL(WINAPI*)(HANDLE);
    auto setContext = reinterpret_cast<SetContextFn>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
    // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = -4 (Windows 10 1703+).
    if (setContext && setContext(reinterpret_cast<HANDLE>(static_cast<LONG_PTR>(-4)))) {
        csl::Log("DPI awareness: per monitor v2");
        return;
    }
    using SetAwareFn = BOOL(WINAPI*)();
    auto setAware = reinterpret_cast<SetAwareFn>(GetProcAddress(user32, "SetProcessDPIAware"));
    csl::Log("DPI awareness: %s", setAware && setAware() ? "system" : "not set");
}

bool IsSupportedGame() {
    auto base = reinterpret_cast<const std::uint8_t*>(GetModuleHandleW(nullptr));
    if (reinterpret_cast<std::uintptr_t>(base) != kImageBase) return false;
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    return nt->Signature == IMAGE_NT_SIGNATURE &&
           nt->FileHeader.TimeDateStamp == kTimeDateStamp &&
           nt->OptionalHeader.SizeOfImage == kSizeOfImage;
}

void Start(HMODULE self) {
    wchar_t iniPath[MAX_PATH];
    wchar_t logPath[MAX_PATH];
    if (!PathNextToModule(self, L"csl-widescreen.ini", iniPath, MAX_PATH)) return;
    if (!PathNextToModule(self, L"csl-widescreen.log", logPath, MAX_PATH)) return;

    const Settings settings = ReadSettings(iniPath);
    csl::LogOpen(logPath, settings.log);
    csl::Log("csl-widescreen loaded");
    if (settings.log) csl::InstallCrashLog();

    if (!settings.enabled) {
        csl::Log("disabled (no ini file or Enabled is not 1): DirectDraw is forwarded only");
        return;
    }
    if (!IsSupportedGame()) {
        csl::Log("unsupported executable: DirectDraw is forwarded only");
        return;
    }
    csl::g_options.emulateDirectDraw = settings.borderless;
    if (settings.borderless) EnableDpiAwareness();
    csl::Log(settings.borderless ? "borderless: DirectDraw emulation on"
                                 : "borderless off: original fullscreen display");
    // The filter needs the emulation (it draws the final image).
    if (settings.borderless) {
        csl::CrtConfigure(settings.crt);
        csl::CrtMenuSetIniPath(iniPath);
        csl::Log("CRT filter: %s (Ctrl+F11 opens its menu)", settings.crt.enabled ? "on" : "off");
    }
    // Runs here, before any game code. Only with the emulation: it is the part
    // that offers and accepts modes above 1600x1200.
    if (settings.borderless && settings.largeScreen && csl::ApplyLargeScreenPatches()) {
        csl::g_options.maxWidth = csl::kLargeMaxWidth;
        csl::g_options.maxHeight = csl::kLargeMaxHeight;
    }
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    // DisableThreadLibraryCalls is not used: it is not recommended with the static CRT (/MT).
    if (reason == DLL_PROCESS_ATTACH) {
        Start(instance);
    } else if (reason == DLL_PROCESS_DETACH) {
        // Only reached on a normal exit; a crash ends the process without it.
        csl::Log("process exit");
        csl::LogClose();
    }
    return TRUE;
}
