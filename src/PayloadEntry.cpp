#include <windows.h>

#include "logging/NativeLog.h"

extern "C" void XBasePayloadAttach();
extern "C" void XBasePayloadDetach();

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        XBase::NativeLog::Write("payload", "INFO", "payload DLL attach");
        XBasePayloadAttach();
    } else if (reason == DLL_PROCESS_DETACH) {
        if (reserved != nullptr) {
            XBase::NativeLog::Write("payload", "INFO", "payload DLL detach (process exit)");
            return TRUE;
        }
        XBasePayloadDetach();
        XBase::NativeLog::Uninstall();
    }
    return TRUE;
}
