#include <windows.h>

#include "../plugins/PluginEngine.h"
#include "../loader/SingleDll.h"
#include "../loader/BootLog.h"

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
#if defined(XBASE_SINGLE_DLL)
        // 进入 DllMain 立刻落一条，确认 XBase.dll 的模块入口被执行到
        XBase::Loader::BootLog("DllMain: attach (module entry)");
#endif
        DisableThreadLibraryCalls(module);
#if defined(XBASE_SINGLE_DLL)
        // 单文件形态：注入即装 SilentPatch，并起线程加载 asi 模组
        XBase::Loader::SingleDllAttach(module);
#endif
    } else if (reason == DLL_PROCESS_DETACH) {
        // 进程退出阶段的 DLL 卸载顺序不可控，插件运行时里持有 COM 与线程池，
        // 在这里析构会被后续模块的退出回调重入，直接交给系统回收更安全。
        if (reserved != nullptr) return TRUE;
#if defined(XBASE_SINGLE_DLL)
        XBase::Loader::SingleDllDetach();
#endif
        XBase::Plugins::Shutdown();
    }
    return TRUE;
}
