#pragma once

#include <QString>

namespace CrashLogger {

// Installs Qt message handler and OS crash handler (Win32 SEH / POSIX signals)
// writing diagnostic crash logs into `<dataDir>/crash.log`.
void install(const QString &dataDir);

// Returns the absolute path of the active crash log file.
QString logFilePath();

} // namespace CrashLogger
