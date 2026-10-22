#pragma once

#include <XBase/Bounce.h>

namespace XBase::Detail::BounceBackend {

bool Init();
void NotifyGameInit();
void Process();
void Shutdown();
bool SetSettings(const XBase::Bounce::Settings& settings);
XBase::Bounce::Settings GetSettings();

} // namespace XBase::Detail::BounceBackend
