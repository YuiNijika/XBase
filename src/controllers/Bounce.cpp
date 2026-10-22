#include <XBase/Bounce.h>

#include "../backends/BounceBackend.h"

namespace XBase::Bounce {

bool SetSettings(const Settings& settings) {
    return Detail::BounceBackend::SetSettings(settings);
}

Settings GetSettings() {
    return Detail::BounceBackend::GetSettings();
}

void Init() {
    Detail::BounceBackend::Init();
}

void NotifyGameInit() {
    Detail::BounceBackend::NotifyGameInit();
}

void Process() {
    Detail::BounceBackend::Process();
}

void Shutdown() {
    Detail::BounceBackend::Shutdown();
}

} // namespace XBase::Bounce
