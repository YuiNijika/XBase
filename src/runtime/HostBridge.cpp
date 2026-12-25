#include "HostBridge.h"

#include <mutex>

namespace XBase::HostBridge {
namespace {

std::mutex g_mutex;
XBaseHostServices g_services{};
bool g_active = false;

} // namespace

void SetServices(const XBaseHostServices& services) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_services = services;
    g_active = true;
}

void ClearServices() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_services = XBaseHostServices{};
    g_active = false;
}

bool HostDrivesRender() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_active
        && g_services.drawText != nullptr
        && g_services.drawRectFilled != nullptr
        && g_services.drawRect != nullptr
        && g_services.drawLine != nullptr;
}

} // namespace XBase::HostBridge
