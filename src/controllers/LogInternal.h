#pragma once

#include <XBase/Log.h>

#include <windows.h>

// Internal per-caller-module routing used by the shared runtime ABI layer.
// Keeps multiple mods inside one XBase.dll from sharing or closing each other's log files.
namespace XBase::Log::Detail {

void InitForModule(HMODULE caller, const char* modName, const char* filePath);
void WriteForModule(HMODULE caller, Level level, const char* message);
void ShutdownForModule(HMODULE caller);

} // namespace XBase::Log::Detail
