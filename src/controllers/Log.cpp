#include <XBase/Log.h>
#include <XBase/Platform.h>
#include <XBase/Version.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <initializer_list>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#include <Windows.h>
#include <dbghelp.h>

#include "LogInternal.h"
#include "../logging/NativeLog.h"

namespace {

static constexpr size_t MAX_ENTRIES = 600;

struct Channel {
    HANDLE handle = INVALID_HANDLE_VALUE;
    std::string pathUtf8;
    std::vector<XBase::Log::Entry> entries;
    std::size_t totalCount = 0;
    int refCount = 0;
    std::mutex mtx;
};

struct Registry {
    std::map<std::wstring, Channel*> byPath;
    std::map<HMODULE, Channel*> byCallerModule;
    Channel* defaultChannel = nullptr;
    std::mutex mtx;
};

Registry& GetRegistry() {
    // 故意常驻：进程退出阶段 CRT 析构顺序不可控，日志注册表交操作系统回收。
    static Registry* registry = new Registry();
    return *registry;
}

bool s_stackTraceEnabled = true;
thread_local bool s_inBacktrace = false;
std::mutex s_dbgMutex;

// ---------------------------------------------------------------------------
// 符号解析：优先使用 dbghelp（PDB），其次读取 XBase 随附的游戏符号表，
// 再解析模块 PE 导出表，最后用序言扫描兜底。这样日志里的调用栈既能定位到
// 本工程函数，也能把游戏 exe 的地址还原成真实函数名和所属段。
// ---------------------------------------------------------------------------
struct DbgHelpApi {
    HMODULE module = nullptr;
    decltype(&SymInitialize) initialize = nullptr;
    decltype(&SymFromAddr) fromAddress = nullptr;
    decltype(&SymSetOptions) setOptions = nullptr;
    decltype(&SymCleanup) cleanup = nullptr;
    bool ready = false;
    bool tried = false;
};

struct ExportSymbol {
    std::uint32_t rva = 0;
    std::string name;
};

struct SectionInfo {
    std::string name;
    std::uint32_t beginRva = 0;
    std::uint32_t endRva = 0;
    std::uint32_t rawSize = 0;
    bool executable = false;
};

struct ModuleImage {
    std::string name;
    std::uintptr_t base = 0;
    bool headersParsed = false;
    bool peValid = false;
    std::vector<SectionInfo> sections;
    bool exportsParsed = false;
    std::vector<ExportSymbol> exports;
    bool sdkSymbolsParsed = false;
    std::vector<ExportSymbol> sdkSymbols;
    bool functionsParsed = false;
    std::vector<std::uint32_t> functionStarts;
};

DbgHelpApi& Dbg() {
    static DbgHelpApi api;
    if (api.tried) return api;
    api.tried = true;
    api.module = LoadLibraryExA("dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!api.module) return api;
    api.initialize = reinterpret_cast<decltype(&SymInitialize)>(
        GetProcAddress(api.module, "SymInitialize"));
    api.fromAddress = reinterpret_cast<decltype(&SymFromAddr)>(
        GetProcAddress(api.module, "SymFromAddr"));
    api.setOptions = reinterpret_cast<decltype(&SymSetOptions)>(
        GetProcAddress(api.module, "SymSetOptions"));
    api.cleanup = reinterpret_cast<decltype(&SymCleanup)>(
        GetProcAddress(api.module, "SymCleanup"));
    if (!api.initialize || !api.fromAddress) return api;
    api.setOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES |
        SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
    api.ready = api.initialize(GetCurrentProcess(), nullptr, TRUE) != FALSE;
    return api;
}

ModuleImage* FindModuleImage(std::uintptr_t base, const char* name) {
    // 符号缓存按线程隔离，避免多个线程同时错误时争用同一个 map。
    thread_local std::map<std::uintptr_t, ModuleImage> cache;
    auto found = cache.find(base);
    if (found != cache.end()) return &found->second;
    ModuleImage image;
    image.base = base;
    image.name = name ? name : "unknown";
    cache.emplace(base, image);
    return &cache.find(base)->second;
}

const IMAGE_NT_HEADERS* PeHeaders(ModuleImage& image) {
    if (!image.base) return nullptr;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image.base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
        image.base + static_cast<std::uintptr_t>(dos->e_lfanew));
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;
    return nt;
}

// 解析 PE 段表：把 RVA 归类到 .text / .rdata / .data 等具体段，用于给地址标注"段"。
void ParseSections(ModuleImage& image) {
    if (image.headersParsed) return;
    image.headersParsed = true;
    const IMAGE_NT_HEADERS* nt = PeHeaders(image);
    if (!nt) return;
    image.peValid = true;

    const unsigned count = nt->FileHeader.NumberOfSections;
    if (count == 0 || count > 96) return;
    const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
    for (unsigned index = 0; index < count; ++index) {
        SectionInfo info;
        char rawName[9] = {};
        std::memcpy(rawName, section[index].Name, 8);
        info.name = rawName;
        info.beginRva = section[index].VirtualAddress;
        info.rawSize = section[index].SizeOfRawData;
        const std::uint32_t virtualSize =
            section[index].Misc.VirtualSize ? section[index].Misc.VirtualSize : info.rawSize;
        info.endRva = info.beginRva + virtualSize;
        info.executable = (section[index].Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0;
        image.sections.push_back(info);
    }
}

std::string SectionOf(ModuleImage& image, std::uint32_t offset) {
    ParseSections(image);
    for (const SectionInfo& section : image.sections) {
        if (offset >= section.beginRva && offset < section.endRva) {
            std::ostringstream out;
            out << section.name << "+0x" << std::hex << std::uppercase
                << (offset - section.beginRva);
            return out.str();
        }
    }
    return {};
}

bool IsExecutableOffset(ModuleImage& image, std::uint32_t offset) {
    ParseSections(image);
    for (const SectionInfo& section : image.sections) {
        if (offset >= section.beginRva && offset < section.endRva) {
            return section.executable;
        }
    }
    return false;
}

// 判断一个字节序列是否像 32 位 MSVC 函数序言。没有符号表时用它推断函数边界。
bool LooksLikePrologue(const unsigned char* data, std::size_t remaining) {
    const auto startsWith = [&](std::initializer_list<unsigned char> pattern) {
        if (remaining < pattern.size()) return false;
        std::size_t index = 0;
        for (unsigned char byte : pattern) {
            if (data[index++] != byte) return false;
        }
        return true;
    };
    if (startsWith({0x55, 0x8B, 0xEC})) return true;             // push ebp; mov ebp,esp
    if (startsWith({0x8B, 0xFF, 0x55, 0x8B, 0xEC})) return true; // hotpatch + push ebp
    if (startsWith({0x53, 0x8B, 0xDC})) return true;             // push ebx; mov ebx,esp
    if (startsWith({0x83, 0xEC})) return true;                   // sub esp,imm8
    if (startsWith({0x81, 0xEC})) return true;                   // sub esp,imm32
    if (startsWith({0x6A, 0xFF, 0x68})) return true;             // push -1; push imm32 (SEH)
    return false;
}

// 没有 PDB / 导出表时，扫描可执行段里的函数序言，得到一组函数起点用于近似还原函数。
void ParseFunctions(ModuleImage& image) {
    if (image.functionsParsed) return;
    image.functionsParsed = true;
    ParseSections(image);

    constexpr std::uint32_t kMaxScanBytes = 32u * 1024u * 1024u;
    for (const SectionInfo& section : image.sections) {
        if (!section.executable) continue;
        const std::uint32_t size = section.rawSize
            ? section.rawSize
            : (section.endRva - section.beginRva);
        if (size < 5 || size > kMaxScanBytes) continue;
        const auto* data = reinterpret_cast<const unsigned char*>(image.base + section.beginRva);
        image.functionStarts.push_back(section.beginRva);
        for (std::uint32_t index = 1; index + 4 < size; ++index) {
            if (LooksLikePrologue(data + index, size - index)) {
                image.functionStarts.push_back(section.beginRva + index);
            }
        }
    }
    std::sort(image.functionStarts.begin(), image.functionStarts.end());
    image.functionStarts.erase(
        std::unique(image.functionStarts.begin(), image.functionStarts.end()),
        image.functionStarts.end());
    if (image.functionStarts.size() > 200000) image.functionStarts.resize(200000);
}

std::string NearestFunction(ModuleImage& image, std::uint32_t offset) {
    ParseFunctions(image);
    if (image.functionStarts.empty()) return {};
    auto it = std::upper_bound(image.functionStarts.begin(), image.functionStarts.end(), offset);
    if (it == image.functionStarts.begin()) return {};
    const std::uint32_t start = *(--it);
    std::ostringstream out;
    out << "sub_" << std::hex << std::uppercase << start;
    if (offset != start) out << "+0x" << std::hex << std::uppercase << (offset - start);
    return out.str();
}

std::string TrimAscii(std::string value) {
    const auto notSpace = [](unsigned char ch) { return !std::isspace(ch); };
    const auto begin = std::find_if(value.begin(), value.end(), notSpace);
    if (begin == value.end()) return {};
    const auto end = std::find_if(value.rbegin(), value.rend(), notSpace).base();
    return std::string(begin, end);
}

bool ReadSdkSymbolFile(const std::string& path, std::vector<ExportSymbol>& symbols) {
    std::string content;
    if (!XBase::Platform::ReadTextFile(path, content)) return false;

    std::istringstream lines(content);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);
        line = TrimAscii(line);
        if (line.empty() || line[0] == '#') continue;

        std::size_t separator = line.find('\t');
        if (separator == std::string::npos) separator = line.find(' ');
        if (separator == std::string::npos) continue;

        const std::string address = TrimAscii(line.substr(0, separator));
        const std::string name = TrimAscii(line.substr(separator + 1));
        if (address.empty() || name.empty()) continue;

        char* end = nullptr;
        const unsigned long long value = std::strtoull(address.c_str(), &end, 16);
        if (!end || *end != '\0' || value > 0xFFFFFFFFull) continue;
        symbols.push_back({
            static_cast<std::uint32_t>(value),
            name,
        });
    }

    std::sort(symbols.begin(), symbols.end(),
        [](const ExportSymbol& a, const ExportSymbol& b) { return a.rva < b.rva; });
    symbols.erase(
        std::unique(symbols.begin(), symbols.end(),
            [](const ExportSymbol& a, const ExportSymbol& b) { return a.rva == b.rva; }),
        symbols.end());
    return !symbols.empty();
}

// 从 plugin-sdk 生成的 `<模块名>.sym` 读取 RVA 到函数名的映射。
// 查找顺序覆盖“与 exe 同目录”“XBase\symbols”“XBase\Library\symbols”
// 和 XBase 运行时 DLL 同目录，发布包与开发目录都能直接使用。
void ParseSdkSymbols(ModuleImage& image) {
    if (image.sdkSymbolsParsed) return;
    image.sdkSymbolsParsed = true;
    if (!image.base || image.name.empty()) return;

    std::vector<std::string> candidates;
    char modulePath[MAX_PATH] = {};
    if (GetModuleFileNameA(reinterpret_cast<HMODULE>(image.base), modulePath, MAX_PATH)) {
        candidates.push_back(std::string(modulePath) + ".sym");
    }

    const std::string xbase = XBase::Platform::XBaseDirectory();
    if (!xbase.empty()) {
        candidates.push_back(xbase + "symbols\\" + image.name + ".sym");
        candidates.push_back(xbase + "Library\\symbols\\" + image.name + ".sym");
    }

    const std::string moduleDirectory = XBase::Platform::CurrentModuleDirectory();
    if (!moduleDirectory.empty()) {
        candidates.push_back(moduleDirectory + "symbols\\" + image.name + ".sym");
    }

    for (const std::string& path : candidates) {
        std::vector<ExportSymbol> parsed;
        if (ReadSdkSymbolFile(path, parsed)) {
            image.sdkSymbols = std::move(parsed);
            return;
        }
    }
}

std::string NearestSymbol(
    const std::vector<ExportSymbol>& symbols, std::uint32_t offset) {
    if (symbols.empty()) return {};
    auto it = std::upper_bound(
        symbols.begin(), symbols.end(), offset,
        [](std::uint32_t value, const ExportSymbol& symbol) { return value < symbol.rva; });
    if (it == symbols.begin()) return {};
    const ExportSymbol& nearest = *(--it);
    std::ostringstream out;
    out << nearest.name;
    const std::uint32_t delta = offset - nearest.rva;
    if (delta != 0) out << "+0x" << std::hex << std::uppercase << delta;
    return out.str();
}

std::string NearestSdkSymbol(ModuleImage& image, std::uint32_t offset) {
    ParseSdkSymbols(image);
    return NearestSymbol(image.sdkSymbols, offset);
}

// 解析 PE 导出表，按 RVA 升序保存函数名，用于给游戏 exe 提供最近导出符号。
void ParseExports(ModuleImage& image) {
    if (image.exportsParsed) return;
    image.exportsParsed = true;
    if (!image.base) return;

    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image.base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
        image.base + static_cast<std::uintptr_t>(dos->e_lfanew));
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    const IMAGE_DATA_DIRECTORY& dir =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (dir.VirtualAddress == 0 || dir.Size == 0) return;

    const auto* exports = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(
        image.base + dir.VirtualAddress);
    if (exports->NumberOfNames > 65535 || exports->NumberOfFunctions > 65535) return;

    const auto* names = reinterpret_cast<const std::uint32_t*>(
        image.base + exports->AddressOfNames);
    const auto* ordinals = reinterpret_cast<const std::uint16_t*>(
        image.base + exports->AddressOfNameOrdinals);
    const auto* functions = reinterpret_cast<const std::uint32_t*>(
        image.base + exports->AddressOfFunctions);

    image.exports.reserve(exports->NumberOfNames);
    for (std::uint32_t i = 0; i < exports->NumberOfNames; ++i) {
        const std::uint16_t ordinal = ordinals[i];
        if (ordinal >= exports->NumberOfFunctions) continue;
        const auto* rawName = reinterpret_cast<const char*>(
            image.base + names[i]);
        if (!rawName || !rawName[0]) continue;
        image.exports.push_back({functions[ordinal], rawName});
    }
    std::sort(image.exports.begin(), image.exports.end(),
        [](const ExportSymbol& a, const ExportSymbol& b) { return a.rva < b.rva; });
    image.exports.erase(
        std::unique(image.exports.begin(), image.exports.end(),
            [](const ExportSymbol& a, const ExportSymbol& b) { return a.rva == b.rva; }),
        image.exports.end());
}

std::string NearestExport(ModuleImage& image, std::uint32_t offset) {
    ParseExports(image);
    return NearestSymbol(image.exports, offset);
}

std::string TryPdbSymbol(std::uintptr_t address) {
    // DbgHelp 的查询不是并发安全的；日志线程忙时直接回退到 SDK 符号，
    // 不在崩溃路径上等待锁。
    std::unique_lock<std::mutex> lock(s_dbgMutex, std::try_to_lock);
    if (!lock.owns_lock()) return {};
    DbgHelpApi& api = Dbg();
    if (!api.ready) return {};
    char buffer[sizeof(SYMBOL_INFO) + MAX_SYM_NAME * sizeof(TCHAR)] = {};
    auto* symbol = reinterpret_cast<SYMBOL_INFO*>(buffer);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen = MAX_SYM_NAME;
    DWORD64 displacement = 0;
    if (!api.fromAddress(GetCurrentProcess(), static_cast<DWORD64>(address),
            &displacement, symbol)) {
        return {};
    }
    std::ostringstream out;
    out << symbol->Name;
    if (displacement != 0) out << "+0x" << std::hex << std::uppercase << displacement;
    return out.str();
}

std::string ResolveFrame(std::uintptr_t address) {
    std::ostringstream out;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<void*>(address), &mbi, sizeof(mbi)) ||
        !mbi.AllocationBase) {
        out << "0x" << std::hex << std::uppercase << address;
        return out.str();
    }
    const std::uintptr_t base = reinterpret_cast<std::uintptr_t>(mbi.AllocationBase);
    const std::uintptr_t offset = address - base;
    char modulePath[MAX_PATH] = {};
    if (!GetModuleFileNameA(static_cast<HMODULE>(mbi.AllocationBase), modulePath, MAX_PATH)) {
        std::strcpy(modulePath, "unknown");
    }
    const char* name = std::strrchr(modulePath, '\\');
    name = name ? name + 1 : modulePath;

    ModuleImage* image = FindModuleImage(base, name);
    const std::string section = SectionOf(*image, static_cast<std::uint32_t>(offset));

    // 依次尝试：PDB 符号 → SDK 函数符号 → 导出表 → 序言扫描 → 模块内偏移。
    // 非可执行段只信任 PDB，避免把 .rdata/.data 地址错认成前一个函数。
    std::string function;
    const std::string pdb = TryPdbSymbol(address);
    if (!pdb.empty()) {
        function = pdb;
    } else if (IsExecutableOffset(*image, static_cast<std::uint32_t>(offset))) {
        const std::string sdkName = NearestSdkSymbol(*image, static_cast<std::uint32_t>(offset));
        if (!sdkName.empty()) {
            function = sdkName;
        }

        const std::string exportName = NearestExport(*image, static_cast<std::uint32_t>(offset));
        if (function.empty() && !exportName.empty()) {
            function = exportName;
        }
        if (function.empty()) {
            function = NearestFunction(*image, static_cast<std::uint32_t>(offset));
        }
    }

    out << name;
    if (!function.empty()) {
        out << "!" << function;
    } else {
        out << "+0x" << std::hex << std::uppercase << offset;
    }
    if (!section.empty()) {
        out << " (" << section << ")";
    }
    return out.str();
}

std::string Timestamp() {
    std::time_t t = std::time(nullptr);
    std::tm now;
    localtime_s(&now, &t);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &now);
    return buf;
}

const char* LevelName(XBase::Log::Level level) {
    switch (level) {
    case XBase::Log::Level::Debug: return "DEBUG";
    case XBase::Log::Level::Info:  return "INFO";
    case XBase::Log::Level::Warn:  return "WARN";
    case XBase::Log::Level::Error: return "ERROR";
    }
    return "UNKNOWN";
}

bool LooksLikeUtf8(const char* text) {
    if (!text) return true;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(text);
    while (*p) {
        if (*p <= 0x7F) {
            ++p;
            continue;
        }
        if ((*p & 0xE0) == 0xC0) {
            if ((p[1] & 0xC0) != 0x80) return false;
            p += 2;
            continue;
        }
        if ((*p & 0xF0) == 0xE0) {
            if ((p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80) return false;
            p += 3;
            continue;
        }
        if ((*p & 0xF8) == 0xF0) {
            if ((p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80 || (p[3] & 0xC0) != 0x80) return false;
            p += 4;
            continue;
        }
        return false;
    }
    return true;
}

// 系统窄字符编码转 UTF-8，兼容外部传入的窄字符串
std::string AcpToUtf8(const char* acp) {
    if (!acp || !acp[0]) return {};
    const int wideLen = MultiByteToWideChar(CP_ACP, 0, acp, -1, nullptr, 0);
    if (wideLen <= 1) return acp;
    std::wstring wide(static_cast<std::size_t>(wideLen - 1), L'\0');
    MultiByteToWideChar(CP_ACP, 0, acp, -1, wide.data(), wideLen);
    return XBase::Platform::WideToUtf8(wide);
}

// 日志消息统一成 UTF-8，合法 UTF-8 原样保留，否则按系统窄字符编码转码
std::string NormalizeToUtf8(const char* message) {
    if (!message) return {};
    if (LooksLikeUtf8(message)) return message;
    return AcpToUtf8(message);
}

std::string GetDefaultLogPath() {
    return XBase::Platform::LogsDirectory() + "XBase.log";
}

bool EnsureDir(const std::string& path) {
    const std::size_t pos = path.find_last_of("\\/");
    if (pos == std::string::npos) return false;
    return XBase::Platform::EnsureDirectory(path.substr(0, pos));
}

std::wstring LowerPathKey(const std::wstring& path) {
    std::wstring key = path;
    if (!key.empty()) CharLowerBuffW(key.data(), static_cast<DWORD>(key.size()));
    return key;
}

std::wstring PreviousLogPath(const std::wstring& path) {
    const std::size_t slash = path.find_last_of(L"\\/");
    const std::size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash)) {
        return path + L".previous";
    }
    return path.substr(0, dot) + L".previous" + path.substr(dot);
}

// 直接把字节写入未缓冲内核句柄：WriteFile 返回即进入内核缓存，进程崩溃时无需 flush 也不会丢尾部。
bool WriteBytesUnlocked(Channel* channel, const std::string& bytes) {
    if (!channel || channel->handle == INVALID_HANDLE_VALUE || bytes.empty()) return false;
    DWORD written = 0;
    const BOOL ok = WriteFile(
        channel->handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
    return ok != FALSE && written == bytes.size();
}

void WriteRawUnlocked(Channel* channel, XBase::Log::Level level, const char* message) {
    if (!channel) return;
    const std::string ts = Timestamp();
    const std::string utf8Message = NormalizeToUtf8(message);
    const std::string line =
        "[" + ts + "] [" + LevelName(level) + "] " + utf8Message + "\r\n";
    WriteBytesUnlocked(channel, line);

    XBase::Log::Entry entry;
    entry.level = level;
    entry.text = utf8Message;
    entry.timestamp = ts;
    channel->entries.push_back(std::move(entry));
    if (channel->entries.size() > MAX_ENTRIES) {
        channel->entries.erase(channel->entries.begin());
    }
    channel->totalCount++;
}

void AppendBacktraceUnlocked(Channel* channel, XBase::Log::Level level, int skip) {
    if (s_inBacktrace) return;
    s_inBacktrace = true;

    void* frames[32] = {};
    const USHORT captured = CaptureStackBackTrace(
        static_cast<DWORD>(skip < 0 ? 0 : skip),
        static_cast<DWORD>(std::size(frames)),
        frames,
        nullptr);
    for (USHORT index = 0; index < captured; ++index) {
        std::ostringstream line;
        line << "  调用栈 " << std::dec << index << ": "
             << ResolveFrame(reinterpret_cast<std::uintptr_t>(frames[index]));
        WriteRawUnlocked(channel, level, line.str().c_str());
    }

    s_inBacktrace = false;
}

void WriteChannel(Channel* channel, XBase::Log::Level level, const char* message) {
    if (!channel) return;
    std::lock_guard<std::mutex> lock(channel->mtx);
    WriteRawUnlocked(channel, level, message);
    if (level == XBase::Log::Level::Error && s_stackTraceEnabled && !s_inBacktrace) {
        AppendBacktraceUnlocked(channel, level, 2);
    }
}

Channel* AcquireChannel(const std::string& pathUtf8) {
    if (pathUtf8.empty()) return nullptr;
    EnsureDir(pathUtf8);
    Registry& reg = GetRegistry();
    const std::wstring widePath = XBase::Platform::Utf8ToWide(pathUtf8);
    const std::wstring key = LowerPathKey(widePath);

    std::lock_guard<std::mutex> lock(reg.mtx);
    auto existing = reg.byPath.find(key);
    if (existing != reg.byPath.end() && existing->second->handle != INVALID_HANDLE_VALUE) {
        ++existing->second->refCount;
        return existing->second;
    }

    // 首次打开该路径时把上一次会话日志改名为 .previous 保留，绝不 trunc 抹掉崩溃现场。
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(widePath.c_str(), GetFileExInfoStandard, &info) &&
        (info.nFileSizeLow != 0 || info.nFileSizeHigh != 0)) {
        const std::wstring prevPath = PreviousLogPath(widePath);
        MoveFileExW(widePath.c_str(), prevPath.c_str(), MOVEFILE_REPLACE_EXISTING);
    }

    HANDLE handle = CreateFileW(
        widePath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        XBase::NativeLog::Write("log", "WARN", ("failed to open log file: " + pathUtf8).c_str());
        return nullptr;
    }

    Channel* channel = new Channel();
    channel->handle = handle;
    channel->pathUtf8 = pathUtf8;
    channel->refCount = 1;

    DWORD sizeLow = GetFileSize(handle, nullptr);
    if (sizeLow == 0) {
        const char bom[] = { '\xEF', '\xBB', '\xBF' };
        WriteBytesUnlocked(channel, bom);
    }

    XBase::NativeLog::RegisterChannelHandle(handle, true);
    reg.byPath[key] = channel;
    return channel;
}

// 从注册表摘除并关闭一个 Channel 引用；Channel 结构体本身常驻不 delete，
// 避免并发写者已取出指针尚未进锁时被释放。
void ReleaseChannel(Channel* channel) {
    if (!channel) return;
    {
        Registry& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mtx);
        --channel->refCount;
        if (channel->refCount > 0) return;
        for (auto it = reg.byPath.begin(); it != reg.byPath.end(); ) {
            if (it->second == channel) it = reg.byPath.erase(it);
            else ++it;
        }
    }

    std::lock_guard<std::mutex> lock(channel->mtx);
    WriteRawUnlocked(channel, XBase::Log::Level::Info, "Log channel closed");
    XBase::NativeLog::RegisterChannelHandle(channel->handle, false);
    if (channel->handle != INVALID_HANDLE_VALUE) {
        CloseHandle(channel->handle);
        channel->handle = INVALID_HANDLE_VALUE;
    }
}

void SetDefaultChannel(Channel* channel) {
    Registry& reg = GetRegistry();
    Channel* previous = nullptr;
    {
        std::lock_guard<std::mutex> lock(reg.mtx);
        previous = reg.defaultChannel;
        reg.defaultChannel = channel;
    }
    ReleaseChannel(previous);
}

Channel* DefaultOrAutoInit() {
    {
        Registry& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mtx);
        if (reg.defaultChannel && reg.defaultChannel->handle != INVALID_HANDLE_VALUE) {
            return reg.defaultChannel;
        }
    }
    // 未显式 Init 时也保证初始化阶段的日志能落盘，不静默丢弃。
    XBase::NativeLog::Install();
    const std::string path = GetDefaultLogPath();
    Channel* channel = AcquireChannel(path);
    if (channel) {
        const std::string msg = std::string("XBase Log auto-initialized (") + XBase::GetVersionString() + ")";
        WriteChannel(channel, XBase::Log::Level::Info, msg.c_str());
    }
    SetDefaultChannel(channel);
    return channel;
}

} // namespace

namespace XBase::Log {

void Init(const char* filePath) {
    const std::string path = (filePath && filePath[0]) ? filePath : GetDefaultLogPath();
    XBase::NativeLog::Install();
    Channel* channel = AcquireChannel(path);
    if (!channel) return;
    SetDefaultChannel(channel);
    const std::string msg = std::string("XBase Log initialized (") + XBase::GetVersionString() + ", " + path + ")";
    WriteChannel(channel, Level::Info, msg.c_str());
}

void InitForMod(const char* modName, const char* filePath) {
    const std::string path = (filePath && filePath[0])
        ? std::string(filePath)
        : XBase::Platform::ModLogPath((modName && modName[0]) ? modName : "Common");
    XBase::NativeLog::Install();
    Channel* channel = AcquireChannel(path);
    if (!channel) return;
    SetDefaultChannel(channel);
    const std::string msg = std::string("Log initialized for mod ") +
        (modName ? modName : "Common") + " (" + XBase::GetVersionString() + ")";
    WriteChannel(channel, Level::Info, msg.c_str());
}

void Shutdown() {
    SetDefaultChannel(nullptr);
}

bool IsInitialized() {
    Registry& reg = GetRegistry();
    std::lock_guard<std::mutex> lock(reg.mtx);
    return reg.defaultChannel && reg.defaultChannel->handle != INVALID_HANDLE_VALUE;
}

void Write(Level level, const char* message) {
    WriteChannel(DefaultOrAutoInit(), level, message);
}

void Write(Level level, const std::string& message) {
    Write(level, message.c_str());
}

void Debug(const char* message) { Write(Level::Debug, message); }
void Info(const char* message)  { Write(Level::Info, message); }
void Warn(const char* message)  { Write(Level::Warn, message); }
void Error(const char* message) { Write(Level::Error, message); }

void Debug(const std::string& message) { Write(Level::Debug, message); }
void Info(const std::string& message)  { Write(Level::Info, message); }
void Warn(const std::string& message)  { Write(Level::Warn, message); }
void Error(const std::string& message) { Write(Level::Error, message); }

void SetStackTraceEnabled(bool enabled) {
    s_stackTraceEnabled = enabled;
}

bool IsStackTraceEnabled() {
    return s_stackTraceEnabled;
}

void Trace(const char* message) {
    Channel* channel = DefaultOrAutoInit();
    if (!channel) return;
    std::lock_guard<std::mutex> lock(channel->mtx);
    WriteRawUnlocked(channel, Level::Info, message ? message : "");
    AppendBacktraceUnlocked(channel, Level::Info, 2);
}

void Trace(const std::string& message) {
    Trace(message.c_str());
}

void ErrorWithTrace(const char* message) {
    Channel* channel = DefaultOrAutoInit();
    if (!channel) return;
    std::lock_guard<std::mutex> lock(channel->mtx);
    WriteRawUnlocked(channel, Level::Error, message ? message : "");
    AppendBacktraceUnlocked(channel, Level::Error, 2);
}

void ErrorWithTrace(const std::string& message) {
    ErrorWithTrace(message.c_str());
}

std::string ResolveAddress(const void* address) {
    return ResolveFrame(reinterpret_cast<std::uintptr_t>(address));
}

std::vector<Entry> GetEntries() {
    Channel* channel = DefaultOrAutoInit();
    if (!channel) return {};
    std::lock_guard<std::mutex> lock(channel->mtx);
    return channel->entries;
}

std::size_t GetTotalCount() {
    Channel* channel = DefaultOrAutoInit();
    if (!channel) return 0;
    std::lock_guard<std::mutex> lock(channel->mtx);
    return channel->totalCount;
}

std::string GetText() {
    Channel* channel = DefaultOrAutoInit();
    if (!channel) return {};
    std::lock_guard<std::mutex> lock(channel->mtx);
    std::ostringstream oss;
    for (const auto& e : channel->entries) {
        oss << "[" << e.timestamp << "] [" << LevelName(e.level) << "] " << e.text << "\n";
    }
    return oss.str();
}

std::string GetLogDirectory() {
    Channel* channel = DefaultOrAutoInit();
    if (!channel) return {};
    std::lock_guard<std::mutex> lock(channel->mtx);
    const std::size_t slash = channel->pathUtf8.find_last_of("\\/");
    return slash == std::string::npos ? std::string() : channel->pathUtf8.substr(0, slash + 1);
}

std::string GetLogFilePath() {
    Channel* channel = DefaultOrAutoInit();
    if (!channel) return {};
    std::lock_guard<std::mutex> lock(channel->mtx);
    return channel->pathUtf8;
}

namespace Detail {

void InitForModule(HMODULE caller, const char* modName, const char* filePath) {
    const std::string name = (modName && modName[0]) ? modName : "Common";
    const std::string path = (filePath && filePath[0])
        ? std::string(filePath)
        : XBase::Platform::ModLogPath(name.c_str());
    NativeLog::Install();
    Channel* channel = AcquireChannel(path);
    if (!channel) return;

    Channel* previous = nullptr;
    {
        Registry& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mtx);
        auto it = reg.byCallerModule.find(caller);
        if (it != reg.byCallerModule.end()) {
            previous = it->second;
            it->second = channel;
        } else {
            reg.byCallerModule[caller] = channel;
        }
    }
    ReleaseChannel(previous);
    WriteChannel(channel, Level::Info, ("Log initialized for mod " + name).c_str());
}

void WriteForModule(HMODULE caller, Level level, const char* message) {
    Channel* channel = nullptr;
    {
        Registry& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mtx);
        auto it = reg.byCallerModule.find(caller);
        if (it != reg.byCallerModule.end()) channel = it->second;
    }
    WriteChannel(channel ? channel : DefaultOrAutoInit(), level, message);
}

void ShutdownForModule(HMODULE caller) {
    Channel* target = nullptr;
    {
        Registry& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mtx);
        auto it = reg.byCallerModule.find(caller);
        if (it != reg.byCallerModule.end()) {
            target = it->second;
            reg.byCallerModule.erase(it);
        }
    }
    if (target) ReleaseChannel(target);
}

} // namespace Detail

} // namespace XBase::Log
