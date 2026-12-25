#include <XBase/Platform.h>

#include <chrono>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>
#include <windows.h>
#include <shellapi.h>
#include <urlmon.h>
#include <winhttp.h>

#pragma comment(lib, "winhttp.lib")

#pragma comment(lib, "urlmon.lib")

namespace XBase::Platform {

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
    WideCharToMultiByte(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), utf8.data(), size, nullptr, nullptr);
    return utf8;
}

bool ShowError(const char* title, const char* message) {
    if (!message || !message[0]) return false;
    MessageBoxW(
        HWND_DESKTOP,
        Utf8ToWide(message).c_str(),
        Utf8ToWide(title && title[0] ? title : "XBase").c_str(),
        MB_OK | MB_ICONERROR);
    return true;
}

bool OpenExternal(const char* target) {
    if (!target || !target[0]) return false;
    return reinterpret_cast<std::intptr_t>(
        ShellExecuteW(nullptr, L"open", Utf8ToWide(target).c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

bool SetClipboardText(const char* text) {
    if (!text || !OpenClipboard(nullptr)) return false;

    const std::wstring wide = Utf8ToWide(text);
    bool copied = false;
    if (EmptyClipboard()) {
        const std::size_t size = (wide.size() + 1) * sizeof(wchar_t);
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
        if (memory) {
            void* target = GlobalLock(memory);
            if (target) {
                std::memcpy(target, wide.c_str(), size);
                GlobalUnlock(memory);
                if (SetClipboardData(CF_UNICODETEXT, memory)) {
                    copied = true;
                    memory = nullptr;
                }
            }
            if (memory) GlobalFree(memory);
        }
    }

    CloseClipboard();
    return copied;
}

std::uint64_t MonotonicMilliseconds() {
    using namespace std::chrono;
    return static_cast<std::uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

namespace {

std::string DirectoryFromModule(HMODULE module) {
    if (!module) return {};

    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD size = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
        if (size == 0) return {};
        if (size < path.size() - 1) {
            path.resize(size);
            break;
        }
        path.resize(path.size() * 2);
    }

    const std::string utf8 = WideToUtf8(path);
    const std::size_t slash = utf8.find_last_of("\\/");
    return slash == std::string::npos ? std::string{} : utf8.substr(0, slash + 1);
}

} // namespace

std::string ModuleDirectory(const char* moduleName) {
    if (!moduleName || !moduleName[0]) return {};
    return DirectoryFromModule(GetModuleHandleW(Utf8ToWide(moduleName).c_str()));
}

std::string CurrentModuleDirectory() {
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&CurrentModuleDirectory),
            &module)) {
        return {};
    }
    return DirectoryFromModule(module);
}

std::string GameDirectory() {
    wchar_t buffer[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return {};
    }

    std::wstring path(buffer, length);
    const std::size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return {};
    }
    return WideToUtf8(path.substr(0, slash + 1));
}

std::string XBaseDirectory() {
    const std::string game = GameDirectory();
    if (game.empty()) {
        // 拿不到游戏目录时退回 asi 所在目录，至少保证可用
        return CurrentModuleDirectory() + "XBase\\";
    }
    return game + "XBase\\";
}

// 应用数据目录位于用户应用数据下的 com.yuinijika.xbase 目录
// 与游戏目录解耦，游戏目录常被整体压缩分享，缓存与网页视图用户数据落在那里会被一起打包带走
// 只读环境变量而不调 SHGetKnownFolderPath，避免额外的 shell32 链接与 NTDDI 版本依赖。
std::string AppDataDirectory() {
    wchar_t buffer[MAX_PATH] = {};
    const DWORD length = GetEnvironmentVariableW(L"APPDATA", buffer, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return {};
    }

    std::wstring root(buffer, length);
    if (root.empty()) return {};
    if (root.back() != L'\\' && root.back() != L'/') root += L'\\';
    return WideToUtf8(root) + "com.yuinijika.xbase\\";
}

// Mod* 是正式命名；Runtime* 仅为兼容别名，内部统一转到 Mod*，避免双向实现漂移。
std::string ModDirectory(const char* modName) {
    const std::string name = (modName && modName[0]) ? modName : "Common";
    const std::string directory = XBaseDirectory() + "Mods\\" + name + "\\";
    EnsureDirectory(directory);
    return directory;
}

std::string ModConfigPath(const char* modName) {
    return ModDirectory(modName) + "config.json";
}

std::string LogsDirectory() {
    return XBaseDirectory() + "Logs\\";
}

std::string ModLogDirectory(const char* modName) {
    const std::string name = (modName && modName[0]) ? modName : "Common";
    const std::string directory = LogsDirectory() + "Mods\\" + name + "\\";
    EnsureDirectory(directory);
    return directory;
}

std::string ModLogPath(const char* modName) {
    return ModLogDirectory(modName) + "debug.log";
}

std::string RuntimeDirectory(const char* modName) { return ModDirectory(modName); }
std::string RuntimeConfigPath(const char* modName) { return ModConfigPath(modName); }
std::string RuntimeLogPath(const char* modName) { return ModLogPath(modName); }

std::string PluginsDirectory() {
    return XBaseDirectory() + "Plugins\\";
}

std::string PluginDirectory(const char* pluginId) {
    const std::string id = (pluginId && pluginId[0]) ? pluginId : "";
    if (id.empty()) return PluginsDirectory();
    return PluginsDirectory() + id + "\\";
}

bool IsWindows10OrNewer() {
    // RtlGetVersion 不受兼容性清单影响，能拿到真实版本号
    struct OsVersionInfo {
        unsigned long size;
        unsigned long major;
        unsigned long minor;
        unsigned long build;
        unsigned long platform;
        wchar_t servicePack[128];
    };

    using RtlGetVersionFn = LONG(WINAPI*)(OsVersionInfo*);
    HMODULE module = GetModuleHandleA("ntdll.dll");
    if (!module) return true;
    auto rtlGetVersion = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(module, "RtlGetVersion"));
    if (!rtlGetVersion) return true;

    OsVersionInfo info{};
    info.size = sizeof(info);
    if (rtlGetVersion(&info) != 0) return true;
    return info.major >= 10;
}

bool IsModuleLoaded(const char* moduleName) {
    return moduleName && moduleName[0] && GetModuleHandleW(Utf8ToWide(moduleName).c_str()) != nullptr;
}

bool EnsureDirectory(const std::string& path) {
    if (path.empty()) return false;
    const std::wstring wide = Utf8ToWide(path);
    if (wide.empty()) return false;

    // CreateFile 的目录参数经常是 XBase\Mods\Name 这样的多级路径；
    // 单层 CreateDirectory 在干净安装下会因父目录不存在而失败。
    std::wstring current;
    current.reserve(wide.size());
    for (std::size_t index = 0; index < wide.size(); ++index) {
        current.push_back(wide[index]);
        const bool separator = wide[index] == L'\\' || wide[index] == L'/';
        const bool driveRoot = index == 2 && wide.size() > 2 && wide[1] == L':';
        if ((!separator && index + 1 != wide.size()) || driveRoot) continue;

        const DWORD attributes = GetFileAttributesW(current.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES) {
            if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) return false;
            continue;
        }
        if (!CreateDirectoryW(current.c_str(), nullptr) &&
            GetLastError() != ERROR_ALREADY_EXISTS) {
            return false;
        }
    }
    return true;
}

bool DirectoryExists(const std::string& path) {
    const DWORD attributes = GetFileAttributesW(Utf8ToWide(path).c_str());
    return attributes != INVALID_FILE_ATTRIBUTES
        && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool FileExists(const std::string& path) {
    const DWORD attributes = GetFileAttributesW(Utf8ToWide(path).c_str());
    return attributes != INVALID_FILE_ATTRIBUTES
        && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool DownloadText(const char* url, std::string& output) {
    output.clear();
    if (!url || !url[0]) return false;

    const std::wstring wideUrl = Utf8ToWide(url);
    if (wideUrl.empty()) return false;

    URL_COMPONENTS components{};
    components.dwStructSize = sizeof(components);
    wchar_t host[256]{};
    wchar_t path[4096]{};
    components.lpszHostName = host;
    components.dwHostNameLength = static_cast<DWORD>(std::size(host));
    components.lpszUrlPath = path;
    components.dwUrlPathLength = static_cast<DWORD>(std::size(path));
    if (!WinHttpCrackUrl(wideUrl.c_str(), 0, 0, &components)) return false;

    HINTERNET session = WinHttpOpen(
        L"XBase/1.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!session) return false;
    WinHttpSetTimeouts(session, 5000, 5000, 5000, 10000);

    HINTERNET connection = WinHttpConnect(session, host, components.nPort, 0);
    if (!connection) {
        WinHttpCloseHandle(session);
        return false;
    }

    const DWORD flags = components.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET request = WinHttpOpenRequest(
        connection,
        L"GET",
        path,
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        flags);
    if (!request) {
        WinHttpCloseHandle(connection);
        WinHttpCloseHandle(session);
        return false;
    }

    bool success = true;
    if (!WinHttpSendRequest(
            request,
            WINHTTP_NO_ADDITIONAL_HEADERS,
            0,
            WINHTTP_NO_REQUEST_DATA,
            0,
            0,
            0)
        || !WinHttpReceiveResponse(request, nullptr)) {
        success = false;
    }

    char buffer[4096];
    DWORD bytesRead = 0;
    while (success) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request, &available)) {
            success = false;
            break;
        }
        if (available == 0) break;
        const DWORD chunk = available < sizeof(buffer) ? available : static_cast<DWORD>(sizeof(buffer));
        if (!WinHttpReadData(request, buffer, chunk, &bytesRead)) {
            success = false;
            break;
        }
        output.append(buffer, bytesRead);
    }

    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    if (!success || output.empty()) {
        output.clear();
        return false;
    }
    return true;
}

bool ReadTextFile(const std::string& path, std::string& output) {
    output.clear();
    const std::wstring wide = Utf8ToWide(path);
    if (wide.empty()) return false;

    HANDLE handle = CreateFileW(
        wide.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;

    std::string buffer;
    char chunk[4096];
    DWORD bytesRead = 0;
    bool success = true;
    for (;;) {
        if (!ReadFile(handle, chunk, sizeof(chunk), &bytesRead, nullptr)) {
            success = false;
            break;
        }
        if (bytesRead == 0) break;
        buffer.append(chunk, bytesRead);
    }
    CloseHandle(handle);

    if (!success) return false;
    output = std::move(buffer);
    return true;
}

// 先写同目录 .tmp 再原子替换，避免写一半进程崩溃把 config.json 截断成半个 JSON。
bool WriteTextFile(const std::string& path, const std::string& content) {
    const std::wstring wide = Utf8ToWide(path);
    if (wide.empty()) return false;
    const std::wstring tempPath = wide + L".tmp";

    HANDLE handle = CreateFileW(
        tempPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;

    DWORD written = 0;
    const bool ok = WriteFile(handle, content.data(), static_cast<DWORD>(content.size()), &written, nullptr)
        && written == content.size();
    CloseHandle(handle);
    if (!ok) {
        DeleteFileW(tempPath.c_str());
        return false;
    }
    if (!MoveFileExW(tempPath.c_str(), wide.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tempPath.c_str());
        return false;
    }
    return true;
}

std::vector<std::string> ListDirectories(const std::string& path) {
    std::vector<std::string> directories;
    if (path.empty()) return directories;

    std::wstring pattern = Utf8ToWide(path);
    if (pattern.empty()) return directories;
    if (pattern.back() != L'\\' && pattern.back() != L'/') pattern += L'\\';
    pattern += L'*';

    WIN32_FIND_DATAW data{};
    HANDLE search = FindFirstFileW(pattern.c_str(), &data);
    if (search == INVALID_HANDLE_VALUE) return directories;

    do {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) continue;
        const std::string name = WideToUtf8(data.cFileName);
        if (name != "." && name != "..") directories.push_back(name);
    } while (FindNextFileW(search, &data));
    FindClose(search);
    return directories;
}

bool ReadBinaryFile(const std::string& path, std::string& output) {
    std::ifstream stream(XBase::Platform::Utf8ToWide(path).c_str(), std::ios::binary);
    if (!stream.is_open()) return false;

    std::ostringstream buffer;
    buffer << stream.rdbuf();
    output = buffer.str();
    return true;
}

bool WriteBinaryFile(const std::string& path, const std::string& content) {
    std::ofstream stream(XBase::Platform::Utf8ToWide(path).c_str(), std::ios::binary | std::ios::trunc);
    if (!stream.is_open()) return false;

    stream.write(content.data(), static_cast<std::streamsize>(content.size()));
    return stream.good();
}

bool ReadModuleResource(int resourceId, std::string& output) {
    output.clear();
    if (resourceId <= 0) return false;

    HMODULE module = nullptr;
    if (!GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(&ReadModuleResource),
            &module) || !module) {
        return false;
    }

    HRSRC resource = FindResourceA(module, MAKEINTRESOURCEA(resourceId),
        MAKEINTRESOURCEA(10));
    if (!resource) return false;
    HGLOBAL loaded = LoadResource(module, resource);
    if (!loaded) return false;
    const DWORD size = SizeofResource(module, resource);
    const void* data = LockResource(loaded);
    if (!data || size == 0) return false;
    output.assign(static_cast<const char*>(data), size);
    return true;
}

} // namespace XBase::Platform
