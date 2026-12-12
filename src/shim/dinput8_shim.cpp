#include <windows.h>

#include <string>

// dinput8.dll 加载桩：GTA VC 在导入表里引用 dinput8.dll，系统默认从 System32 取。
// 游戏目录放本桩后，加载会走这里：把 DirectInput8Create 转发给系统 dinput8.dll，
// 并在进程启动早期（导入解析阶段）加载同目录的 XBase.dll，从而让 XBase 的内置
// ASI 加载器与 SilentPatch 生效。桩本身不含任何业务逻辑。
namespace {

HMODULE g_realDInput8 = nullptr;


// 崩溃安全的启动日志：追加写 <game>\XBase_boot.log，与 XBase 侧共用同一文件。
void WriteBoot(const char* message) {
    wchar_t exe[MAX_PATH]{};
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;
    std::wstring path(exe, n);
    const std::size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return;
    const std::wstring base = path.substr(0, slash + 1);
    const std::wstring xbaseDir = base + L"XBase";
    const std::wstring logsDir = xbaseDir + L"\\Logs\\Xbase";
    CreateDirectoryW(xbaseDir.c_str(), nullptr);
    CreateDirectoryW((xbaseDir + L"\\Logs").c_str(), nullptr);
    CreateDirectoryW(logsDir.c_str(), nullptr);
    const std::wstring file = logsDir + L"\\Boot.log";
    HANDLE h = CreateFileW(file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    std::string line = "[dinput8.shim] ";
    line += message ? message : "";
    line += "\r\n";
    DWORD written = 0;
    SetFilePointer(h, 0, nullptr, FILE_END);
    WriteFile(h, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    CloseHandle(h);
}

FARPROC RealProc(const char* name) {
    if (!g_realDInput8) {
        wchar_t systemDir[MAX_PATH]{};
        const UINT length = GetSystemDirectoryW(systemDir, MAX_PATH);
        const std::wstring dir =
            (length > 0 && length < MAX_PATH) ? std::wstring(systemDir, length) : std::wstring(L"C:\\Windows\\System32");
        const std::wstring path = dir + L"\\dinput8.dll";
        g_realDInput8 = LoadLibraryW(path.c_str());
    }
    return g_realDInput8 ? GetProcAddress(g_realDInput8, name) : nullptr;
}

// 从本桩所在目录（游戏根目录）加载 XBase.dll
void LoadXBase(HMODULE self) {
    wchar_t modulePath[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(self, modulePath, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return;

    const std::wstring full(modulePath, length);
    const std::size_t slash = full.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return;

    const std::wstring target = full.substr(0, slash + 1) + L"XBase.dll";
    WriteBoot("loading XBase.dll");
    HMODULE loaded = LoadLibraryW(target.c_str());
    if (loaded) {
        WriteBoot("XBase.dll loaded");
    } else {
        char buffer[64]{};
        wsprintfA(buffer, "XBase.dll load FAILED err=%lu", GetLastError());
        WriteBoot(buffer);
    }
}

} // namespace

extern "C" HRESULT WINAPI DirectInput8Create(
    HINSTANCE hinst, DWORD dwVersion, const void* riidltf, void** ppvOut, void* punkOuter) {
    using Fn = HRESULT(WINAPI*)(HINSTANCE, DWORD, const void*, void**, void*);
    const Fn fn = reinterpret_cast<Fn>(RealProc("DirectInput8Create"));
    return fn ? fn(hinst, dwVersion, riidltf, ppvOut, punkOuter) : E_FAIL;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        WriteBoot("process attach");
        LoadXBase(module);
    }
    return TRUE;
}
