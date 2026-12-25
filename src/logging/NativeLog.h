#pragma once

#include <windows.h>

namespace XBase::NativeLog {

// Appends one line to <game>\XBase\Logs\Boot.log. Never truncates across sessions.
// Rotates an oversized (>8 MB) previous log to Boot.previous.log once per process.
void Write(const char* tag, const char* level, const char* message);

// Installs process-wide crash and clean-exit logging once per module. Idempotent.
void Install();

// Removes hooks owned by this module before an explicit FreeLibrary. Not called on process exit.
void Uninstall();

// Register an open log file handle so crash context writes reach active logs without locks.
void RegisterChannelHandle(HANDLE handle, bool add);

} // namespace XBase::NativeLog
