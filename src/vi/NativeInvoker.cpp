#include "vi/NativeInvoker.h"

#include "vi/Pattern.h"

#include <XBase/Log.h>

#include <Windows.h>
#include <TlHelp32.h>
#include <MinHook.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace XBase::Detail::VI {
namespace {

using UpdateAllFn = void (*)(void*);
using RuntimeState = XBase::VI::RuntimeState;

struct HandlerEntry {
    DWORD threadId = 0;
    DWORD padding = 0;
    void* thread = nullptr;
};
static_assert(sizeof(HandlerEntry) == 16);

struct Runtime {
    std::uintptr_t imageBase = 0;
    std::uintptr_t textStart = 0;
    std::uintptr_t textEnd = 0;
    std::uintptr_t updateAll = 0;
    UpdateAllFn originalUpdate = nullptr;
    std::uint32_t tlsHolderOffset = 0;
    std::uint32_t* threadHashCount = nullptr;
    void** threadHashTable = nullptr;
    bool hookInstalled = false;
};

Runtime g_runtime;
std::unordered_map<std::uint64_t, Handler> g_handlers;
std::unordered_set<std::uint64_t> g_failedHandlers;
std::shared_mutex g_handlerMutex;
std::mutex g_queueMutex;
std::vector<std::function<void()>> g_queue;
std::mutex g_initMutex;
std::mutex g_statusMutex;
std::string g_status = "GTA VI Native runtime 未初始化";
std::string g_lastError;
std::atomic<bool> g_ready{false};
std::atomic<bool> g_hookActive{false};
std::atomic<std::uint32_t> g_activeHookCalls{0};
std::atomic<RuntimeState> g_state{RuntimeState::Uninitialized};
const GameProfile* g_profile = nullptr;

void hooked_update_all(void* threadCollection);
void SetError(std::string message);

void ReportHandlerCrash(std::uint64_t hash, Handler handler,
    const CallContext* context, DWORD code) {
    {
        std::unique_lock lock(g_handlerMutex);
        g_failedHandlers.insert(hash);
    }
    char message[256]{};
    std::snprintf(message, sizeof(message),
        "Native: handler 调用异常 hash=0x%016llX addr=%p code=0x%08X，已隔离该 handler",
        static_cast<unsigned long long>(hash), reinterpret_cast<void*>(handler),
        static_cast<unsigned>(code));
    SetError(message);
    if (context) {
        char detail[192]{};
        std::snprintf(detail, sizeof(detail),
            "Native: 调用上下文 args=%p ret=%p count=%d",
            static_cast<const void*>(context->Arguments()),
            context->ReturnValue(), context->Count());
        XBase::Log::Error(detail);
    }
}

bool CallHandlerImpl(std::uint64_t hash, Handler handler, CallContext* context) noexcept {
    __try {
        handler(context);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ReportHandlerCrash(hash, handler, context, GetExceptionCode());
        return false;
    }
}

void SetState(RuntimeState state) {
    g_state.store(state, std::memory_order_release);
}

void SetStatus(std::string message) {
    std::string copy;
    {
        std::lock_guard lock(g_statusMutex);
        g_status = std::move(message);
        copy = g_status;
    }
    XBase::Log::Info(copy);
}

void SetError(std::string message) {
    std::string copy;
    {
        std::lock_guard lock(g_statusMutex);
        g_lastError = message;
        g_status = message;
        copy = g_lastError;
    }
    XBase::Log::Error(copy);
}

bool ReadPointer(std::uintptr_t address, void** value) {
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)) ||
        region.State != MEM_COMMIT ||
        (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
        return false;
    }
    *value = *reinterpret_cast<void* const*>(address);
    return true;
}

bool ReadInteger(std::uintptr_t address, std::uint32_t* value) {
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)) ||
        region.State != MEM_COMMIT ||
        (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
        return false;
    }
    *value = *reinterpret_cast<const std::uint32_t*>(address);
    return true;
}

bool IsExecutable(std::uintptr_t address) {
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)) ||
        region.State != MEM_COMMIT) {
        return false;
    }
    return (region.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ |
        PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

std::uintptr_t UniqueMatch(std::uintptr_t start, std::size_t size,
    std::string_view text, const char* description) {
    const auto pattern = ParsePattern(text);
    if (!pattern) {
        SetError(std::string("Native: ") + description + " 特征码格式无效");
        return 0;
    }
    const auto match = ScanPattern(reinterpret_cast<const std::uint8_t*>(start), size, *pattern);
    if (match.count != 1) {
        SetError(std::string("Native: ") + description + " 期望唯一匹配，实际 "
            + std::to_string(match.count) + " 个");
        return 0;
    }
    return match.address;
}

bool ResolveRip(std::uintptr_t instruction, std::size_t displacementOffset,
    std::size_t instructionSize, std::uintptr_t& target) {
    std::int32_t displacement = 0;
    std::memcpy(&displacement,
        reinterpret_cast<const void*>(instruction + displacementOffset), sizeof(displacement));
    target = instruction + instructionSize +
        static_cast<std::uintptr_t>(static_cast<std::intptr_t>(displacement));
    return true;
}

bool ExtractStubHash(const std::uint8_t* function, std::uint32_t functionSize,
    const std::uint8_t* textStart, const std::uint8_t* textEnd, std::uint64_t& hash) {
    const std::uint32_t scanSize = (std::min)(functionSize, 64u);
    for (std::uint32_t i = 0; i + 10 < scanSize; ++i) {
        if (function[i] != 0x83 || function[i + 1] != 0x79 ||
            function[i + 2] != 0x10 || function[i + 3] != 0x00) {
            continue;
        }
        const std::uint32_t branchEnd = (std::min)(scanSize, i + 16);
        const std::uint8_t* branchTarget = nullptr;
        for (std::uint32_t j = i + 4; j + 2 <= branchEnd; ++j) {
            if (function[j] == 0x78) {
                branchTarget = function + j + 2 + static_cast<std::int8_t>(function[j + 1]);
                break;
            }
            if (j + 6 <= scanSize && function[j] == 0x0F && function[j + 1] == 0x88) {
                std::int32_t relative = 0;
                std::memcpy(&relative, function + j + 2, sizeof(relative));
                branchTarget = function + j + 6 + relative;
                break;
            }
        }
        if (!branchTarget || branchTarget < textStart || branchTarget + 16 > textEnd) {
            return false;
        }
        for (std::uint32_t j = 0; j < 16 && branchTarget + j + 10 <= textEnd; ++j) {
            if (branchTarget[j] == 0x48 &&
                branchTarget[j + 1] >= 0xB8 && branchTarget[j + 1] <= 0xBF) {
                std::memcpy(&hash, branchTarget + j + 2, sizeof(hash));
                return hash != 0;
            }
        }
        return false;
    }
    return false;
}

std::size_t ResolveHandlers(std::uintptr_t imageBase, std::uintptr_t textStart,
    std::uintptr_t textEnd) {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(imageBase);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(imageBase + dos->e_lfanew);
    const auto& exceptionTable =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    if (!exceptionTable.VirtualAddress || exceptionTable.Size < sizeof(RUNTIME_FUNCTION)) {
        return 0;
    }
    const auto* functions = reinterpret_cast<const RUNTIME_FUNCTION*>(
        imageBase + exceptionTable.VirtualAddress);
    const std::size_t count = exceptionTable.Size / sizeof(RUNTIME_FUNCTION);

    std::unordered_map<std::uint64_t, Handler> handlers;
    handlers.reserve(8192);
    for (std::size_t i = 0; i < count; ++i) {
        const RUNTIME_FUNCTION& function = functions[i];
        if (function.EndAddress <= function.BeginAddress) continue;
        const std::uintptr_t address = imageBase + function.BeginAddress;
        const std::uint32_t length = function.EndAddress - function.BeginAddress;
        if (address < textStart || address + length > textEnd) continue;

        std::uint64_t hash = 0;
        if (ExtractStubHash(reinterpret_cast<const std::uint8_t*>(address), length,
                reinterpret_cast<const std::uint8_t*>(textStart),
                reinterpret_cast<const std::uint8_t*>(textEnd), hash)) {
            handlers.emplace(hash, reinterpret_cast<Handler>(address));
        }
    }
    {
        std::unique_lock lock(g_handlerMutex);
        g_handlers = std::move(handlers);
        g_failedHandlers.clear();
    }
    return HandlerCount();
}

bool ReadModuleHeaders(HMODULE module, const IMAGE_NT_HEADERS64*& nt) {
    if (!module) return false;
    const auto base = reinterpret_cast<std::uintptr_t>(module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    if (dos->e_lfanew < 0 || dos->e_lfanew > 0xF00) return false;
    const auto* candidate = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (candidate->Signature != IMAGE_NT_SIGNATURE) return false;
    if (candidate->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;
    nt = candidate;
    return true;
}

HMODULE FindProfileModule(const GameProfile*& matchedProfile) {
    matchedProfile = nullptr;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32,
        GetCurrentProcessId());
    if (snapshot == INVALID_HANDLE_VALUE) return nullptr;

    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    HMODULE result = nullptr;
    if (Module32FirstW(snapshot, &entry)) {
        do {
            const IMAGE_NT_HEADERS64* nt = nullptr;
            if (!ReadModuleHeaders(entry.hModule, nt)) continue;
            const GameProfile* profile = MatchProfile(*nt);
            if (!profile) continue;
            result = entry.hModule;
            matchedProfile = profile;
            break;
        } while (Module32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return result;
}

HMODULE ResolveGameModule() {
    for (const wchar_t* name : { L"game_scarlett_master.exe", L"GTA6.exe", L"gta6.exe" }) {
        if (HMODULE module = GetModuleHandleW(name)) {
            XBase::Log::Info("Native: 按模块名定位游戏映像");
            return module;
        }
    }

    const GameProfile* matched = nullptr;
    if (HMODULE module = FindProfileModule(matched)) {
        XBase::Log::Info(std::string("Native: 按版本档案在进程模块中定位游戏映像 ")
            + std::string(matched->name));
        return module;
    }

    XBase::Log::Warn("Native: 进程中没有匹配的版本档案，回退到主模块");
    return GetModuleHandleW(nullptr);
}

bool FindRuntimeSignatures(std::uintptr_t imageBase) {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(imageBase);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(imageBase + dos->e_lfanew);
    const auto* sections = IMAGE_FIRST_SECTION(nt);
    std::uintptr_t textStart = 0;
    std::size_t textSize = 0;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (std::memcmp(sections[i].Name, ".text", 5) == 0) {
            textStart = imageBase + sections[i].VirtualAddress;
            textSize = sections[i].Misc.VirtualSize
                ? sections[i].Misc.VirtualSize : sections[i].SizeOfRawData;
            break;
        }
    }
    if (!textStart || !textSize) {
        SetError("Native: 游戏映像没有 .text 段");
        return false;
    }
    g_runtime.textStart = textStart;
    g_runtime.textEnd = textStart + textSize;

    // Scarlett 1.0.2.1：TLS holder、线程 hash 表与脚本更新函数。
    const std::uintptr_t tls = UniqueMatch(textStart, textSize,
        "48 8B 00 48 8B 90 ?? ?? ?? ?? 31 C0 48 85 D2 75 03 89 01 C3",
        "TLS holder");
    const std::uintptr_t count = UniqueMatch(textStart, textSize,
        "44 8B 05 ?? ?? ?? ?? 45 85 C0 0F 84 ?? ?? ?? ?? 89 F0 41 FF C8 C1 E8 10 31 F0 69 C0 6B CA EB 85",
        "thread hash count");
    const std::uintptr_t update = UniqueMatch(textStart, textSize,
        "41 57 41 56 56 57 55 53 48 83 EC 28 48 8D B1 10 07 00 00",
        "script update");
    if (!tls || !count || !update) return false;

    std::memcpy(&g_runtime.tlsHolderOffset,
        reinterpret_cast<const void*>(tls + 6), sizeof(g_runtime.tlsHolderOffset));

    std::uintptr_t countTarget = 0;
    ResolveRip(count, 3, 7, countTarget);
    g_runtime.threadHashCount = reinterpret_cast<std::uint32_t*>(countTarget);

    const std::uintptr_t pointer = UniqueMatch(count, 0x80,
        "48 8B 15 ?? ?? ?? ?? 44 21 C0 49 89 C1 49 C1 E1 04",
        "thread hash table pointer");
    if (!pointer) return false;
    std::uintptr_t tableTarget = 0;
    ResolveRip(pointer, 3, 7, tableTarget);
    g_runtime.threadHashTable = reinterpret_cast<void**>(tableTarget);
    g_runtime.updateAll = update;

    std::uint32_t threadCount = 0;
    void* threadTable = nullptr;
    if (g_runtime.tlsHolderOffset != 0x1478 ||
        !ReadInteger(countTarget, &threadCount) ||
        !ReadPointer(tableTarget, &threadTable) ||
        threadCount > 4096 || (threadCount != 0 && !threadTable)) {
        SetError("Native: 脚本线程上下文校验失败");
        return false;
    }
    SetStatus("Native: 脚本线程状态有效，已注册线程 "
        + std::to_string(threadCount) + " 个");
    return true;
}

bool InstallHook() {
    const MH_STATUS init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        SetError("Native: MinHook 初始化失败");
        SetState(RuntimeState::HookFailed);
        return false;
    }
    void* original = nullptr;
    const MH_STATUS create = MH_CreateHook(
        reinterpret_cast<void*>(g_runtime.updateAll),
        reinterpret_cast<void*>(&hooked_update_all), &original);
    if (create != MH_OK) {
        SetError("Native: 脚本更新 hook 创建失败");
        MH_Uninitialize();
        SetState(RuntimeState::HookFailed);
        return false;
    }
    g_runtime.originalUpdate = reinterpret_cast<UpdateAllFn>(original);
    const MH_STATUS enable = MH_EnableHook(reinterpret_cast<void*>(g_runtime.updateAll));
    if (enable != MH_OK) {
        SetError("Native: 脚本更新 hook 启用失败");
        MH_RemoveHook(reinterpret_cast<void*>(g_runtime.updateAll));
        MH_Uninitialize();
        g_runtime.originalUpdate = nullptr;
        SetState(RuntimeState::HookFailed);
        return false;
    }
    g_runtime.hookInstalled = true;
    g_hookActive.store(true, std::memory_order_release);
    return true;
}

void DrainQueue() noexcept {
    std::vector<std::function<void()>> batch;
    {
        std::lock_guard lock(g_queueMutex);
        if (g_queue.empty()) return;
        batch.swap(g_queue);
    }
    for (auto& callback : batch) {
        if (!callback) continue;
        try {
            callback();
        } catch (...) {
            SetError("Native: 排队动作抛出异常");
        }
    }
}

void hooked_update_all(void* threadCollection) {
    g_activeHookCalls.fetch_add(1, std::memory_order_acq_rel);
    if (g_runtime.originalUpdate) g_runtime.originalUpdate(threadCollection);
    if (g_ready.load(std::memory_order_acquire)) DrainQueue();
    g_activeHookCalls.fetch_sub(1, std::memory_order_acq_rel);
}

} // namespace

void CallContext::Reset() {
    arguments_ = slots_;
    returnValue_ = returnSlots_;
    count_ = 0;
    reserved_ = 0;
    std::memset(slots_, 0, sizeof(slots_));
    std::memset(returnSlots_, 0, sizeof(returnSlots_));
}

bool CallHandler(std::uint64_t hash, Handler handler, CallContext* context) noexcept {
    if (!handler || !context) return false;
    return CallHandlerImpl(hash, handler, context);
}

bool Initialize(bool allowUnknownProfile) {
    std::lock_guard lock(g_initMutex);
    if (g_ready.load(std::memory_order_acquire)) return true;
    if (g_runtime.hookInstalled) {
        SetError("Native: 已存在未移除的脚本更新 hook，必须重启游戏");
        SetState(RuntimeState::HookFailed);
        return false;
    }
    SetState(RuntimeState::Probing);
    SetStatus("Native: 正在探测 GTA VI 运行时");

    const auto base = reinterpret_cast<std::uintptr_t>(ResolveGameModule());
    if (!base) {
        SetError("Native: 无法获取游戏主模块");
        SetState(RuntimeState::ProfileMismatch);
        return false;
    }
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 0xF00) {
        SetError("Native: 主模块不是有效 PE");
        SetState(RuntimeState::ProfileMismatch);
        return false;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        SetError("Native: 主模块不是 x64 PE");
        SetState(RuntimeState::ProfileMismatch);
        return false;
    }

    g_runtime.imageBase = base;
    g_profile = MatchProfile(*nt);
    if (!g_profile && !allowUnknownProfile) {
        char message[192]{};
        std::snprintf(message, sizeof(message),
            "Native: 未识别的版本 timestamp=0x%08X size=0x%08X，已拒绝安装 hook",
            nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage);
        SetError(message);
        SetState(RuntimeState::ProfileMismatch);
        return false;
    }
    if (!g_profile) {
        XBase::Log::Warn("Native: 未知版本，进入诊断模式；不会保证 feature 可用");
    } else {
        XBase::Log::Info(std::string("Native: 识别版本 ") + std::string(g_profile->name));
    }

    if (!FindRuntimeSignatures(base)) {
        SetState(RuntimeState::PatternMismatch);
        return false;
    }

    SetStatus("Native: 正在从 PE 异常目录解析 handler");
    const std::size_t handlers = ResolveHandlers(
        base, g_runtime.textStart, g_runtime.textEnd);
    if (handlers < 100) {
        SetError("Native: handler 数量过少，拒绝安装 hook");
        SetState(RuntimeState::PatternMismatch);
        return false;
    }
    SetStatus("Native: 已解析 " + std::to_string(handlers) + " 个 handler");
    XBase::Log::Info("Native: 使用 RAGE 调用上下文 args=+0x00 ret=+0x08 count=+0x10");

    if (!InstallHook()) return false;

    g_ready.store(true, std::memory_order_release);
    SetState(RuntimeState::Ready);
    SetStatus("Native: 运行时已就绪，handler " + std::to_string(handlers) + " 个");
    return true;
}

bool Shutdown() {
    std::lock_guard lock(g_initMutex);
    if (!g_runtime.hookInstalled && !g_ready.load(std::memory_order_acquire)) {
        SetState(RuntimeState::Shutdown);
        return true;
    }

    g_ready.store(false, std::memory_order_release);
    {
        std::lock_guard queueLock(g_queueMutex);
        g_queue.clear();
    }
    if (g_runtime.hookInstalled) {
        bool safe = true;
        const MH_STATUS disabled = MH_DisableHook(reinterpret_cast<void*>(g_runtime.updateAll));
        if (disabled == MH_OK) {
            g_hookActive.store(false, std::memory_order_release);
            bool idle = false;
            for (int i = 0; i < 400; ++i) {
                if (g_activeHookCalls.load(std::memory_order_acquire) == 0) {
                    idle = true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            if (!idle) {
                SetError("Native: hook 仍在执行，拒绝移除；DLL 必须保持加载");
                g_ready.store(false, std::memory_order_release);
                SetState(RuntimeState::HookFailed);
                return false;
            }
            if (MH_RemoveHook(reinterpret_cast<void*>(g_runtime.updateAll)) != MH_OK) {
                SetError("Native: hook 移除失败，DLL 必须保持加载");
                safe = false;
            }
        } else {
            SetError("Native: hook 禁用失败，DLL 必须保持加载");
            safe = false;
        }
        if (!safe) {
            g_hookActive.store(false, std::memory_order_release);
            g_ready.store(false, std::memory_order_release);
            SetState(RuntimeState::HookFailed);
            return false;
        }
        g_runtime.hookInstalled = false;
        MH_Uninitialize();
    }
    {
        std::unique_lock handlerLock(g_handlerMutex);
        g_handlers.clear();
        g_failedHandlers.clear();
    }
    g_profile = nullptr;
    SetState(RuntimeState::Shutdown);
    SetStatus("Native: 运行时已关闭");
    return true;
}

bool Ready() {
    return g_ready.load(std::memory_order_acquire);
}

bool HookInstalled() {
    return g_runtime.hookInstalled;
}

std::uintptr_t ImageBase() {
    return g_runtime.imageBase;
}

std::size_t HandlerCount() {
    std::shared_lock lock(g_handlerMutex);
    return g_handlers.size();
}

const GameProfile* Profile() {
    return g_profile;
}

RuntimeState State() {
    return g_state.load(std::memory_order_acquire);
}

const char* Status() {
    static thread_local std::string copy;
    {
        std::lock_guard lock(g_statusMutex);
        copy = g_status;
    }
    return copy.c_str();
}

const char* LastError() {
    static thread_local std::string copy;
    {
        std::lock_guard lock(g_statusMutex);
        copy = g_lastError;
    }
    return copy.c_str();
}

Handler Find(std::uint64_t hash) {
    std::shared_lock lock(g_handlerMutex);
    if (g_failedHandlers.find(hash) != g_failedHandlers.end()) return nullptr;
    const auto it = g_handlers.find(hash);
    return it == g_handlers.end() ? nullptr : it->second;
}

bool Queue(std::function<void()> callback) {
    if (!g_ready.load(std::memory_order_acquire) || !callback) return false;
    std::lock_guard lock(g_queueMutex);
    g_queue.push_back(std::move(callback));
    return true;
}

bool FlushActions(std::uint32_t timeoutMs) {
    if (!Ready()) return false;
    const auto done = std::make_shared<std::atomic<bool>>(false);
    if (!Queue([done] {
            done->store(true, std::memory_order_release);
        })) {
        return false;
    }

    const auto deadline = std::chrono::steady_clock::now() +
        std::chrono::milliseconds(timeoutMs);
    while (!done->load(std::memory_order_acquire)) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

} // namespace XBase::Detail::VI
