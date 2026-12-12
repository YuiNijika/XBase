#include <windows.h>

#include <string>

// vorbisFile.dll 加载桩（SA）。
// SA 从 vorbisFile.dll 取 Ogg vorbisfile 接口，且这是 SA 默认的 ASI loader 槽位。
// 每个 ov_* 导出是一个 naked 的 "jmp [g_ptr]" thunk，DllMain 里从改名后的原版
// vorbisHooked.dll 解析真实地址；调用时寄存器/栈原样透传，等于透明转发，无需知道签名。
// 同时 DllMain 加载同目录 XBase.dll，由 XBase 的内置加载器接管 asi。
// dinput8.dll 不动（那是游戏自带的正版微软 DirectInput8）。

// ---- 全局导出（必须在匿名 namespace 之外，否则是内部链接，.def 无法导出）----
HMODULE g_vorbis = nullptr;

extern "C" {
#define VF_FWD(name) \
    void* g_##name = nullptr; \
    __declspec(dllexport) __declspec(naked) void name() { __asm { jmp dword ptr [g_##name] } }

VF_FWD(ov_bitrate)
VF_FWD(ov_bitrate_instant)
VF_FWD(ov_clear)
VF_FWD(ov_comment)
VF_FWD(ov_crosslap)
VF_FWD(ov_halfrate)
VF_FWD(ov_halfrate_p)
VF_FWD(ov_info)
VF_FWD(ov_open)
VF_FWD(ov_open_callbacks)
VF_FWD(ov_pcm_seek)
VF_FWD(ov_pcm_seek_lap)
VF_FWD(ov_pcm_seek_page)
VF_FWD(ov_pcm_seek_page_lap)
VF_FWD(ov_pcm_tell)
VF_FWD(ov_pcm_total)
VF_FWD(ov_raw_seek)
VF_FWD(ov_raw_seek_lap)
VF_FWD(ov_raw_tell)
VF_FWD(ov_raw_total)
VF_FWD(ov_read)
VF_FWD(ov_read_float)
VF_FWD(ov_seekable)
VF_FWD(ov_serialnumber)
VF_FWD(ov_streams)
VF_FWD(ov_test)
VF_FWD(ov_test_callbacks)
VF_FWD(ov_test_open)
VF_FWD(ov_time_seek)
VF_FWD(ov_time_seek_lap)
VF_FWD(ov_time_seek_page)
VF_FWD(ov_time_seek_page_lap)
VF_FWD(ov_time_tell)
VF_FWD(ov_time_total)
#undef VF_FWD
}

namespace {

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
    std::string line = "[vorbisFile.shim] ";
    line += message ? message : "";
    line += "\r\n";
    DWORD written = 0;
    SetFilePointer(h, 0, nullptr, FILE_END);
    WriteFile(h, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    CloseHandle(h);
}

std::wstring ModuleDirectory(HMODULE self) {
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(self, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    std::wstring full(path, length);
    const std::size_t slash = full.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : full.substr(0, slash + 1);
}

void LoadXBase(const std::wstring& dir) {
    WriteBoot("loading XBase.dll");
    HMODULE loaded = dir.empty() ? nullptr : LoadLibraryW((dir + L"XBase.dll").c_str());
    if (loaded) {
        WriteBoot("XBase.dll loaded");
    } else {
        char buffer[64]{};
        wsprintfA(buffer, "XBase.dll load FAILED err=%lu", GetLastError());
        WriteBoot(buffer);
    }
}

void ResolveExports() {
    g_vorbis = LoadLibraryW(L"vorbisHooked.dll");
    if (!g_vorbis) g_vorbis = LoadLibraryW(L"vorbisFileHooked.dll");
    if (!g_vorbis) {
        char buffer[64]{};
        wsprintfA(buffer, "vorbisHooked.dll load FAILED err=%lu", GetLastError());
        WriteBoot(buffer);
        return;
    }
    WriteBoot("vorbisHooked.dll loaded; resolving ov_* exports");
#define VF_RESOLVE(name) g_##name = reinterpret_cast<void*>(GetProcAddress(g_vorbis, #name));
    VF_RESOLVE(ov_bitrate) VF_RESOLVE(ov_bitrate_instant) VF_RESOLVE(ov_clear) VF_RESOLVE(ov_comment)
    VF_RESOLVE(ov_crosslap) VF_RESOLVE(ov_halfrate) VF_RESOLVE(ov_halfrate_p) VF_RESOLVE(ov_info)
    VF_RESOLVE(ov_open) VF_RESOLVE(ov_open_callbacks) VF_RESOLVE(ov_pcm_seek) VF_RESOLVE(ov_pcm_seek_lap)
    VF_RESOLVE(ov_pcm_seek_page) VF_RESOLVE(ov_pcm_seek_page_lap) VF_RESOLVE(ov_pcm_tell) VF_RESOLVE(ov_pcm_total)
    VF_RESOLVE(ov_raw_seek) VF_RESOLVE(ov_raw_seek_lap) VF_RESOLVE(ov_raw_tell) VF_RESOLVE(ov_raw_total)
    VF_RESOLVE(ov_read) VF_RESOLVE(ov_read_float) VF_RESOLVE(ov_seekable) VF_RESOLVE(ov_serialnumber)
    VF_RESOLVE(ov_streams) VF_RESOLVE(ov_test) VF_RESOLVE(ov_test_callbacks) VF_RESOLVE(ov_test_open)
    VF_RESOLVE(ov_time_seek) VF_RESOLVE(ov_time_seek_lap) VF_RESOLVE(ov_time_seek_page) VF_RESOLVE(ov_time_seek_page_lap)
    VF_RESOLVE(ov_time_tell) VF_RESOLVE(ov_time_total)
#undef VF_RESOLVE
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        WriteBoot("process attach");
        const std::wstring dir = ModuleDirectory(module);
        ResolveExports();
        LoadXBase(dir);
    }
    return TRUE;
}
