#include "NativeLog.h"

#include <dbghelp.h>
#include <kiero/minhook/MinHook.h>

#include <cstdint>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>

namespace XBase::NativeLog {
namespace {

constexpr size_t kMaxPath = MAX_PATH;
constexpr uint64_t kMaxBootLogBytes = 8ull * 1024ull * 1024ull;
constexpr size_t kMaxSymbols = 16384;
constexpr size_t kMaxSymbolBytes = 4 * 1024 * 1024;
constexpr size_t kMaxChannelHandles = 64;

struct SymbolRecord {
    unsigned long rva;
    char name[120];
};

wchar_t g_logsDir[kMaxPath] = {};
wchar_t g_bootPath[kMaxPath] = {};
wchar_t g_crashPath[kMaxPath] = {};
wchar_t g_crashDir[kMaxPath] = {};
wchar_t g_statePath[kMaxPath] = {};

INIT_ONCE g_pathsOnce = INIT_ONCE_STATIC_INIT;
INIT_ONCE g_csOnce = INIT_ONCE_STATIC_INIT;
CRITICAL_SECTION g_writeCs;

volatile LONG g_installed = 0;
volatile LONG g_bootRotated = 0;

// 进程内跨模块（运行时 DLL 与静态链接 asi 里的 NativeLog 副本）共享去重标志：
// 一次崩溃/一次正常退出只落一份记录与一份 minidump，会话分隔头也只写一次。
struct SharedLogState {
    volatile LONG crashLogged;
    volatile LONG exitLogged;
    volatile LONG bootHeaderDone;
    volatile LONG sessionChecked;
};
INIT_ONCE g_sharedOnce = INIT_ONCE_STATIC_INIT;
HANDLE g_sharedMapping = nullptr;
SharedLogState* g_sharedState = nullptr;
SharedLogState g_localShared{0, 0, 0, 0};

BOOL CALLBACK InitSharedOnce(PINIT_ONCE, PVOID, PVOID*) {
    g_sharedMapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
        static_cast<DWORD>(sizeof(SharedLogState)), L"Local\\XBase.NativeLog.Shared.v1");
    if (g_sharedMapping) {
        g_sharedState = static_cast<SharedLogState*>(MapViewOfFile(
            g_sharedMapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedLogState)));
    }
    if (!g_sharedState) {
        if (g_sharedMapping) { CloseHandle(g_sharedMapping); g_sharedMapping = nullptr; }
        g_localShared = SharedLogState{0, 0, 0, 0};
        g_sharedState = &g_localShared;
    }
    return TRUE;
}

void EnsureShared() {
    InitOnceExecuteOnce(&g_sharedOnce, InitSharedOnce, nullptr, nullptr);
}

// 崩溃上下文纯指针读取：Install/Write 已预先初始化过映射，不会在这里触发系统调用或锁。
SharedLogState* Shared() {
    return g_sharedState ? g_sharedState : &g_localShared;
}

HANDLE g_channelHandles[kMaxChannelHandles] = {};
SymbolRecord g_symbols[kMaxSymbols] = {};
unsigned long g_symbolCount = 0;

HMODULE g_dbgHelp = nullptr;
using MiniDumpWriteDumpFn = BOOL(WINAPI*)(
    HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
    const MINIDUMP_EXCEPTION_INFORMATION*, const MINIDUMP_USER_STREAM_INFORMATION*, const void*);
MiniDumpWriteDumpFn g_miniDumpWriteDump = nullptr;

using ExitProcessFn = void(WINAPI*)(UINT);
ExitProcessFn g_origExitProcess = nullptr;
ExitProcessFn g_origExitProcessBase = nullptr;
void* g_exitTarget = nullptr;
void* g_exitBaseTarget = nullptr;
bool g_minHookReady = false;

LPTOP_LEVEL_EXCEPTION_FILTER g_previousUef = nullptr;
void* g_vehHandle = nullptr;
std::terminate_handler g_previousTerminate = nullptr;
_invalid_parameter_handler g_previousInvalidParameter = nullptr;
void (*g_previousAbort)(int) = nullptr;
bool g_handlersHooked = false;

void EnsureDirW(const wchar_t* dir) {
    if (!dir || !dir[0]) return;
    wchar_t tmp[kMaxPath]{};
    wcsncpy_s(tmp, dir, _TRUNCATE);
    const size_t len = wcslen(tmp);
    for (size_t i = 3; i < len; ++i) {
        if (tmp[i] == L'\\' || tmp[i] == L'/') {
            tmp[i] = L'\0';
            CreateDirectoryW(tmp, nullptr);
            tmp[i] = L'\\';
        }
    }
    CreateDirectoryW(tmp, nullptr);
}

BOOL CALLBACK InitPathsOnce(PINIT_ONCE, PVOID, PVOID*) {
    wchar_t exe[kMaxPath]{};
    const DWORD n = GetModuleFileNameW(nullptr, exe, kMaxPath);
    if (n == 0 || n >= kMaxPath) return FALSE;
    const wchar_t* slash = wcsrchr(exe, L'\\');
    if (!slash) return FALSE;
    const size_t rootLen = static_cast<size_t>(slash - exe) + 1;

    wcsncpy_s(g_logsDir, exe, rootLen);
    wcscat_s(g_logsDir, L"XBase\\");
    EnsureDirW(g_logsDir);
    wcscat_s(g_logsDir, L"Logs\\");
    EnsureDirW(g_logsDir);

    wcsncpy_s(g_bootPath, g_logsDir, _TRUNCATE);
    wcscat_s(g_bootPath, L"Boot.log");
    wcsncpy_s(g_crashPath, g_logsDir, _TRUNCATE);
    wcscat_s(g_crashPath, L"Crash.log");
    wcsncpy_s(g_crashDir, g_logsDir, _TRUNCATE);
    wcscat_s(g_crashDir, L"Crash\\");
    EnsureDirW(g_crashDir);

    wchar_t exeName[128]{};
    wcsncpy_s(exeName, slash + 1, _TRUNCATE);
    wchar_t* dot = wcsrchr(exeName, L'.');
    if (dot) *dot = L'\0';
    wcsncpy_s(g_statePath, g_logsDir, _TRUNCATE);
    wcscat_s(g_statePath, L"session-");
    wcscat_s(g_statePath, exeName);
    wcscat_s(g_statePath, L".state");
    return TRUE;
}

void EnsurePaths() {
    InitOnceExecuteOnce(&g_pathsOnce, InitPathsOnce, nullptr, nullptr);
}

void EnsureCs() {
    InitOnceExecuteOnce(&g_csOnce, [](PINIT_ONCE, PVOID, PVOID*) -> BOOL {
        InitializeCriticalSection(&g_writeCs);
        return TRUE;
    }, nullptr, nullptr);
}

void AppendWideLine(const wchar_t* path, const char* line, size_t length) {
    HANDLE file = CreateFileW(
        path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(file, line, static_cast<DWORD>(length), &written, nullptr);
    CloseHandle(file);
}

size_t AppendChars(char* dst, size_t cap, size_t pos, const char* text) {
    if (!text) return pos;
    while (*text && pos + 1 < cap) dst[pos++] = *text++;
    dst[pos] = '\0';
    return pos;
}

// 固定 8 位大写十六进制数字（不含 0x 前缀，调用方自己拼前缀）。
size_t AppendHex8(char* dst, size_t cap, size_t pos, unsigned long value) {
    char tmp[9]{};
    for (int i = 0; i < 8; ++i) {
        const unsigned int digit = (value >> (28 - i * 4)) & 0xFu;
        tmp[i] = static_cast<char>(digit < 10 ? ('0' + digit) : ('A' + digit - 10));
    }
    tmp[8] = '\0';
    return AppendChars(dst, cap, pos, tmp);
}

// 不带前导零的最短十六进制数字（偏移量用）。
size_t AppendHexMin(char* dst, size_t cap, size_t pos, unsigned long value) {
    char tmp[9]{};
    for (int i = 0; i < 8; ++i) {
        const unsigned int digit = (value >> (28 - i * 4)) & 0xFu;
        tmp[i] = static_cast<char>(digit < 10 ? ('0' + digit) : ('A' + digit - 10));
    }
    tmp[8] = '\0';
    const char* p = tmp;
    while (*p == '0' && p[1] != '\0') ++p;
    return AppendChars(dst, cap, pos, p);
}

size_t AppendDec(char* dst, size_t cap, size_t pos, unsigned long value) {
    char num[16];
    int i = 0;
    do {
        num[i++] = static_cast<char>('0' + (value % 10));
        value /= 10;
    } while (value > 0 && i < 15);
    while (i > 0 && pos + 1 < cap) dst[pos++] = num[--i];
    dst[pos] = '\0';
    return pos;
}

size_t FormatTimestamp(char* out, size_t cap, bool withMillis) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    if (!withMillis) {
        return static_cast<size_t>(snprintf(out, cap, "%04d-%02d-%02d %02d:%02d:%02d",
            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond));
    }
    return static_cast<size_t>(snprintf(out, cap, "%04d-%02d-%02d %02d:%02d:%02d.%03d",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds));
}

size_t BuildBootLine(char* buf, size_t cap, const char* tag, const char* level, const char* message) {
    char ts[40]{};
    const size_t tsLen = FormatTimestamp(ts, sizeof(ts), true);
    size_t pos = 0;
    if (pos + 1 < cap) { buf[pos++] = '['; buf[pos] = '\0'; }
    pos = AppendChars(buf, cap, pos, ts);
    (void)tsLen;
    pos = AppendChars(buf, cap, pos, "] [");
    pos = AppendChars(buf, cap, pos, level ? level : "INFO");
    pos = AppendChars(buf, cap, pos, "] [");
    pos = AppendChars(buf, cap, pos, tag ? tag : "XBase");
    pos = AppendChars(buf, cap, pos, "] ");
    pos = AppendChars(buf, cap, pos, message ? message : "");
    pos = AppendChars(buf, cap, pos, "\r\n");
    return pos;
}

void AppendAllLogs(const char* line, size_t length) {
    AppendWideLine(g_crashPath, line, length);
    for (size_t i = 0; i < kMaxChannelHandles; ++i) {
        const HANDLE h = const_cast<HANDLE>(InterlockedCompareExchangePointer(
            reinterpret_cast<PVOID volatile*>(&g_channelHandles[i]), nullptr, nullptr));
        if (h && h != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(h, line, static_cast<DWORD>(length), &written, nullptr);
        }
    }
}

bool IsReadableRange(const void* address, size_t size) {
    if (!address || !size) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(address, &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
    if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    const uintptr_t start = reinterpret_cast<uintptr_t>(address);
    const uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return start + size >= start && start + size <= regionEnd;
}

bool IsExecutableAddress(uintptr_t address) {
    if (address < 0x10000) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<void*>(address), &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
    if (mbi.State != MEM_COMMIT) return false;
    const DWORD p = mbi.Protect & 0xFF;
    return p == PAGE_EXECUTE || p == PAGE_EXECUTE_READ ||
        p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
}

void ResolveAddressInto(uintptr_t address, char* out, size_t cap) {
    size_t pos = 0;
    char modulePath[kMaxPath] = {};
    HMODULE module = nullptr;
    if (address && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(address), &module) && module) {
        GetModuleFileNameA(module, modulePath, kMaxPath);
    }
    const char* name = strrchr(modulePath, '\\');
    name = name ? name + 1 : (modulePath[0] ? modulePath : "?");
    unsigned long offset = 0;
    if (module) {
        offset = static_cast<unsigned long>(address - reinterpret_cast<uintptr_t>(module));
        if (module == GetModuleHandleW(nullptr) && g_symbolCount > 0) {
            long lo = 0;
            long hi = static_cast<long>(g_symbolCount) - 1;
            long best = -1;
            while (lo <= hi) {
                const long mid = (lo + hi) / 2;
                if (g_symbols[mid].rva <= offset) {
                    best = mid;
                    lo = mid + 1;
                } else {
                    hi = mid - 1;
                }
            }
            if (best >= 0) {
                pos = AppendChars(out, cap, pos, name);
                pos = AppendChars(out, cap, pos, "!");
                pos = AppendChars(out, cap, pos, g_symbols[best].name);
                const unsigned long delta = offset - g_symbols[best].rva;
                if (delta != 0) {
                    pos = AppendChars(out, cap, pos, "+0x");
                    pos = AppendHexMin(out, cap, pos, delta);
                }
                return;
            }
        }
    }
    pos = AppendChars(out, cap, pos, name);
    pos = AppendChars(out, cap, pos, "+0x");
    pos = AppendHexMin(out, cap, pos, offset);
}

void WriteFrameLine(uintptr_t address, int index, const char* kind) {
    char line[512]{};
    size_t pos = AppendChars(line, sizeof(line), 0, "  ");
    pos = AppendChars(line, sizeof(line), pos, kind);
    if (index >= 0) {
        pos = AppendChars(line, sizeof(line), pos, " #");
        pos = AppendDec(line, sizeof(line), pos, static_cast<unsigned long>(index));
    }
    pos = AppendChars(line, sizeof(line), pos, " 0x");
    pos = AppendHex8(line, sizeof(line), pos, static_cast<unsigned long>(address));
    pos = AppendChars(line, sizeof(line), pos, "  ");
    char resolved[320]{};
    ResolveAddressInto(address, resolved, sizeof(resolved));
    pos = AppendChars(line, sizeof(line), pos, resolved);
    pos = AppendChars(line, sizeof(line), pos, "\r\n");
    AppendAllLogs(line, pos);
}

void PreloadExeSymbols() {
    wchar_t exePath[kMaxPath]{};
    if (GetModuleFileNameW(nullptr, exePath, kMaxPath) == 0) return;
    const wchar_t* slash = wcsrchr(exePath, L'\\');
    const size_t rootLen = slash ? static_cast<size_t>(slash - exePath) + 1 : 0;
    const wchar_t* exeFile = slash ? slash + 1 : exePath;

    wchar_t symPath[kMaxPath]{};
    const wchar_t* roots[] = { L"", L"XBase\\Library\\symbols\\", L"XBase\\symbols\\" };
    HANDLE file = INVALID_HANDLE_VALUE;
    for (const wchar_t* rel : roots) {
        wcsncpy_s(symPath, exePath, rootLen);
        wcscat_s(symPath, rel);
        wcscat_s(symPath, exeFile);
        wcscat_s(symPath, L".sym");
        file = CreateFileW(symPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) break;
    }
    if (file == INVALID_HANDLE_VALUE) return;

    static char buffer[kMaxSymbolBytes + 1];
    DWORD total = 0;
    for (;;) {
        DWORD read = 0;
        if (!ReadFile(file, buffer + total, static_cast<DWORD>(kMaxSymbolBytes - total), &read, nullptr) || read == 0) break;
        total += read;
        if (total >= kMaxSymbolBytes) break;
    }
    CloseHandle(file);
    buffer[total] = '\0';

    char* cursor = buffer;
    while (*cursor && g_symbolCount < kMaxSymbols) {
        char* end = cursor;
        while (*end && *end != '\n' && *end != '\r') ++end;
        const char saved = *end;
        *end = '\0';
        if (cursor[0] != '#' && (strncmp(cursor, "0x", 2) == 0 || strncmp(cursor, "0X", 2) == 0)) {
            char* nameSep = cursor;
            while (*nameSep && *nameSep != ' ' && *nameSep != '\t') ++nameSep;
            if (*nameSep) {
                *nameSep = '\0';
                ++nameSep;
                while (*nameSep == ' ' || *nameSep == '\t') ++nameSep;
                const unsigned long rva = strtoul(cursor, nullptr, 16);
                if (*nameSep) {
                    SymbolRecord& rec = g_symbols[g_symbolCount++];
                    rec.rva = rva;
                    strncpy_s(rec.name, nameSep, _TRUNCATE);
                }
            }
        }
        if (!saved) break;
        cursor = end + 1;
        while (*cursor == '\r' || *cursor == '\n') ++cursor;
    }

    // Sort ascending by RVA with simple shell sort (runs once at init, avoids heap alloc).
    for (size_t gap = g_symbolCount / 2; gap > 0; gap /= 2) {
        for (size_t i = gap; i < g_symbolCount; ++i) {
            SymbolRecord temp = g_symbols[i];
            size_t j = i;
            while (j >= gap && g_symbols[j - gap].rva > temp.rva) {
                g_symbols[j] = g_symbols[j - gap];
                j -= gap;
            }
            g_symbols[j] = temp;
        }
    }
}

void WriteStateFile(const char* stateWord) {
    char line[64]{};
    size_t pos = AppendDec(line, sizeof(line), 0, GetCurrentProcessId());
    pos = AppendChars(line, sizeof(line), pos, " ");
    pos = AppendChars(line, sizeof(line), pos, stateWord);
    AppendChars(line, sizeof(line), pos, "\r\n");

    HANDLE file = CreateFileW(g_statePath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(file, line, static_cast<DWORD>(strlen(line)), &written, nullptr);
    CloseHandle(file);
}

void CheckPreviousSession() {
    EnsurePaths();
    HANDLE file = CreateFileW(g_statePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        char buf[64]{};
        DWORD read = 0;
        ReadFile(file, buf, sizeof(buf) - 1, &read, nullptr);
        CloseHandle(file);
        unsigned long pid = strtoul(buf, nullptr, 10);
        if (pid > 0 && pid != GetCurrentProcessId() && strstr(buf, "clean") == nullptr) {
            HANDLE proc = OpenProcess(SYNCHRONIZE, FALSE, pid);
            if (proc) {
                CloseHandle(proc);
            } else {
                Write("session", "WARN", "previous session ended abnormally (no clean exit recorded)");
            }
        }
    }
    WriteStateFile("running");
}

void WriteMinidumpSafe(EXCEPTION_POINTERS* ep) {
    if (!g_miniDumpWriteDump) return;
    wchar_t dumpPath[kMaxPath]{};
    wcsncpy_s(dumpPath, g_crashDir, _TRUNCATE);
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t tail[96]{};
    wsprintfW(tail, L"crash_%04d%02d%02d_%02d%02d%02d_%lu.dmp",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, GetCurrentProcessId());
    wcscat_s(dumpPath, tail);

    HANDLE file = CreateFileW(dumpPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;

    MINIDUMP_EXCEPTION_INFORMATION mei{};
    mei.ThreadId = GetCurrentThreadId();
    mei.ExceptionPointers = ep;
    mei.ClientPointers = FALSE;

    __try {
        g_miniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file,
            MiniDumpNormal, ep ? &mei : nullptr, nullptr, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    CloseHandle(file);

    char msg[300]{};
    size_t pos = AppendChars(msg, sizeof(msg), 0, "minidump: XBase\\Logs\\Crash\\");
    char narrow[96]{};
    WideCharToMultiByte(CP_UTF8, 0, tail, -1, narrow, sizeof(narrow), nullptr, nullptr);
    pos = AppendChars(msg, sizeof(msg), pos, narrow);
    pos = AppendChars(msg, sizeof(msg), pos, "\r\n");
    AppendAllLogs(msg, pos);
}

void WriteHexField(char* line, size_t cap, size_t& pos, const char* label, unsigned long value) {
    pos = AppendChars(line, cap, pos, label);
    pos = AppendChars(line, cap, pos, "0x");
    pos = AppendHex8(line, cap, pos, value);
}

void RecordCrashSafe(DWORD code, EXCEPTION_POINTERS* ep, const char* source, uintptr_t faultAddress) {
    WriteStateFile("crash");
    char line[512]{};
    size_t pos = AppendChars(line, sizeof(line), 0, "\r\n[");
    char ts[40]{};
    FormatTimestamp(ts, sizeof(ts), false);
    pos = AppendChars(line, sizeof(line), pos, ts);
    pos = AppendChars(line, sizeof(line), pos, "] [ERROR] [crash] !!! FATAL via ");
    pos = AppendChars(line, sizeof(line), pos, source ? source : "exception");
    WriteHexField(line, sizeof(line), pos, " code=", code);
    WriteHexField(line, sizeof(line), pos, " address=",
        static_cast<unsigned long>(reinterpret_cast<uintptr_t>(
            ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionAddress : nullptr)));
    WriteHexField(line, sizeof(line), pos, " thread=", GetCurrentThreadId());
    pos = AppendChars(line, sizeof(line), pos, "\r\n");
    AppendAllLogs(line, pos);

    if (faultAddress) {
        pos = AppendChars(line, sizeof(line), 0, "  fault memory address 0x");
        pos = AppendHex8(line, sizeof(line), pos, static_cast<unsigned long>(faultAddress));
        pos = AppendChars(line, sizeof(line), pos, "\r\n");
        AppendAllLogs(line, pos);
    }

    WriteFrameLine(reinterpret_cast<uintptr_t>(
        ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionAddress : nullptr), -1, "exc");
    if (ep && ep->ContextRecord) {
        uintptr_t ebp = ep->ContextRecord->Ebp;
        uintptr_t eip = ep->ContextRecord->Eip;
        for (int i = 0; i < 32; ++i) {
            WriteFrameLine(eip, i, "ebp");
            uintptr_t nextEbp[2] = {0, 0};
            if (!IsReadableRange(reinterpret_cast<const void*>(ebp), sizeof(nextEbp))) break;
            __try {
                nextEbp[0] = reinterpret_cast<uintptr_t*>(ebp)[0];
                nextEbp[1] = reinterpret_cast<uintptr_t*>(ebp)[1];
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                break;
            }
            if (nextEbp[0] <= ebp || nextEbp[0] - ebp > 0x100000 || nextEbp[1] < 0x10000) break;
            ebp = nextEbp[0];
            eip = nextEbp[1];
        }

        const uintptr_t sp = ep->ContextRecord->Esp;
        int found = 0;
        int index = 0;
        for (uintptr_t p = sp; p < sp + 0x2000 && found < 24; p += 4) {
            if (!IsReadableRange(reinterpret_cast<const void*>(p), 4)) break;
            uintptr_t value = 0;
            __try {
                value = *reinterpret_cast<const uintptr_t*>(p);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                break;
            }
            if (IsExecutableAddress(value)) {
                WriteFrameLine(value, index++, "stk");
                ++found;
            }
        }
    }
    WriteMinidumpSafe(ep);
    AppendAllLogs("!!! crash handler end\r\n", 23);
}

bool IsFatalCode(DWORD code) {
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_STACK_OVERFLOW:
    case EXCEPTION_IN_PAGE_ERROR:
    case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
    case 0xC0000409UL: // STATUS_STACK_BUFFER_OVERRUN / fastfail
    case 0xC0000374UL: // heap corruption
        return true;
    default:
        return false;
    }
}

bool IsGuardPageNearStack(EXCEPTION_POINTERS* ep) {
    if (!ep || !ep->ExceptionRecord || !ep->ContextRecord ||
        ep->ExceptionRecord->NumberParameters < 2) return false;
    const uintptr_t fault = static_cast<uintptr_t>(ep->ExceptionRecord->ExceptionInformation[1]);
    const uintptr_t sp = static_cast<uintptr_t>(ep->ContextRecord->Esp);
    return sp && fault >= sp - 0x20000 && fault <= sp + 0x20000;
}

LONG WINAPI VectoredHandler(EXCEPTION_POINTERS* ep) {
    // 首次机会 VEH 只抓不可恢复的致命异常（fastfail、堆破坏、EXCEPTION_NONCONTINUABLE），
    // 普通可恢复 AV 交给 UEF 处理：避免 ModLoader 等插件用 SEH 保护的内存探测触发假 FATAL dump。
    if (ep && ep->ExceptionRecord) {
        const DWORD code = ep->ExceptionRecord->ExceptionCode;
        const bool nonContinuable =
            code == 0xC0000409UL || code == 0xC0000374UL ||
            (ep->ExceptionRecord->ExceptionFlags & EXCEPTION_NONCONTINUABLE) != 0;
        if (IsFatalCode(code) && nonContinuable && !IsGuardPageNearStack(ep)) {
            if (InterlockedCompareExchange(&Shared()->crashLogged, 1, 0) == 0) {
                RecordCrashSafe(code, ep, "VEH",
                    ep->ExceptionRecord->NumberParameters >= 2
                        ? static_cast<uintptr_t>(ep->ExceptionRecord->ExceptionInformation[1]) : 0);
            }
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

LONG WINAPI UnhandledExceptionHandler(EXCEPTION_POINTERS* ep) {
    // UEF 只在异常未被任何 SEH 处理时才调用，普通可恢复异常到这里才是真实致命崩溃。
    if (ep && ep->ExceptionRecord && IsFatalCode(ep->ExceptionRecord->ExceptionCode)) {
        if (InterlockedCompareExchange(&Shared()->crashLogged, 1, 0) == 0) {
            RecordCrashSafe(ep->ExceptionRecord->ExceptionCode, ep, "UEF",
                ep->ExceptionRecord->NumberParameters >= 2
                    ? static_cast<uintptr_t>(ep->ExceptionRecord->ExceptionInformation[1]) : 0);
        }
    }
    if (g_previousUef && g_previousUef != &UnhandledExceptionHandler) {
        return g_previousUef(ep);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void HandleTerminate() {
    if (InterlockedCompareExchange(&Shared()->crashLogged, 1, 0) == 0) {
        RecordCrashSafe(0xE06D7363UL, nullptr, "std::terminate", 0);
    }
    if (g_previousTerminate && g_previousTerminate != &HandleTerminate) g_previousTerminate();
    else std::abort();
}

void __cdecl HandleInvalidParameter(const wchar_t* expression, const wchar_t* function,
    const wchar_t* file, unsigned int line, uintptr_t reserved) {
    char msg[256]{};
    size_t pos = AppendChars(msg, sizeof(msg), 0, "CRT invalid parameter");
    pos = AppendChars(msg, sizeof(msg), pos, " line=");
    AppendDec(msg, sizeof(msg), pos, line);
    if (function && function[0]) {
        char fn[64]{};
        WideCharToMultiByte(CP_UTF8, 0, function, -1, fn, sizeof(fn), nullptr, nullptr);
        pos = strlen(msg);
        pos = AppendChars(msg, sizeof(msg), pos, " fn=");
        AppendChars(msg, sizeof(msg), pos, fn);
    }
    Write("crt", "ERROR", msg);
    if (g_previousInvalidParameter && g_previousInvalidParameter != &HandleInvalidParameter) {
        g_previousInvalidParameter(expression, function, file, line, reserved);
    }
}

void HandleAbortSignal(int) {
    if (InterlockedCompareExchange(&Shared()->crashLogged, 1, 0) == 0) {
        RecordCrashSafe(0xC0000409UL, nullptr, "SIGABRT", 0);
    }
    signal(SIGABRT, SIG_DFL);
    std::abort();
}

void OnProcessExit(UINT code, ExitProcessFn original) {
    if (InterlockedCompareExchange(&Shared()->exitLogged, 1, 0) == 0) {
        EnsurePaths();
        // 已记录过致命崩溃的进程即使随后进入 ExitProcess，也不能把状态标成 clean。
        const bool crashed = Shared()->crashLogged != 0;
        WriteStateFile(crashed ? "crash" : "clean");
        char msg[128]{};
        size_t pos = AppendChars(msg, sizeof(msg), 0, "ExitProcess code=0x");
        pos = AppendHex8(msg, sizeof(msg), pos, code);
        if (crashed) pos = AppendChars(msg, sizeof(msg), pos, " (after fatal crash)");
        char line[512]{};
        const size_t len = BuildBootLine(line, sizeof(line), "process", "INFO", msg);
        AppendWideLine(g_bootPath, line, len);
        const char* note = "XBase process ExitProcess\r\n";
        for (size_t i = 0; i < kMaxChannelHandles; ++i) {
            const HANDLE h = const_cast<HANDLE>(InterlockedCompareExchangePointer(
                reinterpret_cast<PVOID volatile*>(&g_channelHandles[i]), nullptr, nullptr));
            if (h && h != INVALID_HANDLE_VALUE) {
                DWORD written = 0;
                WriteFile(h, note, static_cast<DWORD>(strlen(note)), &written, nullptr);
            }
        }
    }
    original(code);
}

void WINAPI ExitProcessDetour(UINT code) {
    if (g_origExitProcess) OnProcessExit(code, g_origExitProcess);
}

void WINAPI ExitProcessBaseDetour(UINT code) {
    if (g_origExitProcessBase) OnProcessExit(code, g_origExitProcessBase);
}

void PreloadDbgHelp() {
    g_dbgHelp = LoadLibraryW(L"dbghelp.dll");
    if (!g_dbgHelp) return;
    g_miniDumpWriteDump = reinterpret_cast<MiniDumpWriteDumpFn>(
        GetProcAddress(g_dbgHelp, "MiniDumpWriteDump"));
}

void InstallExitHooks() {
    const MH_STATUS status = MH_Initialize();
    if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED) return;
    g_minHookReady = true;

    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    HMODULE kb = GetModuleHandleW(L"kernelbase.dll");
    if (k32) {
        void* target = reinterpret_cast<void*>(GetProcAddress(k32, "ExitProcess"));
        if (target && MH_CreateHook(target, reinterpret_cast<void*>(&ExitProcessDetour),
                reinterpret_cast<void**>(&g_origExitProcess)) == MH_OK) {
            MH_EnableHook(target);
            g_exitTarget = target;
        }
    }
    if (kb) {
        void* target = reinterpret_cast<void*>(GetProcAddress(kb, "ExitProcess"));
        if (target && target != g_exitTarget && MH_CreateHook(target,
                reinterpret_cast<void*>(&ExitProcessBaseDetour),
                reinterpret_cast<void**>(&g_origExitProcessBase)) == MH_OK) {
            MH_EnableHook(target);
            g_exitBaseTarget = target;
        }
    }
}

} // namespace

void Write(const char* tag, const char* level, const char* message) {
    EnsurePaths();
    EnsureCs();
    EnsureShared();

    EnterCriticalSection(&g_writeCs);
    if (InterlockedCompareExchange(&g_bootRotated, 1, 0) == 0) {
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (GetFileAttributesExW(g_bootPath, GetFileExInfoStandard, &info)) {
            ULARGE_INTEGER size{};
            size.LowPart = info.nFileSizeLow;
            size.HighPart = info.nFileSizeHigh;
            if (size.QuadPart > kMaxBootLogBytes) {
                wchar_t renamed[kMaxPath]{};
                wcsncpy_s(renamed, g_logsDir, _TRUNCATE);
                wcscat_s(renamed, L"Boot.previous.log");
                MoveFileExW(g_bootPath, renamed, MOVEFILE_REPLACE_EXISTING);
            }
        }
    }
    if (InterlockedCompareExchange(&Shared()->bootHeaderDone, 1, 0) == 0) {
        char sep[256]{};
        const size_t pos = BuildBootLine(sep, sizeof(sep), "session", "INFO", "---------------- session start ----------------");
        AppendWideLine(g_bootPath, sep, pos);
    }
    char line[2048];
    const size_t length = BuildBootLine(line, sizeof(line), tag, level, message);
    AppendWideLine(g_bootPath, line, length);
    LeaveCriticalSection(&g_writeCs);
}

void RegisterChannelHandle(HANDLE handle, bool add) {
    if (!handle || handle == INVALID_HANDLE_VALUE) return;
    if (add) {
        for (size_t i = 0; i < kMaxChannelHandles; ++i) {
            HANDLE expected = nullptr;
            if (InterlockedCompareExchangePointer(
                    reinterpret_cast<PVOID volatile*>(&g_channelHandles[i]), handle, expected) == expected) {
                return;
            }
        }
        return;
    }
    for (size_t i = 0; i < kMaxChannelHandles; ++i) {
        InterlockedCompareExchangePointer(
            reinterpret_cast<PVOID volatile*>(&g_channelHandles[i]), nullptr, handle);
    }
}

void Install() {
    if (InterlockedCompareExchange(&g_installed, 1, 0) != 0) return;
    EnsurePaths();
    EnsureCs();
    EnsureShared();
    PreloadDbgHelp();
    PreloadExeSymbols();

    if (InterlockedCompareExchange(&Shared()->sessionChecked, 1, 0) == 0) {
        CheckPreviousSession();
    }

    g_vehHandle = AddVectoredExceptionHandler(1, &VectoredHandler);
    g_previousUef = SetUnhandledExceptionFilter(&UnhandledExceptionHandler);
    g_previousTerminate = std::set_terminate(&HandleTerminate);
    g_previousInvalidParameter = _set_invalid_parameter_handler(&HandleInvalidParameter);
    g_previousAbort = signal(SIGABRT, &HandleAbortSignal);
    g_handlersHooked = true;
    InstallExitHooks();
    Write("XBase", "INFO", "native crash and exit handlers installed");
}

void Uninstall() {
    if (InterlockedCompareExchange(&g_installed, 0, 1) != 1) return;
    if (g_exitTarget) {
        MH_DisableHook(g_exitTarget);
        MH_RemoveHook(g_exitTarget);
        g_exitTarget = nullptr;
    }
    if (g_exitBaseTarget) {
        MH_DisableHook(g_exitBaseTarget);
        MH_RemoveHook(g_exitBaseTarget);
        g_exitBaseTarget = nullptr;
    }
    if (g_vehHandle) {
        RemoveVectoredExceptionHandler(g_vehHandle);
        g_vehHandle = nullptr;
    }
    if (g_handlersHooked) {
        // Only restore a hook slot if nobody else replaced ours afterwards.
        LPTOP_LEVEL_EXCEPTION_FILTER curUef = SetUnhandledExceptionFilter(g_previousUef);
        if (curUef && curUef != &UnhandledExceptionHandler) SetUnhandledExceptionFilter(curUef);

        std::terminate_handler prevTerm = std::set_terminate(g_previousTerminate);
        if (prevTerm && prevTerm != &HandleTerminate) std::set_terminate(prevTerm);

        _invalid_parameter_handler prevInv =
            _set_invalid_parameter_handler(g_previousInvalidParameter);
        if (prevInv && prevInv != &HandleInvalidParameter) _set_invalid_parameter_handler(prevInv);

        if (g_previousAbort && g_previousAbort != SIG_DFL) {
            void (*curSig)(int) = signal(SIGABRT, g_previousAbort);
            if (curSig && curSig != SIG_DFL && curSig != &HandleAbortSignal) {
                signal(SIGABRT, curSig);
            }
        }
        g_handlersHooked = false;
    }
    Write("XBase", "INFO", "native handlers uninstalled (module detach)");
}

} // namespace XBase::NativeLog
