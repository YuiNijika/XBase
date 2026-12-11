#include "BootLog.h"

#include <windows.h>

#include <string>

namespace XBase::Loader {
namespace {

std::wstring BootLogPath() {
    wchar_t exe[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    std::wstring path(exe, length);
    const std::size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    const std::wstring base = path.substr(0, slash + 1);

    // 统一放到 <game>\XBase\Logs\XBase_Boot.log；这里不依赖 Platform，直接建目录。
    const std::wstring xbaseDir = base + L"XBase";
    const std::wstring logsDir = xbaseDir + L"\\Logs";
    CreateDirectoryW(xbaseDir.c_str(), nullptr);
    CreateDirectoryW(logsDir.c_str(), nullptr);
    return logsDir + L"\\XBase_Boot.log";
}

} // namespace

void BootLog(const char* message) {
    static bool firstWrite = true;
    const std::wstring path = BootLogPath();
    if (path.empty()) return;

    const DWORD disposition = firstWrite ? CREATE_ALWAYS : OPEN_ALWAYS;
   firstWrite = false;
    HANDLE file = CreateFileW(
        path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, disposition, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;

    std::string line = "[XBase.boot] ";
    line += message ? message : "";
    line += "\r\n";

    DWORD written = 0;
    SetFilePointer(file, 0, nullptr, FILE_END);
    WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    CloseHandle(file);
}

} // namespace XBase::Loader
