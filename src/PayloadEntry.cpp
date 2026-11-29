#include <windows.h>

extern "C" void XBasePayloadAttach();
extern "C" void XBasePayloadDetach();

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        XBasePayloadAttach();
    } else if (reason == DLL_PROCESS_DETACH) {
        if (reserved != nullptr) return TRUE;
        XBasePayloadDetach();
    }
    return TRUE;
}
