#include "Bootstrap.h"
#include <XBase/Package.h>
#include <XBase/Platform.h>
#include <XBase/Version.h>

#include "logging/NativeLog.h"

#include <cstddef>
#include <cstdio>
#include <mutex>
#include <string>
#include <tlhelp32.h>
#include <vector>
#include <windows.h>

namespace XBase::Bootstrap {
namespace {

HMODULE runtimeModule = nullptr;
const XBaseRuntime* runtimeTable = nullptr;
HMODULE payloadModule = nullptr;
bool runtimeAcquired = false;
bool attached = false;
std::string attachedHostName;
std::mutex g_mutex;

std::wstring ToWide(const std::string& value) { return XBase::Platform::Utf8ToWide(value); }
std::string ToUtf8(const std::wstring& value) { return XBase::Platform::WideToUtf8(value); }

enum class DetectedGame {
    Unknown,
    SanAndreas,
    ViceCity,
    III,
};

const char* GameSuffix(DetectedGame game) {
    switch (game) {
    case DetectedGame::SanAndreas: return "SA";
    case DetectedGame::ViceCity: return "VC";
    case DetectedGame::III: return "III";
    default: return "";
    }
}

bool ReadUInt(std::uintptr_t address, unsigned int& value) {
    __try {
        value = *reinterpret_cast<const unsigned int*>(address);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        value = 0;
        return false;
    }
}

bool MatchUInt(std::uintptr_t address, unsigned int expected) {
    unsigned int value = 0;
    return ReadUInt(address, value) && value == expected;
}

DetectedGame DetectGame() {
    if (MatchUInt(0x401000, 0x53EC8B55) || MatchUInt(0x401000, 0x16197BE9)
        || MatchUInt(0x8245BC, 0x94BF) || MatchUInt(0x8252FC, 0x94BF)
        || MatchUInt(0x82533C, 0x94BF) || MatchUInt(0x858D51, 0x3539F633)
        || MatchUInt(0x858C61, 0x3539F633)) {
        return DetectedGame::SanAndreas;
    }

    if (MatchUInt(0x667BF0, 0x53E58955) || MatchUInt(0x667C40, 0x53E58955)
        || MatchUInt(0x666BA0, 0x53E58955)) {
        return DetectedGame::ViceCity;
    }

    if (MatchUInt(0x5C1E70, 0x53E58955) || MatchUInt(0x5C2130, 0x53E58955)
        || MatchUInt(0x5C6FD0, 0x53E58955)) {
        return DetectedGame::III;
    }

    return DetectedGame::Unknown;
}

using PayloadBaseNameFn = const char*(*)();

std::string ExportedHostName(HMODULE loaderModule) {
    const auto exported = reinterpret_cast<PayloadBaseNameFn>(
        GetProcAddress(loaderModule, "XBasePayloadBaseName"));
    if (!exported) return {};
    const char* name = exported();
    return name && name[0] ? std::string(name) : std::string();
}

bool EndsWithToken(const std::string& value, const char* suffix) {
    const std::string token(suffix);
    if (token.empty() || value.size() <= token.size()) return false;
    return value.compare(value.size() - token.size(), token.size(), token) == 0;
}

std::string StripGameSuffix(const std::string& name) {
    static const char* const suffixes[] = { "III", "SA", "VC" };
    for (const char* suffix : suffixes) {
        if (EndsWithToken(name, suffix)) {
            const std::string stripped = name.substr(0, name.size() - std::string(suffix).size());
            return stripped.empty() ? name : stripped;
        }
    }
    return name;
}

std::string DirectoryFromModule(HMODULE module) {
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

    const std::string utf8 = ToUtf8(path);
    const std::size_t slash = utf8.find_last_of("\\/");
    if (slash == std::string::npos) return {};
    return utf8.substr(0, slash + 1);
}

std::string HostNameFromModule(HMODULE loaderModule) {
    const std::string exported = ExportedHostName(loaderModule);
    if (!exported.empty()) return exported;

    wchar_t full[MAX_PATH]{};
    GetModuleFileNameW(loaderModule, full, MAX_PATH);
    const std::string utf8 = ToUtf8(full);
    const std::size_t slash = utf8.find_last_of("\\/");
    std::string name = slash == std::string::npos ? utf8 : utf8.substr(slash + 1);
    const std::size_t dot = name.find_last_of('.');
    if (dot != std::string::npos) name.resize(dot);
    if (name.empty()) return "XMenu";
    return StripGameSuffix(name);
}

std::string PayloadFileName(DetectedGame game, const std::string& hostName) {
    const char* suffix = GameSuffix(game);
    return suffix[0] ? (hostName + suffix + ".dll") : std::string();
}

std::string ModTargetGame(HMODULE loaderModule) {
    using Fn = const char*(*)();
    const auto fn = reinterpret_cast<Fn>(GetProcAddress(loaderModule, "XBaseModTargetGame"));
    if (!fn) return {};
    const char* game = fn();
    return game ? std::string(game) : std::string();
}

bool FileExists(const std::string& path) {
    const DWORD attributes = GetFileAttributesW(ToWide(path).c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

std::string PayloadPath(HMODULE loaderModule, DetectedGame game) {
    const std::string hostName = HostNameFromModule(loaderModule);
    const std::string fileName = PayloadFileName(game, hostName);
    if (fileName.empty()) return {};

    const std::string gameRoot = DirectoryFromModule(nullptr);
    if (!gameRoot.empty()) {
        const std::string shared = gameRoot + "XBase\\Mods\\" + hostName + "\\" + fileName;
        if (FileExists(shared)) return shared;
    }

    const std::string directory = DirectoryFromModule(loaderModule);
    if (directory.empty()) return hostName + "\\" + fileName;
    return directory + hostName + "\\" + fileName;
}

void ShowError(const std::string& hostName, const char* message) {
    NativeLog::Write("bootstrap", "ERROR", message ? message : "");
    MessageBoxW(HWND_DESKTOP, ToWide(message ? message : "").c_str(),
        ToWide(hostName).c_str(), MB_OK | MB_ICONERROR);
}

void SafeFreeLibrary(HMODULE module) {
    if (!module) return;
    __try {
        FreeLibrary(module);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// 加载共享运行时并做双向 ABI 兼容校验：
// - 新 mod 配新运行时：直接拿到完整表。
// - 新 mod 配旧运行时：xbaseGetRuntime 对新 abiVersion 返回空则回退请求 1，只要求 v1 基础段存在，
//   更高版本字段一律由调用方按 table->size / 偏移检查后再用。
// - 旧 mod 配新运行时：结构只追加字段，旧 mod 读自己认识的 size 段即可。
// 在进程已加载模块里找导出了 xbaseGetRuntime 的那份运行时：
// 支持主形态 XBase.dll，也支持被外部 ASI Loader 加载的 XBase.asi 或任意改名的运行时，
// 避免根目录 XBase.dll 和外部已加载的 .asi 运行时同时被拉起两份。
HMODULE FindLoadedRuntimeModule() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return nullptr;

    HMODULE found = nullptr;
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Module32FirstW(snap, &entry)) {
        do {
            if (!entry.hModule || !entry.szExePath[0]) continue;
            if (GetProcAddress(entry.hModule, XBASE_GET_RUNTIME_NAME)) {
                HMODULE owned = LoadLibraryW(entry.szExePath);
                found = owned ? owned : entry.hModule;
                break;
            }
        } while (Module32NextW(snap, &entry));
    }
    CloseHandle(snap);
    return found;
}

// 在外部 ASI Loader 目录里找 XBase.asi 兼容运行时文件：谁先加载都可能，模组先到时主动把它 LoadLibrary 起来。
std::string FindXBaseAsiOnDisk(HMODULE loaderModule) {
    const std::string gameRoot = DirectoryFromModule(nullptr);
    std::vector<std::string> dirs;
    const std::string modDir = DirectoryFromModule(loaderModule);
    if (!modDir.empty()) dirs.push_back(modDir);
    if (!gameRoot.empty()) {
        dirs.push_back(gameRoot + "plugins\\");
        dirs.push_back(gameRoot + "scripts\\");
        dirs.push_back(gameRoot);
    }
    for (const std::string& dir : dirs) {
        const std::string candidate = dir + "XBase.asi";
        if (FileExists(candidate)) return candidate;
    }
    return {};
}

bool EnsureRuntime(HMODULE loaderModule, DetectedGame game, const std::string& hostName) {
    if (runtimeTable) return true;

    const std::string gameRoot = DirectoryFromModule(nullptr);
    const std::string suffix = GameSuffix(game);

    // 1. 复用进程内已加载的运行时（XBase.dll 主形态或外部 ASI Loader 加载的 XBase.asi）。
    runtimeModule = FindLoadedRuntimeModule();
    if (runtimeModule) {
        wchar_t loadedPath[MAX_PATH]{};
        GetModuleFileNameW(runtimeModule, loadedPath, MAX_PATH);
        NativeLog::Write("bootstrap", "INFO",
            ("reusing loaded runtime module: " + ToUtf8(loadedPath)).c_str());
    }

    // 2. 游戏根目录 XBase.dll（主推荐形态，shim 未注入时的按需拉起）。
    if (!runtimeModule && !gameRoot.empty()) {
        const std::string rootPath = gameRoot + "XBase.dll";
        if (FileExists(rootPath)) {
            runtimeModule = LoadLibraryW(ToWide(rootPath).c_str());
        }
    }

    // 2b. 兼容形态 XBase.asi：如果本模组先于 XBase.asi 被外部加载器加载，主动从磁盘加载它。
    // 之后 UAL 扫到该路径时 GetModuleHandleW 会命中，不会再重复加载。
    if (!runtimeModule) {
        const std::string asiPath = FindXBaseAsiOnDisk(loaderModule);
        if (!asiPath.empty()) {
            runtimeModule = LoadLibraryW(ToWide(asiPath).c_str());
            if (runtimeModule) {
                NativeLog::Write("bootstrap", "INFO",
                    ("loaded XBase.asi runtime on demand from: " + asiPath).c_str());
            }
        }
    }

    // 3. 兼容旧安装的多文件共享运行时（仅兜底，不再由构建产出）。
    if (!runtimeModule && !gameRoot.empty() && suffix[0]) {
        const std::string legacyPath =
            gameRoot + "XBase\\Library\\XBase" + suffix + ".dll";
        if (FileExists(legacyPath)) {
            runtimeModule = LoadLibraryW(ToWide(legacyPath).c_str());
            if (runtimeModule) {
                NativeLog::Write("bootstrap", "WARN",
                    ("using legacy multi-file runtime: " + legacyPath).c_str());
            }
        }
    }

    if (!runtimeModule) {
        ShowError(hostName,
            "Failed to load the XBase runtime.\n\nExpected file:\n<game folder>\\XBase.dll\n\n"
            "Reinstall XBase to restore it.");
        return false;
    }

    const auto getRuntime = reinterpret_cast<XBaseGetRuntimeFn>(
        GetProcAddress(runtimeModule, XBASE_GET_RUNTIME_NAME));
    if (!getRuntime) {
        ShowError(hostName, "The XBase runtime does not export xbaseGetRuntime.\n\n"
                            "The file is probably from an older XBase version.");
        return false;
    }

    const XBaseRuntime* table = getRuntime(XBASE_ABI_VERSION);
    if (!table) table = getRuntime(1);

    if (!table || table->abiVersion == 0 || table->size < XBASE_ABI_V1_SIZE || !table->acquire) {
        const std::string msg =
            std::string("The XBase runtime is too old or incompatible (missing base ABI v1 fields).\n\n") +
            "Mod XBase version: " + XBase::GetVersionString();
        ShowError(hostName, msg.c_str());
        return false;
    }

    if (table->acquire(hostName.c_str()) == 0) {
        ShowError(hostName, "Failed to initialize the XBase runtime.");
        return false;
    }

    runtimeTable = table;
    runtimeAcquired = true;
    NativeLog::Write("bootstrap", "INFO",
        (std::string("runtime ready for ") + hostName +
            " (runtime abi=" + std::to_string(table->abiVersion) +
            ", size=" + std::to_string(table->size) + ")").c_str());
    return true;
}

} // namespace

bool Attach(ModuleHandle loaderModule) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (attached) return true;

    const HMODULE module = reinterpret_cast<HMODULE>(loaderModule);
    const std::string hostName = HostNameFromModule(module);
    const DetectedGame game = DetectGame();
    NativeLog::Write("bootstrap", "INFO",
        ("Attach begin: mod=" + hostName + " game=" + GameSuffix(game)).c_str());

    const std::string modTarget = ModTargetGame(module);
    if (!modTarget.empty()) {
        const bool match =
            (modTarget == "SA"  && game == DetectedGame::SanAndreas) ||
            (modTarget == "VC"  && game == DetectedGame::ViceCity)   ||
            (modTarget == "III" && game == DetectedGame::III);
        if (!match) {
            NativeLog::Write("bootstrap", "INFO",
                ("Attach skipped (target game " + modTarget + " mismatch)").c_str());
            return false;
        }
    }

    if (game == DetectedGame::Unknown) {
        ShowError(hostName,
            "Failed to detect supported GTA runtime.\n\n"
            "Supported games: GTA SA, GTA Vice City, GTA III.");
        return false;
    }

    std::string packageFailure;
    std::string packageWarning;
    if (!XBase::Package::Validate(hostName, packageFailure, &packageWarning)) {
        ShowError(hostName, packageFailure.c_str());
        return false;
    }

    if (!EnsureRuntime(module, game, hostName)) return false;

    attached = true;
    attachedHostName = hostName;

    if (!packageWarning.empty()) {
        NativeLog::Write("bootstrap", "WARN", packageWarning.c_str());
        if (runtimeTable->hostQueueMessage) {
            runtimeTable->hostQueueMessage(packageWarning.c_str());
        }
    }

    // 单文件 asi：业务入口就在本模块内，无需外部 payload dll。
    if (GetProcAddress(module, "XBasePayloadAttach")) {
        NativeLog::Write("bootstrap", "INFO", ("Attach ok (single-file): " + hostName).c_str());
        return true;
    }

    const std::string payloadPath = PayloadPath(module, game);
    NativeLog::Write("bootstrap", "INFO", ("loading payload: " + payloadPath).c_str());
    payloadModule = LoadLibraryW(ToWide(payloadPath).c_str());
    if (payloadModule) {
        NativeLog::Write("bootstrap", "INFO", ("Attach ok (payload loaded): " + payloadPath).c_str());
        return true;
    }

    const DWORD errorCode = GetLastError();
    char message[768]{};
    std::snprintf(message, sizeof(message),
        "Failed to load the plugin payload.\n\nExpected file:\n%s\n\nError code: %lu",
        payloadPath.c_str(), static_cast<unsigned long>(errorCode));
    ShowError(hostName, message);
    return false;
}

void Detach() {
    std::lock_guard<std::mutex> lock(g_mutex);
    // 仅显式卸载（FreeLibrary）会走到这里；进程退出时入口层已跳过 Detach。
    if (payloadModule) {
        NativeLog::Write("bootstrap", "INFO", "Detaching payload (FreeLibrary)");
        SafeFreeLibrary(payloadModule);
        payloadModule = nullptr;
    }
    if (runtimeAcquired && runtimeTable && runtimeTable->release) {
        runtimeTable->release(attachedHostName.c_str());
    }
    runtimeAcquired = false;
    runtimeTable = nullptr;
    if (runtimeModule) {
        SafeFreeLibrary(runtimeModule);
        runtimeModule = nullptr;
    }
    attached = false;
    // 卸载属于本二进制（本 asi）安装的原生钩子；进程退出路径不会走到这里。
    NativeLog::Uninstall();
}

bool AttachRuntime(ModuleHandle loaderModule) {
    std::lock_guard<std::mutex> lock(g_mutex);
    const HMODULE module = reinterpret_cast<HMODULE>(loaderModule);
    const std::string hostName = HostNameFromModule(module);
    const DetectedGame game = DetectGame();
    if (game == DetectedGame::Unknown) {
        ShowError(hostName,
            "Failed to detect supported GTA runtime.\n\n"
            "Supported games: GTA SA, GTA Vice City, GTA III.");
        return false;
    }
    const bool ok = EnsureRuntime(module, game, hostName);
    if (ok) attached = true;
    return ok;
}

const XBaseRuntime* GetRuntimeTable() {
    return runtimeTable;
}

bool IsAttached() {
    return attached;
}

} // namespace XBase::Bootstrap
