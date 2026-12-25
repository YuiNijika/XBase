#include "SingleDll.h"

#if defined(XBASE_SINGLE_DLL)

#include "AsiLoader.h"
#include "BootLog.h"

#include <windows.h>

#include <cwctype>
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
    // 外部加载器模式下延迟 2 秒再扫描 XBase 自有目录：等 UAL 和外部 ModLoader 完成首轮加载，
    // 后续按文件名去重即可跳过它们已加载的重复插件。
    if (XBase::Loader::ExternalAsiLoaderDetected()) Sleep(2000);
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

bool FileNameIsSilentPatch(const std::wstring& name) {
    static const wchar_t* const names[] = {
        L"silentpatchiii.asi", L"silentpatchvc.asi", L"silentpatchsa.asi",
        L"iii.vc.sa.silentpatch.asi", L"silentpatch.asi",
    };
    std::wstring lower = name;
    for (auto& c : lower) c = static_cast<wchar_t>(towlower(c));
    for (const wchar_t* n : names) if (lower == n) return true;
    return false;
}

// 外部 ModLoader 目录（如 modloader\scripts\SilentPatch\SilentPatchVC.asi）里的 SilentPatch 也参与检测，
// 避免内置 SilentPatch 与外部 ModLoader 安装的 SilentPatch 重复打补丁。
bool FindSilentPatchInTree(const std::wstring& dir, int depth) {
    if (depth < 0 || dir.empty()) return false;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        const std::wstring full = dir + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                FindSilentPatchInTree(full + L"\\", depth - 1)) {
                found = true;
                break;
            }
        } else if (FileNameIsSilentPatch(fd.cFileName)) {
            found = true;
            break;
        }
    } while (!found && FindNextFileW(h, &fd));
    FindClose(h);
    return found;
}

// 外部是否已提供 SilentPatch（VC/III/SA 命名均覆盖）
bool ExternalSilentPatchPresent() {
    if (AnyFilePresent({
        L"SilentPatchIII.asi", L"SilentPatchVC.asi", L"SilentPatchSA.asi",
        L"III.VC.SA.SilentPatch.asi", L"SilentPatch.asi",
    })) return true;
    // 已经被外部加载器加载进进程的 SilentPatch 模块也跳过内置安装
    if (GetModuleHandleW(L"SilentPatchVC.asi") || GetModuleHandleW(L"SilentPatchIII.asi") ||
        GetModuleHandleW(L"SilentPatchSA.asi")) return true;
    return FindSilentPatchInTree(GameRootW() + L"modloader\\", 4);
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

    // 外部加载器模式：仍用内置 AsiLoader 覆盖 XBase\Asis 与 XBase\Mods（外部 ModLoader 存在时内置 XBaseModLoader 让位），
    // 直接走延迟 worker 避开外部 UAL/ModLoader 首轮加载窗口，再由文件名去重跳过重复插件。
    if (ExternalAsiLoaderDetected()) {
        BootLog("asi load: external loader mode; scheduling delayed worker for XBase\\Asis and XBase\\Mods scope");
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
