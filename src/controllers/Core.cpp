#include <XBase/Core.h>
#include <XBase/Player.h>

#include "CoreLifecycle.h"

namespace XBase::Core {
namespace {

bool g_gameInitialized = false;
DomainMask g_requestedDomains = 0;
DomainMask g_activeDomains = 0;

} // namespace

void Init(DomainMask enabledDomains) {
    Detail::SetEnabledDomains(g_requestedDomains, g_activeDomains, g_gameInitialized, enabledDomains);
}

void Shutdown() {
    Detail::Shutdown(g_requestedDomains, g_activeDomains, g_gameInitialized);
}

void Process() {
    Detail::Process(g_activeDomains, g_gameInitialized, IsWorldReady());
}

void SetEnabledDomains(DomainMask enabledDomains) {
    Detail::SetEnabledDomains(g_requestedDomains, g_activeDomains, g_gameInitialized, enabledDomains);
}

DomainMask GetEnabledDomains() {
    return g_activeDomains;
}

bool IsDomainEnabled(Domain domain) {
    return Detail::IsEnabled(g_activeDomains, domain);
}

bool IsWorldReady() {
    return Player::IsAvailable();
}

void NotifyGameInit() {
    Detail::NotifyGameInit(g_activeDomains, g_gameInitialized);
}

} // namespace XBase::Core
