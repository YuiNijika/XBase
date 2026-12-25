#include "BootLog.h"

#include "../logging/NativeLog.h"

namespace XBase::Loader {

void BootLog(const char* message) {
    NativeLog::Write("XBase.boot", "INFO", message ? message : "");
}

void BootLogLine(const char* tag, const char* level, const char* message) {
    NativeLog::Write(tag ? tag : "XBase.boot", level ? level : "INFO", message ? message : "");
}

void InstallCrashHandler() {
    NativeLog::Install();
}

void UninstallCrashHandler() {
    NativeLog::Uninstall();
}

} // namespace XBase::Loader
