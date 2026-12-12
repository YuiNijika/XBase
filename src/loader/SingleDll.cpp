#include "SingleDll.h"

#if defined(XBASE_SINGLE_DLL)

#include "AsiLoader.h"
#include "BootLog.h"

#include <windows.h>

#include <string>


#if defined(XBASE_BACKEND_VC)
extern "C" void SilentPatchVC_Install();
#elif defined(XBASE_BACKEND_III)
extern "C" void SilentPatchIII_Install();
#elif defined(XBASE_BACKEND_SA)
extern "C" void SilentPatchSA_Install();
#endif


namespace {

DWORD WINAPI AsiLoadFallbackThread(LPVOID) {
    XBase::Loader::BootLog("asi load: begin (fallback worker)");
    XBase::Loader::Install();
    XBase::Loader::BootLog("asi load: done (fallback worker)");
    return 0;
}

// <game>\XBase_no_silentpatch.txt 存在时跳过补丁，用于隔离“是否 SilentPatch 导致崩溃”。
bool SilentPatchDisabledByFlag() {
    wchar_t exe[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return false;
    std::wstring path(exe, length);
    const std::size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return false;
    const std::wstring flag = path.substr(0, slash + 1) + L"XBase_no_silentpatch.txt";
    return GetFileAttributesW(flag.c_str()) != INVALID_FILE_ATTRIBUTES;
}


} // namespace

namespace XBase::Loader {

void SingleDllAttach(void* module) {
    (void)module;
    InstallCrashHandler();
    BootLog("DllMain: single-dll attach; checking SilentPatch");

#if defined(XBASE_SILENTPATCH)
    if (SilentPatchDisabledByFlag()) {
        BootLog("SilentPatch: skipped by XBase_no_silentpatch.txt");
    } else {
        BootLog("SilentPatch: begin");
        __try {
#if defined(XBASE_BACKEND_VC)
            SilentPatchVC_Install();
#elif defined(XBASE_BACKEND_III)
            SilentPatchIII_Install();
#elif defined(XBASE_BACKEND_SA)
            SilentPatchSA_Install();
#endif
            BootLog("SilentPatch: ok");
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            char buffer[64]{};
            wsprintfA(buffer, "SilentPatch: EXCEPTION 0x%08X", GetExceptionCode());
            BootLog(buffer);
        }
    }
#else
    BootLog("SilentPatch: not linked for this target");
#endif

    if (!XBase::Loader::PrepareStartupTrigger()) {
        BootLog("asi load: startup trigger unavailable; loading from worker fallback");
        HANDLE loadThread = CreateThread(nullptr, 0, AsiLoadFallbackThread, nullptr, 0, nullptr);
        if (loadThread) CloseHandle(loadThread);
    }
}

void SingleDllDetach() {
    BootLog("DllMain: single-dll detach");
    XBase::Loader::Shutdown();
}

} // namespace XBase::Loader

#endif // XBASE_SINGLE_DLL
