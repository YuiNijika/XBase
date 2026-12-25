#include <windows.h>

#include <string>

#include <XBase/Log.h>
#include <XBase/Version.h>

#include "../plugins/PluginEngine.h"
#include "../loader/SingleDll.h"
#include "../loader/BootLog.h"

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
#if defined(XBASE_SINGLE_DLL)
        const std::string bootMsg =
            std::string("DllMain: XBase.dll attach (version=") + XBase::GetVersionString() + ")";
        XBase::Loader::BootLog(bootMsg.c_str());
        XBase::Loader::SingleDllAttach(module);
        XBase::Log::Info(std::string("XBase runtime DLL attached (") + XBase::GetVersionString() + ")");
#endif
    } else if (reason == DLL_PROCESS_DETACH) {
        // 进程退出（reserved != nullptr）：不做模块析构、不 FreeLibrary 其他模组、不摘异常钩子，
        // 避免 loader lock 下 CRT/COM 重入崩溃；资源交给 OS 回收，ExitProcess 钩子已记录正常退出。
        if (reserved != nullptr) {
#if defined(XBASE_SINGLE_DLL)
            XBase::Loader::BootLog("DllMain: process exit detach (skip in-process teardown)");
#endif
            return TRUE;
        }

        XBase::Log::Info("XBase runtime DLL detaching (FreeLibrary)");
#if defined(XBASE_SINGLE_DLL)
        XBase::Loader::SingleDllDetach();
#endif
        XBase::Plugins::Shutdown();
#if defined(XBASE_SINGLE_DLL)
        // 在 DLL 代码卸载前摘掉本模块的 VEH/UEF/ExitProcess 钩子，杜绝悬空回调地址。
        XBase::Loader::UninstallCrashHandler();
#endif
    }
    return TRUE;
}
