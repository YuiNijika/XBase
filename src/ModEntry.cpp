#include "Bootstrap.h"
#include "logging/NativeLog.h"

#include <cstdint>
#include <windows.h>

extern "C" void XBasePayloadAttach();
extern "C" void XBasePayloadDetach();

// 单文件 asi 的入口：共享运行时就位后直接跑本模块里的业务入口。
BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        const bool attached = XBase::Bootstrap::Attach(reinterpret_cast<std::uintptr_t>(module));
        XBase::NativeLog::Write("entry", attached ? "INFO" : "WARN",
            attached ? "Bootstrap attached; calling XBasePayloadAttach"
                     : "Bootstrap attach skipped or failed; XBasePayloadAttach not called");
        if (attached) {
            XBasePayloadAttach();
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        if (reserved != nullptr) {
            // 进程退出：CRT/运行时可能已进入收尾，只做一条原生日志，不回调业务模块。
            XBase::NativeLog::Write("entry", "INFO", "mod entry detach (process exit)");
            return TRUE;
        }
        XBasePayloadDetach();
        XBase::Bootstrap::Detach();
    }
    return TRUE;
}
