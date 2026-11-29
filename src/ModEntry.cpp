#include "Bootstrap.h"

#include <cstdint>
#include <windows.h>

extern "C" void XBasePayloadAttach();
extern "C" void XBasePayloadDetach();

// 单文件 asi 的入口，共享运行时就位后直接跑本模块里的业务入口
BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        if (XBase::Bootstrap::Attach(reinterpret_cast<std::uintptr_t>(module))) {
            XBasePayloadAttach();
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        // 进程退出时共享运行时 DLL 往往已经先一步完成 CRT 析构，
        // 此时再从本模块回调 XBase 会在堆与字符串操作里直接 abort。
        // 系统会回收全部资源，这里不再执行有序卸载。
        if (reserved != nullptr) return TRUE;
        XBasePayloadDetach();
        XBase::Bootstrap::Detach();
    }
    return TRUE;
}
