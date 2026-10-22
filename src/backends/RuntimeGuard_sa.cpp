#include "RuntimeGuard.h"

#include <XBase/Core.h>
#include <XBase/Hooks.h>

#include "common.h"
#include "CCamera.h"
#include "CCutsceneMgr.h"
#include "CPad.h"
#include "CPed.h"
#include "CPlayerPed.h"
#include "CPools.h"
#include "CTimer.h"
#include "ePedState.h"

namespace XBase::Detail::RuntimeGuard {
namespace {

constexpr unsigned int kResumeDelayMs = 750;

unsigned int s_lastUnsafeTick = 0;
unsigned int s_lastMenuUnsafeTick = 0;

bool IsUnsafeWorldState(bool allowMenuInput) {
    if (!Core::IsWorldReady()) return true;
    if (CCutsceneMgr::ms_running || CCutsceneMgr::ms_cutsceneProcessing) return true;
    if (CCutsceneMgr::ms_numCutsceneObjs > 0) return true;
    if (TheCamera.m_bWideScreenOn || TheCamera.m_bStartingSpline) return true;
    if (!TheCamera.m_pRwCamera) return true;

    CPad* pad = CPad::GetPad(0);
    if (!pad) return true;
    const bool menuBlocked = allowMenuInput && Hooks::IsMenuVisible()
        && pad->DisablePlayerControls == 1;
    if (pad->DisablePlayerControls != 0 && !menuBlocked) return true;

    if (!CPools::ms_pPedPool) return true;
    CPlayerPed* player = FindPlayerPed();
    if (!player) return true;
    if (player->m_fHealth <= 0.0f) return true;
    if (player->m_ePedState == PEDSTATE_DIE
        || player->m_ePedState == PEDSTATE_DEAD
        || player->m_ePedState == PEDSTATE_DIE_BY_STEALTH) return true;
    return false;
}

} // namespace

bool Init() {
    s_lastUnsafeTick = 0;
    s_lastMenuUnsafeTick = 0;
    return true;
}

void Shutdown() {
    s_lastUnsafeTick = 0;
    s_lastMenuUnsafeTick = 0;
}

bool IsRuntimeSafe(bool allowMenuInput) {
    const unsigned int now = CTimer::m_snTimeInMilliseconds;
    unsigned int& lastUnsafeTick = allowMenuInput ? s_lastMenuUnsafeTick : s_lastUnsafeTick;
    if (IsUnsafeWorldState(allowMenuInput)) {
        lastUnsafeTick = now;
        return false;
    }
    if (lastUnsafeTick != 0 && now - lastUnsafeTick < kResumeDelayMs) return false;
    return true;
}

} // namespace XBase::Detail::RuntimeGuard
