// Minimal text log. See log.h.
#include <windows.h>
#include <cstdarg>
#include <cstdio>

#include "log.h"

namespace csl {

static HANDLE g_logFile = INVALID_HANDLE_VALUE;

void LogOpen(const wchar_t* path, bool enabled) {
    if (!enabled || g_logFile != INVALID_HANDLE_VALUE) return;
    // The log is recreated on every start so it never grows without limit.
    g_logFile = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

void Log(const char* format, ...) {
    if (g_logFile == INVALID_HANDLE_VALUE) return;

    SYSTEMTIME utc;
    GetSystemTime(&utc);

    char line[512];
    int used = _snprintf_s(line, sizeof(line), _TRUNCATE, "%04u-%02u-%02u %02u:%02u:%02u UTC  ",
                           utc.wYear, utc.wMonth, utc.wDay, utc.wHour, utc.wMinute, utc.wSecond);
    if (used < 0) return;

    va_list args;
    va_start(args, format);
    // Keep two bytes free for the line ending.
    const size_t room = sizeof(line) - 2 - used;
    int body = _vsnprintf_s(line + used, room, _TRUNCATE, format, args);
    va_end(args);
    used = body < 0 ? static_cast<int>(sizeof(line)) - 3 : used + body;

    line[used++] = '\r';
    line[used++] = '\n';
    DWORD written = 0;
    WriteFile(g_logFile, line, static_cast<DWORD>(used), &written, nullptr);
}

void LogClose() {
    if (g_logFile == INVALID_HANDLE_VALUE) return;
    CloseHandle(g_logFile);
    g_logFile = INVALID_HANDLE_VALUE;
}

}  // namespace csl
