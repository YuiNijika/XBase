#pragma once

#include <string>
#include <windows.h>

// Per-caller-module config routing for the shared runtime ABI so multiple mods
// inside one XBase.dll never overwrite each other's in-memory config root.
namespace XBase::Config::Detail {

void InitForModule(HMODULE caller, const char* modName);
std::string GetStringForModule(HMODULE caller, const std::string& key, const std::string& def);
void SetStringForModule(HMODULE caller, const std::string& key, const std::string& value);
int GetIntForModule(HMODULE caller, const std::string& key, int def);
void SetIntForModule(HMODULE caller, const std::string& key, int value);
bool GetBoolForModule(HMODULE caller, const std::string& key, bool def);
void SetBoolForModule(HMODULE caller, const std::string& key, bool value);
void SaveForModule(HMODULE caller);

} // namespace XBase::Config::Detail
