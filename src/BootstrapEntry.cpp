#include "Bootstrap.h"
#include "logging/NativeLog.h"

#include <cstdint>
#include <windows.h>

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        XBase::Bootstrap::Attach(reinterpret_cast<std::uintptr_t>(module));
    } else if (reason == DLL_PROCESS_DETACH) {
        if (reserved != nullptr) {
            XBase::NativeLog::Write("entry", "INFO", "bootstrap entry detach (process exit)");
            return TRUE;
        }
        XBase::Bootstrap::Detach();
    }
    return TRUE;
}
