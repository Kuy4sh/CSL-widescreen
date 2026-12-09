// In-game CRT filter menu. Ctrl+F11 opens and closes it; it is used with the
// mouse (click - / +, or the wheel over a row), because the game also reads the
// keyboard through DirectInput and window messages cannot keep keys from it.
// Input comes from the game window's own messages (no hook); the menu is drawn
// into the filtered image.
#include <windows.h>
#include <windowsx.h>

#include <cwchar>

#include "crt.h"
#include "log.h"

namespace csl {
namespace {

enum Row { kFilter, kScanlines, kMask, kVignette, kScanSize, kReset, kClose, kRowCount };
enum Part { kNone, kMinus, kPlus, kWholeRow };

// Character columns of a row: "  Label              [-]  value [+]" (see RowText).
constexpr int kColumns = 36;
constexpr int kMinusColumn = 21;  // "[-]" in columns 21-23
constexpr int kValueColumn = 25;  // value right-aligned in columns 25-30
constexpr int kPlusColumn = 32;   // "[+]" in columns 32-34

bool g_open = false;
bool g_f11Down = false;  // Ctrl+F11 press taken by the menu: its key-up is taken too
bool g_clickTaken = false;  // a button press inside the menu: its release is taken too
int g_hoverRow = -1;
int g_hoverPart = kNone;
wchar_t g_iniPath[MAX_PATH] = {};
CrtSettings g_atOpen;  // settings when the menu opened: saved only if changed

HFONT g_font = nullptr;
int g_fontHeight = 0;

// Layout of the last drawn menu, in window client coordinates.
struct Layout {
    bool valid = false;
    RECT box = {};
    int textLeft = 0;
    int firstRowTop = 0;
    int lineHeight = 1;
    int charWidth = 1;
};
Layout g_layout;

int Clamp(int value, int low, int high) { return value < low ? low : (value > high ? high : value); }

void Save() {
    if (!g_iniPath[0]) return;
    const CrtSettings s = CrtGetSettings();
    if (s.enabled == g_atOpen.enabled && s.scanlines == g_atOpen.scanlines && s.mask == g_atOpen.mask &&
        s.vignette == g_atOpen.vignette && s.scanSize == g_atOpen.scanSize) {
        return;  // nothing changed
    }
    wchar_t text[16];
    bool ok = WritePrivateProfileStringW(L"CRT", L"Filter", s.enabled ? L"1" : L"0", g_iniPath) != FALSE;
    swprintf(text, 16, L"%d", s.scanlines);
    ok = WritePrivateProfileStringW(L"CRT", L"Scanlines", text, g_iniPath) && ok;
    swprintf(text, 16, L"%d", s.mask);
    ok = WritePrivateProfileStringW(L"CRT", L"Mask", text, g_iniPath) && ok;
    swprintf(text, 16, L"%d", s.vignette);
    ok = WritePrivateProfileStringW(L"CRT", L"Vignette", text, g_iniPath) && ok;
    swprintf(text, 16, L"%d", s.scanSize);
    ok = WritePrivateProfileStringW(L"CRT", L"ScanlineSize", text, g_iniPath) && ok;
    Log(ok ? "CRT settings saved: filter %d, scanlines %d, mask %d, vignette %d, size %d"
           : "CRT settings not saved (ini not writable): filter %d, scanlines %d, mask %d, vignette %d, size %d",
        s.enabled ? 1 : 0, s.scanlines, s.mask, s.vignette, s.scanSize);
}

void Close() {
    g_open = false;
    g_layout.valid = false;
    g_hoverRow = -1;
    g_hoverPart = kNone;
    Save();
}

// -1 / +1 on a row.
void Change(int row, int direction) {
    CrtSettings s = CrtGetSettings();
    switch (row) {
        case kFilter: s.enabled = !s.enabled; break;
        case kScanlines: s.scanlines = Clamp(s.scanlines + direction * 5, 0, kCrtMaxAmount); break;
        case kMask: s.mask = Clamp(s.mask + direction * 2, 0, kCrtMaxAmount); break;
        case kVignette: s.vignette = Clamp(s.vignette + direction * 5, 0, kCrtMaxAmount); break;
        case kScanSize: s.scanSize = Clamp(s.scanSize + direction, 0, kCrtMaxScanSize); break;
        default: return;
    }
    CrtSetSettings(s);
}

void Reset() {
    CrtSettings s;  // default amounts
    s.enabled = CrtEnabled();
    CrtSetSettings(s);
}

bool HasButtons(int row) { return row >= kFilter && row <= kScanSize; }

// Which row and part of the menu a client point is on; false outside the box.
bool HitTest(POINT point, int* row, int* part) {
    *row = -1;
    *part = kNone;
    if (!g_layout.valid || !PtInRect(&g_layout.box, point)) return false;
    const Layout& l = g_layout;
    if (point.y >= l.firstRowTop) {
        const int index = (point.y - l.firstRowTop) / l.lineHeight;
        if (index >= 0 && index < kRowCount) {
            *row = index;
            const int column = (point.x - l.textLeft) / l.charWidth;
            if (!HasButtons(index)) {
                *part = kWholeRow;
            } else if (column >= kMinusColumn && column < kMinusColumn + 3) {
                *part = kMinus;
            } else if (column >= kPlusColumn && column < kPlusColumn + 3) {
                *part = kPlus;
            } else if (index == kFilter) {
                *part = kWholeRow;  // the whole Filter row switches it
            }
        }
    }
    return true;
}

void Click(int row, int part) {
    if (row < 0) return;
    if (row == kReset && part == kWholeRow) {
        Reset();
    } else if (row == kClose && part == kWholeRow) {
        Close();
    } else if (part == kMinus) {
        Change(row, -1);
    } else if (part == kPlus || (row == kFilter && part == kWholeRow)) {
        Change(row, +1);
    }
}

void RowText(int row, wchar_t* line, size_t size) {
    const CrtSettings s = CrtGetSettings();
    wchar_t value[16] = L"";
    const wchar_t* label = L"";
    switch (row) {
        case kFilter:
            label = L"Filter";
            wcscpy_s(value, 16, s.enabled ? L"On" : L"Off");
            break;
        case kScanlines:
            label = L"Scanlines";
            swprintf(value, 16, L"%d", s.scanlines);
            break;
        case kMask:
            label = L"Mask";
            swprintf(value, 16, L"%d", s.mask);
            break;
        case kVignette:
            label = L"Vignette";
            swprintf(value, 16, L"%d", s.vignette);
            break;
        case kScanSize:
            label = L"Scanline size";
            if (s.scanSize == 0) {
                wcscpy_s(value, 16, L"Auto");
            } else {
                swprintf(value, 16, L"%d", s.scanSize);
            }
            break;
        case kReset:
            swprintf(line, size, L"  %-*s", kColumns - 2, L"Reset to defaults");
            return;
        default:
            swprintf(line, size, L"  %-*s", kColumns - 2, L"Save and close");
            return;
    }
    // Columns: 0-1 margin, 2-20 label, 21-23 [-], 25-30 value, 32-34 [+].
    swprintf(line, size, L"  %-19s[-] %6s [+]", label, value);
}

}  // namespace

void CrtMenuSetIniPath(const wchar_t* path) {
    if (path) wcsncpy_s(g_iniPath, MAX_PATH, path, _TRUNCATE);
}

bool CrtMenuOpen() { return g_open; }

void CrtMenuClose() {
    if (g_open) Close();
}

bool CrtMenuDeactivate() {
    g_clickTaken = false;  // the release of a taken click may never come
    if (!g_open) return false;
    Close();
    return true;
}

bool CrtMenuHoldsButton() { return g_clickTaken; }

bool CrtMenuHandleKey(UINT message, WPARAM key, LPARAM lParam, bool* repaint) {
    *repaint = false;
    if (key != VK_F11) return false;
    if (message == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000)) {
        if ((lParam & (1 << 30)) == 0) {  // ignore auto-repeat
            if (g_open) {
                Close();
            } else {
                g_open = true;
                g_atOpen = CrtGetSettings();
                Log("CRT menu opened");
            }
            *repaint = true;
        }
        g_f11Down = true;
        return true;
    }
    if (message == WM_KEYUP && g_f11Down) {
        g_f11Down = false;
        return true;
    }
    return false;
}

bool CrtMenuHandleMouse(HWND window, UINT message, WPARAM wParam, LPARAM lParam, bool* repaint) {
    *repaint = false;
    // A new press starts over: a release that never came must not swallow a later one.
    if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) g_clickTaken = false;
    if (!g_open) {
        // "Save and close" was clicked: its release belongs to the menu too.
        if (message == WM_LBUTTONUP && g_clickTaken) {
            g_clickTaken = false;
            return true;
        }
        return false;
    }
    POINT point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    const bool wheel = message == WM_MOUSEWHEEL;
    if (wheel && !ScreenToClient(window, &point)) return false;  // wheel: screen coordinates

    int row = -1;
    int part = kNone;
    const bool inside = HitTest(point, &row, &part);

    if (message == WM_MOUSEMOVE) {
        if (row != g_hoverRow || part != g_hoverPart) {
            g_hoverRow = row;
            g_hoverPart = part;
            *repaint = true;
        }
        return false;  // the game keeps tracking the cursor
    }
    if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
        if (!inside) return false;
        g_clickTaken = true;
        Click(row, part);
        *repaint = true;
        return true;
    }
    if (message == WM_LBUTTONUP && g_clickTaken) {
        g_clickTaken = false;
        return true;
    }
    if (wheel) {
        if (!inside) return false;
        const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        if (HasButtons(row) && delta != 0) {
            Change(row, delta > 0 ? +1 : -1);
            *repaint = true;
        }
        return true;
    }
    // Other buttons inside the menu do not reach the game either.
    if (inside && message >= WM_RBUTTONDOWN && message <= WM_MBUTTONDBLCLK) return true;
    return false;
}

void CrtMenuDraw(HDC dc, BYTE* bits, int width, int height, int pitch, int originX, int originY) {
    if (!g_open || !dc || !bits || width <= 0 || height <= 0) return;

    const int fontHeight = Clamp(height / 40, 14, 64);
    if (!g_font || g_fontHeight != fontHeight) {
        if (g_font) DeleteObject(g_font);
        g_font = CreateFontW(-fontHeight, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN,
                             L"Consolas");
        g_fontHeight = fontHeight;
    }
    const HGDIOBJ oldFont = g_font ? SelectObject(dc, g_font) : nullptr;

    // Layout: title, rows, blank, help; fixed-pitch columns.
    TEXTMETRICW metrics = {};
    GetTextMetricsW(dc, &metrics);
    // Width of one character as drawn (the hit test relies on fixed columns).
    SIZE extent = {};
    const int charWidth = GetTextExtentPoint32W(dc, L"0000000000", 10, &extent) && extent.cx >= 10
                              ? extent.cx / 10
                              : (metrics.tmAveCharWidth > 0 ? metrics.tmAveCharWidth : fontHeight / 2);
    const int lineHeight = (metrics.tmHeight > 0 ? metrics.tmHeight : fontHeight) + fontHeight / 4;
    const int lines = 1 + kRowCount + 2;
    const int padding = fontHeight;
    const int boxWidth = Clamp(kColumns * charWidth + 2 * padding, 1, width);
    const int boxHeight = Clamp(lines * lineHeight + 2 * padding, 1, height);
    const int left = (width - boxWidth) / 2;
    const int top = (height - boxHeight) / 2;
    const int textLeft = left + padding;
    const int firstRowTop = top + padding + lineHeight;

    g_layout.box = RECT{originX + left, originY + top, originX + left + boxWidth, originY + top + boxHeight};
    g_layout.textLeft = originX + textLeft;
    g_layout.firstRowTop = originY + firstRowTop;
    g_layout.lineHeight = lineHeight > 0 ? lineHeight : 1;
    g_layout.charWidth = charWidth > 0 ? charWidth : 1;
    g_layout.valid = true;

    // Darken the box area to a quarter (CPU, before any GDI drawing on it).
    GdiFlush();
    for (int y = top; y < top + boxHeight; ++y) {
        auto row = reinterpret_cast<DWORD*>(bits + static_cast<size_t>(y) * pitch);
        for (int x = left; x < left + boxWidth; ++x) row[x] = (row[x] >> 2) & 0x003F3F3F;
    }

    const RECT frame = {left, top, left + boxWidth, top + boxHeight};
    if (HBRUSH border = CreateSolidBrush(RGB(150, 150, 150))) {
        FrameRect(dc, &frame, border);
        DeleteObject(border);
    }

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    const wchar_t* title = L"CRT FILTER";
    const int titleLength = static_cast<int>(wcslen(title));
    TextOutW(dc, left + (boxWidth - titleLength * charWidth) / 2, top + padding, title, titleLength);

    const COLORREF normal = RGB(220, 220, 220);
    const COLORREF hover = RGB(255, 200, 80);
    for (int row = 0; row < kRowCount; ++row) {
        wchar_t line[64];
        RowText(row, line, 64);
        const int y = firstRowTop + row * lineHeight;
        const int length = static_cast<int>(wcslen(line));
        const bool rowHover = row == g_hoverRow;
        if (HasButtons(row) && rowHover && g_hoverPart != kWholeRow && g_hoverPart != kNone) {
            // Light only the button under the cursor.
            SetTextColor(dc, normal);
            TextOutW(dc, textLeft, y, line, length);
            const int column = g_hoverPart == kMinus ? kMinusColumn : kPlusColumn;
            SetTextColor(dc, hover);
            TextOutW(dc, textLeft + column * charWidth, y, line + column, 3);
        } else {
            SetTextColor(dc, rowHover && g_hoverPart != kNone ? hover : normal);
            TextOutW(dc, textLeft, y, line, length);
        }
    }
    SetTextColor(dc, RGB(160, 160, 160));
    const wchar_t* help = L"Click - / + or use the wheel";
    const int helpLength = static_cast<int>(wcslen(help));
    TextOutW(dc, left + (boxWidth - helpLength * charWidth) / 2, firstRowTop + (kRowCount + 1) * lineHeight, help,
             helpLength);

    if (oldFont) SelectObject(dc, oldFont);
    GdiFlush();
}

}  // namespace csl
