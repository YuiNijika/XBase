#include "BootLog.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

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

    // 统一放到 <game>\XBase\Logs\Xbase\Boot.log；这里不依赖 Platform，直接建目录。
    const std::wstring xbaseDir = base + L"XBase";
    const std::wstring logsDir = xbaseDir + L"\\Logs\\Xbase";
    CreateDirectoryW(xbaseDir.c_str(), nullptr);
    CreateDirectoryW((xbaseDir + L"\\Logs").c_str(), nullptr);
    CreateDirectoryW(logsDir.c_str(), nullptr);
    return logsDir + L"\\Boot.log";
}

// 仅追加写一行（不持锁），崩溃处理器也安全调用，避免在崩溃线程里抢锁死锁。
void RawAppend(const std::string& line, bool truncateFirst) {
    const std::wstring path = BootLogPath();
    if (path.empty()) return;
    const DWORD disposition = truncateFirst ? CREATE_ALWAYS : OPEN_ALWAYS;
    HANDLE file = CreateFileW(
        path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, disposition, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    SetFilePointer(file, 0, nullptr, FILE_END);
    WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    CloseHandle(file);
}

INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;
CRITICAL_SECTION g_cs;

BOOL CALLBACK InitCs(PINIT_ONCE, PVOID, PVOID*) {
    InitializeCriticalSection(&g_cs);
    return TRUE;
}

std::string TimeStamp() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    char buf[40];
    wsprintfA(buf, "%04d-%02d-%02d %02d:%02d:%02d.%03d", st.wYear, st.wMonth, st.wDay,
              st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    return std::string(buf);
}

bool IsReadable(const void* addr, size_t size) {
    if (!addr) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(addr, &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    const uintptr_t start = reinterpret_cast<uintptr_t>(addr);
    const uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return start + size <= regionEnd;
}

bool IsExecAddress(uintptr_t a) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<void*>(a), &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
    if (mbi.Type != MEM_IMAGE || mbi.State != MEM_COMMIT) return false;
    const DWORD p = mbi.Protect & 0xFF;
    return p == PAGE_EXECUTE || p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE ||
           p == PAGE_EXECUTE_WRITECOPY;
}

struct SymbolEntry {
    std::uint32_t rva = 0;
    std::string name;
};

std::vector<SymbolEntry> LoadSymbols(const std::string& modulePath) {
    std::vector<SymbolEntry> symbols;
    const std::size_t slash = modulePath.find_last_of("\\/");
    const std::string directory = slash == std::string::npos ? std::string() : modulePath.substr(0, slash + 1);
    const std::string moduleName = slash == std::string::npos ? modulePath : modulePath.substr(slash + 1);
    const std::string candidates[] = {
        directory + "symbols\\" + moduleName + ".sym",
        directory + "XBase\\symbols\\" + moduleName + ".sym",
        directory + "XBase\\Library\\symbols\\" + moduleName + ".sym",
    };

    for (const std::string& path : candidates) {
        std::ifstream stream(path);
        if (!stream.is_open()) continue;
        std::string line;
        while (std::getline(stream, line)) {
            std::istringstream input(line);
            std::string address;
            std::string name;
            if (!(input >> address) || !(input >> name)) continue;
            if (address.rfind("0x", 0) != 0 && address.rfind("0X", 0) != 0) continue;
            char* end = nullptr;
            const unsigned long value = std::strtoul(address.c_str() + 2, &end, 16);
            if (!end || *end != '\0' || value > 0xFFFFFFFFUL) continue;
            std::string remainder;
            std::getline(input, remainder);
            if (!remainder.empty()) name += remainder;
            symbols.push_back({static_cast<std::uint32_t>(value), name});
        }
        if (!symbols.empty()) break;
    }

    std::sort(symbols.begin(), symbols.end(), [](const SymbolEntry& left, const SymbolEntry& right) {
        return left.rva < right.rva;
    });
    return symbols;
}

std::string ResolveSymbol(const std::string& modulePath, unsigned offset) {
    static std::string cachedModulePath;
    static std::vector<SymbolEntry> cachedSymbols;
    if (cachedModulePath != modulePath) {
        cachedModulePath = modulePath;
        cachedSymbols = LoadSymbols(modulePath);
    }
    if (cachedSymbols.empty()) return {};

    const auto it = std::upper_bound(
        cachedSymbols.begin(), cachedSymbols.end(), offset,
        [](unsigned value, const SymbolEntry& symbol) { return value < symbol.rva; });
    if (it == cachedSymbols.begin()) return {};
    const SymbolEntry& symbol = *(it - 1);
    std::ostringstream result;
    result << symbol.name << "+0x" << std::hex << std::uppercase << (offset - symbol.rva);
    return result.str();
}

std::string FrameLine(const std::string& ts, int idx, uintptr_t addr, const char* tag) {
    char moduleName[MAX_PATH] = "?";
    char modulePath[MAX_PATH] = {};
    unsigned offset = 0;
    HMODULE mod = nullptr;
    if (addr && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCSTR>(addr), &mod) && mod) {
        GetModuleFileNameA(mod, modulePath, MAX_PATH);
        const char* slash = std::strrchr(modulePath, '\\\\');
        if (!slash) slash = std::strrchr(modulePath, '/');
        if (slash) {
            std::strncpy(moduleName, slash + 1, sizeof(moduleName) - 1);
        } else {
            std::strncpy(moduleName, modulePath, sizeof(moduleName) - 1);
        }
        offset = static_cast<unsigned>(addr - reinterpret_cast<uintptr_t>(mod));
    }
    const std::string symbol = modulePath[0] ? ResolveSymbol(modulePath, offset) : std::string();
    // 崩溃处理器里不能用无边界格式化，符号名长度不可控
    char buf[640];
    std::snprintf(buf, sizeof(buf), "[%s] [XBase.boot] %s#%02d 0x%08X %s+0x%X%s%s\r\n", ts.c_str(), tag, idx,
              static_cast<unsigned>(addr), moduleName, offset,
              symbol.empty() ? "" : " ", symbol.c_str());
    return std::string(buf);
}

LONG WINAPI CrashFilter(EXCEPTION_POINTERS* ep) {
    const std::string ts = TimeStamp();
    DWORD code = 0;
    void* addr = nullptr;
    CONTEXT* ctx = nullptr;
    if (ep) {
        if (ep->ExceptionRecord) {
            code = ep->ExceptionRecord->ExceptionCode;
            addr = ep->ExceptionRecord->ExceptionAddress;
        }
        ctx = ep->ContextRecord;
    }
    // 栈增长触发的 guard-page 访问违例是正常现象，不是崩溃：VEH 阶段跳过（真未处理时 UEF 仍会记）
    if (code == EXCEPTION_ACCESS_VIOLATION && ep && ep->ExceptionRecord &&
        ep->ExceptionRecord->NumberParameters >= 2 && ctx) {
        const uintptr_t fault = static_cast<uintptr_t>(ep->ExceptionRecord->ExceptionInformation[1]);
        const uintptr_t sp = static_cast<uintptr_t>(ctx->Esp);
        if (sp && fault >= sp - 0x20000 && fault <= sp + 0x20000)
            return EXCEPTION_CONTINUE_SEARCH;
    }
    // 只记录致命异常：VEH 首次机会会对 C++ 异常/探针页等频繁触发，过滤掉避免噪声
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_STACK_OVERFLOW:
    case EXCEPTION_IN_PAGE_ERROR:
    case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
    case static_cast<DWORD>(0xC0000409): // STATUS_STACK_BUFFER_OVERRUN
        break;
    default:
        return EXCEPTION_CONTINUE_SEARCH;
    }
    // 同一次崩溃可能被 VEH(首次机会) 和 UEF(未处理) 各触发一次，只记第一次
    static LONG s_crashLogged = 0;
    if (InterlockedCompareExchange(&s_crashLogged, 1, 0) != 0)
        return EXCEPTION_CONTINUE_SEARCH;
    char hdr[220];
    std::snprintf(hdr, sizeof(hdr), "[%s] [XBase.boot] !!! CRASH code=0x%08X\r\n", ts.c_str(), code);
    RawAppend(hdr, false);
    RawAppend(FrameLine(ts, 0, reinterpret_cast<uintptr_t>(addr), "  crash "), false);

    if (ctx) {
        int idx = 0;
        // 1) EBP 帧链回溯
        auto* ebp = reinterpret_cast<uintptr_t*>(static_cast<uintptr_t>(ctx->Ebp));
        uintptr_t eip = static_cast<uintptr_t>(ctx->Eip);
        for (; idx < 32; ++idx) {
            RawAppend(FrameLine(ts, idx, eip, "  stack "), false);
            if (!IsReadable(ebp, 8)) break;
            const uintptr_t next = ebp[0];
            const uintptr_t ret = ebp[1];
            if (next <= reinterpret_cast<uintptr_t>(ebp) ||
                next - reinterpret_cast<uintptr_t>(ebp) > 0x100000 || ret < 0x10000) {
                break;
            }
            ebp = reinterpret_cast<uintptr_t*>(next);
            eip = ret;
        }
        // 2) 栈扫描回退：栈上“指向可执行模块”的返回值也记录
        const uintptr_t sp = static_cast<uintptr_t>(ctx->Esp);
        int found = 0;
        for (uintptr_t p = sp; p < sp + 0x1000 && found < 24; p += 4) {
            if (!IsReadable(reinterpret_cast<void*>(p), 4)) break;
            const uintptr_t v = *reinterpret_cast<uintptr_t*>(p);
            if (v >= 0x10000 && IsExecAddress(v)) {
                RawAppend(FrameLine(ts, ++idx, v, "  scan  "), false);
                ++found;
            }
        }
    }
    RawAppend("[" + ts + "] [XBase.boot] !!! CRASH end\r\n", false);
    return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace

void BootLog(const char* message) {
    InitOnceExecuteOnce(&g_once, InitCs, nullptr, nullptr);
    static bool firstWrite = true;
    std::string line = "[" + TimeStamp() + "] [XBase.boot] ";
    line += message ? message : "";
    line += "\r\n";
    EnterCriticalSection(&g_cs);
    RawAppend(line, firstWrite);
    firstWrite = false;
    LeaveCriticalSection(&g_cs);
}

void InstallCrashHandler() {
    SetUnhandledExceptionFilter(CrashFilter);
    // VEH 先于 UEF 触发，且不会被其它模块（如 CLEO）的 SetUnhandledExceptionFilter 覆盖，
    // 用于稳定捕获“初始化阶段崩溃”的首次异常与栈。
    AddVectoredExceptionHandler(1, reinterpret_cast<PVECTORED_EXCEPTION_HANDLER>(&CrashFilter));
}

} // namespace XBase::Loader
