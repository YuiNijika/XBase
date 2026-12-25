#pragma once

#include <windows.h>

// Shared pure-Win32 boot log line writer for the tiny proxy shims.
// Appends to <game>\XBase\Logs\Boot.log without truncating prior sessions.
namespace XBase::ShimBoot {

inline void Append(const wchar_t* tag, const char* message) {
    wchar_t exe[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return;
    wchar_t* slash = wcsrchr(exe, L'\\');
    if (!slash) return;
    const size_t rootLen = static_cast<size_t>(slash - exe) + 1;

    wchar_t dir[MAX_PATH]{};
    wcsncpy_s(dir, exe, rootLen);
    wcsncat_s(dir, L"XBase", _TRUNCATE);
    CreateDirectoryW(dir, nullptr);
    wcsncat_s(dir, L"\\Logs", _TRUNCATE);
    CreateDirectoryW(dir, nullptr);
    wcsncat_s(dir, L"\\Boot.log", _TRUNCATE);

    SYSTEMTIME st{};
    GetLocalTime(&st);
    char narrowTag[64]{};
    WideCharToMultiByte(CP_UTF8, 0, tag, -1, narrowTag, sizeof(narrowTag), nullptr, nullptr);
    char line[1024]{};
    const int len = wsprintfA(line,
        "[%04d-%02d-%02d %02d:%02d:%02d.%03d] [INFO] [%s] %s\r\n",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
        narrowTag, message ? message : "");
    if (len <= 0) return;

    HANDLE file = CreateFileW(dir, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(file, line, static_cast<DWORD>(len), &written, nullptr);
    CloseHandle(file);
}

} // namespace XBase::ShimBoot
