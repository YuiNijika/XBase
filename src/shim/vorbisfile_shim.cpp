#include <windows.h>

#include <string>

#include "ShimBoot.h"

// vorbisFile.dll proxy shim (SA): forwards ov_* exports to the renamed original
// vorbisHooked.dll and loads XBase.dll from the game root.
// Every thunk pointer defaults to a zero-return stub so an unrenamed or partial
// vorbisHooked.dll degrades to silence instead of jumping to address 0.
HMODULE g_vorbis = nullptr;

extern "C" {

__declspec(naked) void MissingExportStub() {
    __asm { xor eax, eax }
    __asm { ret }
}

#define VF_FWD(name) \
    void* g_##name = reinterpret_cast<void*>(&MissingExportStub); \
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

void* ResolveOrKeep(HMODULE module, const char* name, void* fallback) {
    const FARPROC proc = module ? GetProcAddress(module, name) : nullptr;
    return proc ? reinterpret_cast<void*>(proc) : fallback;
}

std::wstring ModuleDirectory(HMODULE self) {
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(self, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    const wchar_t* slash = wcsrchr(path, L'\\');
    return slash ? std::wstring(path, static_cast<size_t>(slash - path) + 1) : std::wstring();
}

void ResolveExports() {
    g_vorbis = LoadLibraryW(L"vorbisHooked.dll");
    if (!g_vorbis) g_vorbis = LoadLibraryW(L"vorbisFileHooked.dll");
    if (!g_vorbis) {
        char buffer[96]{};
        wsprintfA(buffer, "vorbisHooked.dll load FAILED err=%lu; ov_* returning zero", GetLastError());
        XBase::ShimBoot::Append(L"shim.vorbisFile", buffer);
        return;
    }
    XBase::ShimBoot::Append(L"shim.vorbisFile", "vorbisHooked.dll loaded; resolving ov_* exports");
#define VF_RESOLVE(name) g_##name = ResolveOrKeep(g_vorbis, #name, g_##name);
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

void LoadXBase(const std::wstring& dir) {
    XBase::ShimBoot::Append(L"shim.vorbisFile", "loading XBase.dll");
    const HMODULE loaded = dir.empty() ? nullptr : LoadLibraryW((dir + L"XBase.dll").c_str());
    if (loaded) {
        XBase::ShimBoot::Append(L"shim.vorbisFile", "XBase.dll loaded");
    } else {
        char buffer[64]{};
        wsprintfA(buffer, "XBase.dll load FAILED err=%lu", GetLastError());
        XBase::ShimBoot::Append(L"shim.vorbisFile", buffer);
    }
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        XBase::ShimBoot::Append(L"shim.vorbisFile", "process attach");
        const std::wstring dir = ModuleDirectory(module);
        ResolveExports();
        LoadXBase(dir);
    }
    return TRUE;
}
