#pragma once

#include <XBase/Abi.h>

// Minimal host-services state kept in XBase.dll after removal of the QuickJS plugin engine.
// setHostServices / clearHostServices remain part of ABI v5 for hosts like XMenu to
// own panel rendering and narrow runtime Core domains.
namespace XBase::HostBridge {

void SetServices(const XBaseHostServices& services);
void ClearServices();
bool HostDrivesRender();

} // namespace XBase::HostBridge
