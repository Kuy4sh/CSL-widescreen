// Minimal text log written next to the game executable (recreated on each start).
// Timestamps are UTC so the log never reveals the local time zone.
#pragma once

namespace csl {

// Opens (or creates) the log file. Does nothing when enabled is false.
void LogOpen(const wchar_t* path, bool enabled);

// Writes one formatted line (printf-style). No-op when the log is closed.
void Log(const char* format, ...);

void LogClose();

}  // namespace csl
