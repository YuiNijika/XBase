#include <XBase/Runtime.h>

#if defined(XBASE_WITH_PLUGIN_SDK)
#include "GameVersion.h"
#include "plugin.h"
#elif defined(XBASE_BACKEND_VI)
#include "vi/Profile.h"
#endif

#include <windows.h>

namespace XBase::Runtime {
namespace {

bool IsSupportedGameVersion() {
#if defined(XBASE_BACKEND_VI)
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (!base) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    return Detail::VI::MatchProfile(*nt) != nullptr;
#else
    const unsigned int version = plugin::GetGameVersion();
#if defined(XBASE_BACKEND_SA)
    return version == GAME_10US_HOODLUM || version == GAME_10US_COMPACT;
#elif defined(XBASE_BACKEND_VC) || defined(XBASE_BACKEND_III)
    return version == GAME_10EN;
#else
    (void)version;
    return false;
#endif
#endif
}

bool IsOnlineRuntimeLoaded() {
#if defined(XBASE_BACKEND_SA)
    return GetModuleHandleA("SAMP.dll") != nullptr
        || GetModuleHandleA("SAMP.asi") != nullptr;
#elif defined(XBASE_BACKEND_VC)
    return GetModuleHandleA("vcmp-proxy.dll") != nullptr
        || GetModuleHandleA("vcmp-proxy.asi") != nullptr;
#else
    return false;
#endif
}

} // namespace

GameTarget GetGameTarget() {
#if defined(XBASE_BACKEND_SA)
    return GameTarget::SanAndreas;
#elif defined(XBASE_BACKEND_VC)
    return GameTarget::ViceCity;
#elif defined(XBASE_BACKEND_III)
    return GameTarget::III;
#elif defined(XBASE_BACKEND_VI)
    return GameTarget::VI;
#else
    return GameTarget::Unknown;
#endif
}

const char* GetGameKey() {
    switch (GetGameTarget()) {
    case GameTarget::SanAndreas:
        return "sa";
    case GameTarget::ViceCity:
        return "vc";
    case GameTarget::III:
        return "iii";
    case GameTarget::VI:
        return "vi";
    case GameTarget::Unknown:
    default:
        return "unknown";
    }
}

const char* GetGameName() {
    switch (GetGameTarget()) {
    case GameTarget::SanAndreas:
        return "GTA San Andreas";
    case GameTarget::ViceCity:
        return "GTA Vice City";
    case GameTarget::III:
        return "GTA III";
    case GameTarget::VI:
        return "GTA VI";
    case GameTarget::Unknown:
    default:
        return "Unknown";
    }
}

ValidationResult ValidateEnvironment() {
    const GameTarget target = GetGameTarget();
    if (target == GameTarget::Unknown || !IsSupportedGameVersion()) {
        return {
            false,
            target,
            ValidationFailure::UnsupportedGameVersion,
            "unsupported game version",
        };
    }
    if (IsOnlineRuntimeLoaded()) {
        return {
            false,
            target,
            ValidationFailure::OnlineRuntimeDetected,
            "online multiplayer runtime detected",
        };
    }
    return {true, target, ValidationFailure::None, "runtime available"};
}

} // namespace XBase::Runtime
