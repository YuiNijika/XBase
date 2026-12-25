#include <windows.h>

#include <string>

#include "ShimBoot.h"

// dinput8.dll proxy shim: forwards DirectInput8Create to System32 dinput8.dll and loads
// XBase.dll from the game root during import resolution.
namespace {

HMODULE g_realDInput8 = nullptr;

FARPROC RealProc(const char* name) {
    if (!g_realDInput8) {
        wchar_t systemDir[MAX_PATH]{};
        const UINT length = GetSystemDirectoryW(systemDir, MAX_PATH);
        const std::wstring path = (length > 0 && length < MAX_PATH)
            ? std::wstring(systemDir, length) + L"\\dinput8.dll"
            : std::wstring(L"C:\\Windows\\System32\\dinput8.dll");
        g_realDInput8 = LoadLibraryW(path.c_str());
    }
    return g_realDInput8 ? GetProcAddress(g_realDInput8, name) : nullptr;
}

void LoadXBase(HMODULE self) {
    wchar_t modulePath[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(self, modulePath, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return;

    const wchar_t* slash = wcsrchr(modulePath, L'\\');
    if (!slash) return;

    wchar_t target[MAX_PATH]{};
    const size_t dirLen = static_cast<size_t>(slash - modulePath) + 1;
    wcsncpy_s(target, modulePath, dirLen);
    wcsncat_s(target, L"XBase.dll", _TRUNCATE);

    XBase::ShimBoot::Append(L"shim.dinput8", "loading XBase.dll");
    const HMODULE loaded = LoadLibraryW(target);
    if (loaded) {
        XBase::ShimBoot::Append(L"shim.dinput8", "XBase.dll loaded");
    } else {
        char buffer[64]{};
        wsprintfA(buffer, "XBase.dll load FAILED err=%lu", GetLastError());
        XBase::ShimBoot::Append(L"shim.dinput8", buffer);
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
        XBase::ShimBoot::Append(L"shim.dinput8", "process attach");
        LoadXBase(module);
    }
    return TRUE;
}
