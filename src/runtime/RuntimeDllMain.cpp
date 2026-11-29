#include <windows.h>

#include "../plugins/PluginEngine.h"

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_DETACH) {
        // 进程退出阶段的 DLL 卸载顺序不可控，插件运行时里持有 COM 与线程池，
        // 在这里析构会被后续模块的退出回调重入，直接交给系统回收更安全。
        if (reserved != nullptr) return TRUE;
        XBase::Plugins::Shutdown();
    }
    return TRUE;
}
