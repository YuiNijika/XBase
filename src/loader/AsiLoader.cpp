#include "AsiLoader.h"
#include "BootLog.h"

#include <XBase/Platform.h>

#include <windows.h>

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

namespace XBase::Loader {
namespace {

// 各根目录的递归层数（0 = 只看本目录）。scripts / plugins / XBase\Asis / Mods\<mod> 均无限递归，
// 方便按任意深的目录组织 asi 与 mod 资源（64 层实际等同无限，同时防病态深目录栈溢出）。
constexpr int kScriptsDepth = 64;
constexpr int kPluginsDepth = 64;
constexpr int kAsisDepth = 64;
constexpr int kModsDepth = 64;

std::mutex g_mutex;
bool g_installed = false;
std::vector<HMODULE> g_modules;

std::wstring Utf8ToWide(const std::string& value) {
    if (value.empty()) return {};
    const int size = MultiByteToWideChar(
        CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), wide.data(), size);
    return wide;
}

std::string WideToUtf8(const std::wstring& value) {
    if (value.empty()) return {};
    const int size = WideCharToMultiByte(
        CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string utf8(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), utf8.data(), size, nullptr, nullptr);
    return utf8;
}

std::wstring EnsureSlash(std::wstring value) {
    if (!value.empty() && value.back() != L'\\' && value.back() != L'/') value += L'\\';
    return value;
}

std::wstring FileDirectory(const std::wstring& path) {
    const std::size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash + 1);
}

bool EndsWithAsi(const std::wstring& path) {
    constexpr const wchar_t* kExt = L".asi";
    const std::size_t extLen = 4;
    if (path.size() <= extLen) return false;
    const std::size_t offset = path.size() - extLen;
    for (std::size_t i = 0; i < extLen; ++i) {
        if (std::towlower(path[offset + i]) != kExt[i]) return false;
    }
    return true;
}

bool IsDotDir(const wchar_t* name) {
    return wcscmp(name, L".") == 0 || wcscmp(name, L"..") == 0;
}

// XBase.dll 自身所在目录，对应 UAL 的 "loader 目录"。
std::wstring LoaderDirectory() {
    const HMODULE self = GetModuleHandleW(L"XBase.dll");
    if (!self) return {};
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD size = GetModuleFileNameW(self, path.data(), static_cast<DWORD>(path.size()));
        if (size == 0) return {};
        if (size < path.size() - 1) {
            path.resize(size);
            break;
        }
        path.resize(path.size() * 2);
    }
    return FileDirectory(path);
}

// 收集一个目录下的 asi：先展开子目录（受 remainingDepth 限制），再收本目录，
// 与 UAL ForEachFolder 的"子目录先于本目录"顺序一致。dir 必须带结尾反斜杠。
void CollectFolder(const std::wstring& dir, int remainingDepth, std::vector<std::wstring>& out) {
    if (dir.empty()) return;

    std::vector<std::wstring> subfolders;
    WIN32_FIND_DATAW entry{};
    HANDLE dirs = FindFirstFileW((dir + L"*").c_str(), &entry);
    if (dirs != INVALID_HANDLE_VALUE) {
        do {
            if (!(entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (IsDotDir(entry.cFileName)) continue;
            if (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue; // 跳过 junction/symlink 防止环
            subfolders.push_back(dir + entry.cFileName + L"\\");
        } while (FindNextFileW(dirs, &entry));
        FindClose(dirs);
    }

    if (remainingDepth > 0) {
        for (const std::wstring& sub : subfolders) {
            CollectFolder(sub, remainingDepth - 1, out);
        }
    }

    WIN32_FIND_DATAW file{};
    HANDLE files = FindFirstFileW((dir + L"*.asi").c_str(), &file);
    if (files != INVALID_HANDLE_VALUE) {
        do {
            if (file.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (!EndsWithAsi(file.cFileName)) continue; // "*.asi" 在 8.3 下可能匹配 *.asix
            out.push_back(dir + file.cFileName);
        } while (FindNextFileW(files, &file));
        FindClose(files);
    }
}

// 外部是否已有 modloader（thelink 的 modloader.asi 等）。用于“内置 modloader 让位”的特殊处理。
bool ExternalModloaderPresent(
    const std::wstring& game,
    const std::wstring& xbase,
    const std::wstring& loaderDirectory) {
    (void)xbase;
    const std::wstring dirs[] = {
        loaderDirectory, game, game + L"scripts\\", game + L"plugins\\",
    };
    const wchar_t* names[] = {
        L"modloader.asi", L"III.VC.SA.ModLoader.asi",
        L"GTAIII.ModLoader.asi", L"GTAVC.ModLoader.asi", L"GTASA.ModLoader.asi",
    };
    for (const auto& dir : dirs) {
        if (dir.empty()) continue;
        const std::wstring base = EnsureSlash(dir);
        for (const wchar_t* name : names) {
            if (GetFileAttributesW((base + name).c_str()) != INVALID_FILE_ATTRIBUTES) return true;
        }
    }
    return false;
}

std::vector<std::wstring> CollectCandidates(
    const std::string& gameDirectoryUtf8,
    const std::string& xbaseDirectoryUtf8,
    const std::wstring& loaderDirectory) {
    const std::wstring game = EnsureSlash(Utf8ToWide(gameDirectoryUtf8));
    const std::wstring xbase = EnsureSlash(Utf8ToWide(xbaseDirectoryUtf8));

    std::vector<std::wstring> files;

    // 1. UAL loader 目录（不递归）
    if (!loaderDirectory.empty()) CollectFolder(EnsureSlash(loaderDirectory), 0, files);
    // 2. 游戏根目录（不递归）——XBase.dll 不在根目录时也保证根目录的 asi 被扫到
    CollectFolder(game, 0, files);
    // 3. UAL scripts / plugins，各一层子目录
    CollectFolder(game + L"scripts\\", kScriptsDepth, files);
    CollectFolder(game + L"plugins\\", kPluginsDepth, files);
    // 4. XBase\Asis：XBase 自带/受控 asi（含 XBaseModLoader.asi）
    CollectFolder(xbase + L"Asis\\", kAsisDepth, files);

    // 5. 外部 modloader 特殊处理：若游戏里已有外部 modloader（如 scripts\modloader.asi），
    //    内置 XBaseModLoader 让位（不加载），改由本加载器直接加载 XBase\Mods 下的 asi（如 XMenu）。
    //    即“有外部 modloader 时内置让位”，而不是去停用外部 modloader。
    if (ExternalModloaderPresent(game, xbase, loaderDirectory)) {
        files.erase(std::remove_if(files.begin(), files.end(), [](const std::wstring& path) {
            const std::size_t slash = path.find_last_of(L"\\/");
            const std::wstring name = (slash == std::wstring::npos) ? path : path.substr(slash + 1);
            return _wcsicmp(name.c_str(), L"XBaseModLoader.asi") == 0;
        }), files.end());
        CollectFolder(xbase + L"Mods\\", kModsDepth, files);
    }
    // 无外部 modloader 时：XBase\Mods 交给 XBaseModLoader.asi 统一处理（此处不扫 Mods）。

    // 大小写不敏感去重，保留首次出现的路径
    std::vector<std::wstring> unique;
    unique.reserve(files.size());
    for (const std::wstring& file : files) {
        const bool exists = std::any_of(unique.begin(), unique.end(), [&](const std::wstring& other) {
            return _wcsicmp(other.c_str(), file.c_str()) == 0;
        });
        if (!exists) unique.push_back(file);
    }
    return unique;
}

// 加载器自身的日志。不依赖 XBase::Log 初始化，写到 <game>\XBase\Logs\Xbase\ASILoader.log。
// 保证即使 Log 域尚未初始化也能留下加载痕迹，方便排查为什么某个 asi 没进来。
class LoaderLog {
public:
    explicit LoaderLog(const std::string& xbaseDirectory) {
        const std::string logsDirectory = xbaseDirectory + "Logs\\Xbase\\";
        XBase::Platform::EnsureDirectory(xbaseDirectory + "Logs\\");
        XBase::Platform::EnsureDirectory(logsDirectory);
        stream_.open(Utf8ToWide(logsDirectory + "ASILoader.log"), std::ios::out | std::ios::trunc);
    }
    void Write(const std::string& line) {
        // 并入全局启动日志（带时间戳），同时保留独立的 ASILoader.log（也带时间戳）
        XBase::Loader::BootLog(line.c_str());
        if (!stream_.is_open()) return;
        SYSTEMTIME st; GetLocalTime(&st);
        char ts[48];
        wsprintfA(ts, "[%04d-%02d-%02d %02d:%02d:%02d.%03d] ", st.wYear, st.wMonth, st.wDay,
                  st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        stream_ << ts << line << '\n';
        stream_.flush();
    }

private:
    std::ofstream stream_;
};

} // namespace

namespace {

struct StartupSlot {
    void** slot = nullptr;
    void* original = nullptr;
};

std::mutex g_startupMutex;
std::vector<StartupSlot> g_startupSlots;
volatile LONG g_startupTriggered = 0;
bool g_startupPrepared = false;

bool IsKernel32Import(const char* name) {
    if (!name) return false;
    return _stricmp(name, "kernel32.dll") == 0 ||
           _stricmp(name, "kernelbase.dll") == 0 ||
           _strnicmp(name, "api-ms-win-", 11) == 0;
}

void RestoreStartupSlots() {
    for (const StartupSlot& entry : g_startupSlots) {
        if (!entry.slot || !entry.original) continue;
        DWORD protection = 0;
        if (VirtualProtect(entry.slot, sizeof(void*), PAGE_READWRITE, &protection)) {
            *entry.slot = entry.original;
            DWORD ignored = 0;
            VirtualProtect(entry.slot, sizeof(void*), protection, &ignored);
        }
    }
    g_startupSlots.clear();
}

void WINAPI StartupGetStartupInfoA(LPSTARTUPINFOA info);
void WINAPI StartupGetStartupInfoW(LPSTARTUPINFOW info);
HMODULE WINAPI StartupGetModuleHandleA(LPCSTR name);
HMODULE WINAPI StartupGetModuleHandleW(LPCWSTR name);
FARPROC WINAPI StartupGetProcAddress(HMODULE module, LPCSTR name);

void TriggerInstall() {
    if (InterlockedCompareExchange(&g_startupTriggered, 1, 0) != 0) return;
    RestoreStartupSlots();
    BootLog("asi load: startup API trigger fired (game thread)");
    Install();
}

void WINAPI StartupGetStartupInfoA(LPSTARTUPINFOA info) {
    TriggerInstall();
    GetStartupInfoA(info);
}

void WINAPI StartupGetStartupInfoW(LPSTARTUPINFOW info) {
    TriggerInstall();
    GetStartupInfoW(info);
}

HMODULE WINAPI StartupGetModuleHandleA(LPCSTR name) {
    TriggerInstall();
    return GetModuleHandleA(name);
}

HMODULE WINAPI StartupGetModuleHandleW(LPCWSTR name) {
    TriggerInstall();
    return GetModuleHandleW(name);
}

FARPROC WINAPI StartupGetProcAddress(HMODULE module, LPCSTR name) {
    TriggerInstall();
    return GetProcAddress(module, name);
}

template <typename Function>
void PatchImport(void** slot, Function replacement) {
    if (!slot || *slot == reinterpret_cast<void*>(replacement)) return;
    DWORD protection = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &protection)) return;
    g_startupSlots.push_back({slot, *slot});
    *slot = reinterpret_cast<void*>(replacement);
    DWORD ignored = 0;
    VirtualProtect(slot, sizeof(void*), protection, &ignored);
}

bool PatchStartupImport(const char* name, void** slot) {
    if (_stricmp(name, "GetStartupInfoA") == 0) {
        PatchImport(slot, &StartupGetStartupInfoA);
        return true;
    }
    if (_stricmp(name, "GetStartupInfoW") == 0) {
        PatchImport(slot, &StartupGetStartupInfoW);
        return true;
    }
    if (_stricmp(name, "GetModuleHandleA") == 0) {
        PatchImport(slot, &StartupGetModuleHandleA);
        return true;
    }
    if (_stricmp(name, "GetModuleHandleW") == 0) {
        PatchImport(slot, &StartupGetModuleHandleW);
        return true;
    }
    if (_stricmp(name, "GetProcAddress") == 0) {
        PatchImport(slot, &StartupGetProcAddress);
        return true;
    }
    return false;
}

} // namespace

bool PrepareStartupTrigger() {
    std::lock_guard<std::mutex> lock(g_startupMutex);
    if (g_startupPrepared) return !g_startupSlots.empty();
    g_startupPrepared = true;

    const HMODULE exe = GetModuleHandleW(nullptr);
    if (!exe) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
        reinterpret_cast<const BYTE*>(exe) + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    const IMAGE_DATA_DIRECTORY& imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!imports.VirtualAddress) return false;

    auto* descriptor = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(
        reinterpret_cast<BYTE*>(exe) + imports.VirtualAddress);
    for (; descriptor->Name != 0; ++descriptor) {
        const char* dll = reinterpret_cast<const char*>(reinterpret_cast<BYTE*>(exe) + descriptor->Name);
        if (!IsKernel32Import(dll)) continue;
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA*>(reinterpret_cast<BYTE*>(exe) +
            (descriptor->OriginalFirstThunk ? descriptor->OriginalFirstThunk : descriptor->FirstThunk));
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA*>(reinterpret_cast<BYTE*>(exe) + descriptor->FirstThunk);
        for (; names->u1.AddressOfData != 0; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            auto* import = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(reinterpret_cast<BYTE*>(exe) + names->u1.AddressOfData);
            PatchStartupImport(reinterpret_cast<const char*>(import->Name),
                reinterpret_cast<void**>(&slots->u1.Function));
        }
    }

    if (g_startupSlots.empty()) {
        BootLog("asi load: no startup import trigger found");
        return false;
    }
    BootLog("asi load: startup import trigger installed");
    return true;
}

void Install() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_installed) return;
    g_installed = true;

    const std::string gameDirectory = XBase::Platform::GameDirectory();
    const std::string xbaseDirectory = XBase::Platform::XBaseDirectory();
    const std::wstring loaderDirectory = LoaderDirectory();
    LoaderLog log(xbaseDirectory);

    const std::vector<std::wstring> candidates = CollectCandidates(gameDirectory, xbaseDirectory, loaderDirectory);
    log.Write("[XBase.Loader] game=" + gameDirectory);
    log.Write("[XBase.Loader] loaderDir=" + WideToUtf8(loaderDirectory));
    log.Write("[XBase.Loader] candidate asi count=" + std::to_string(candidates.size()));

    // 保存并恢复工作目录：部分 asi 依赖同目录资源，加载时切到各自目录
    std::wstring previousDirectory;
    {
        DWORD needed = GetCurrentDirectoryW(0, nullptr);
        if (needed) {
            previousDirectory.resize(needed);
            const DWORD written = GetCurrentDirectoryW(needed, previousDirectory.data());
            previousDirectory.resize(written);
        }
    }

    const HMODULE self = GetModuleHandleW(L"XBase.dll");
    for (const std::wstring& file : candidates) {
        const std::string display = WideToUtf8(file);
        if (GetModuleHandleW(file.c_str()) != nullptr) {
            // 已经被别的加载器 / 上一轮加载过，跳过，避免重复初始化
            log.Write("[XBase.Loader] SKIP(loaded) " + display);
            continue;
        }

        const std::wstring directory = FileDirectory(file);
        if (!directory.empty()) SetCurrentDirectoryW(directory.c_str());

        log.Write("[XBase.Loader] TRY " + display);
        // 无效/损坏的 asi 不应弹系统“损坏的映像/非法 Win32 应用”对话框：加载期间抑制严重错误弹窗，只记日志
        const UINT previousErrorMode = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
        const HMODULE module = LoadLibraryW(file.c_str());
        const DWORD loadError = GetLastError();
        SetErrorMode(previousErrorMode);
        if (!module) {
            log.Write("[XBase.Loader] FAIL(" + std::to_string(loadError) + ") " + display);
            continue;
        }
        if (module == self) {
            // 万一扫到自己（XBase.dll 被改名为 xxx.asi 的极端情况），跳过
            log.Write("[XBase.Loader] SKIP(self) " + display);
            continue;
        }
        g_modules.push_back(module);
        log.Write("[XBase.Loader] OK " + display);
    }

    if (!previousDirectory.empty()) SetCurrentDirectoryW(previousDirectory.c_str());
    log.Write("[XBase.Loader] done, loaded=" + std::to_string(g_modules.size()));
}

void Shutdown() {
    std::lock_guard<std::mutex> lock(g_mutex);
    // 逆序卸载。仅在进程正常退出时调用；强制终止时不走到这里。
    for (auto it = g_modules.rbegin(); it != g_modules.rend(); ++it) {
        if (*it) FreeLibrary(*it);
    }
    g_modules.clear();
}

} // namespace XBase::Loader