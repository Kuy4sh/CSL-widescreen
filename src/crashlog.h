// Writes the first few access violations of the process to the mod log
// (exception code, faulting module + offset, accessed address). It only
// observes: the exception is always passed on unchanged to the game.
#pragma once

namespace csl {

void InstallCrashLog();

}  // namespace csl
