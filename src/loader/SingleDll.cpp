#include "SingleDll.h"

#if defined(XBASE_SINGLE_DLL)

#include "AsiLoader.h"
#include "BootLog.h"

#include <windows.h>

#include <string>
#include <vector>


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

// ---- 集成能力外部检测 ----
// 思路：XBase 内置了若干能力（如 SilentPatch）。如果游戏目录里已经由外部 asi/插件提供了
// 同名能力，则应停用内置实现，避免重复打补丁（重复 SilentPatch 会触发 0xC0000409 崩溃）。
// 例外：ASI 加载器(APILOADER) 与 modloader 永远由 XBase 自己负责，不在此列。

std::wstring GameRootW() {
    wchar_t exe[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return std::wstring();
    std::wstring path(exe, length);
    const std::size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash + 1);
}

bool FileExistsW(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

// 外部 asi 可能放置的位置：根目录 / scripts / plugins / XBase\Asis（非递归，覆盖常见放置）
bool AnyFilePresent(const std::vector<std::wstring>& fileNames) {
    const std::wstring root = GameRootW();
    if (root.empty()) return false;
    const std::wstring dirs[] = {
        root,
        root + L"scripts\\",
        root + L"plugins\\",
        root + L"XBase\\Asis\\",
    };
    for (const auto& dir : dirs) {
        for (const auto& name : fileNames) {
            if (FileExistsW(dir + name)) return true;
        }
    }
    return false;
}

// 外部是否已提供 SilentPatch（VC/III/SA 命名均覆盖）
bool ExternalSilentPatchPresent() {
    return AnyFilePresent({
        L"SilentPatchIII.asi", L"SilentPatchVC.asi", L"SilentPatchSA.asi",
        L"III.VC.SA.SilentPatch.asi", L"SilentPatch.asi",
    });
}

} // namespace

namespace XBase::Loader {

void SingleDllAttach(void* module) {
    (void)module;
    static volatile LONG attachedOnce = 0;
    if (InterlockedCompareExchange(&attachedOnce, 1, 0) != 0) return;
    InstallCrashHandler();
    BootLog("DllMain: single-dll attach; checking integrated capabilities");

    // 集成能力外部检测（APILOADER / MODLOADER 除外，始终由 XBase 负责）。
    // 若外部已提供同名能力，则停用 XBase 内置实现，避免重复打补丁。
    const bool externalSilentPatch = ExternalSilentPatchPresent();
    if (externalSilentPatch) BootLog("capability: external SilentPatch asi present -> built-in disabled");
    // WindowedMode 外部检测只在 Hooks::PrepareStartupWindowMode 一处处理，这里不再重复。

#if defined(XBASE_SILENTPATCH)
    if (SilentPatchDisabledByFlag()) {
        BootLog("SilentPatch: skipped by XBase_no_silentpatch.txt");
    } else if (externalSilentPatch) {
        BootLog("SilentPatch: built-in disabled (using external SilentPatch)");
    } else {
        BootLog("SilentPatch: begin (built-in)");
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

    // 兼容模式（XBase.asi 由外部 ASI Loader 加载）：启动 IAT 钩子可能已过窗口期，
    // 不再等启动触发器，直接起 worker 只加载 XBase\Asis；外部常规目录交给外部加载器。
    if (ExternalAsiLoaderDetected()) {
        BootLog("asi load: external ASI loader present; loading XBase\\Asis via worker (external mode)");
        HANDLE loadThread = CreateThread(nullptr, 0, AsiLoadFallbackThread, nullptr, 0, nullptr);
        if (loadThread) CloseHandle(loadThread);
    } else if (!XBase::Loader::PrepareStartupTrigger()) {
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
