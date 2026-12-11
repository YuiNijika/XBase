#include "SceneBackend.h"

#include "CCutsceneMgr.h"
#include "CGame.h"
#include "CPools.h"
#include "CPlayerPed.h"
#include "CTheScripts.h"
#include "CUserDisplay.h"
#include "eWeaponType.h"
#include "extensions/ScriptCommands.h"
#include "plugin.h"

namespace XBase::Detail::SceneBackend {

namespace {
int s_lastMissionId = 0;

bool CanStartMission() {
    CPlayerPed* player = FindPlayerPed();
    if (!player) return false;
    if (CTheScripts::IsPlayerOnAMission()) return false;
    if (CGame::currArea != 0) return false;
    return !CCutsceneMgr::ms_running;
}
}

bool UseMobilePhone(int durationMs) {
    CPlayerPed* player = FindPlayerPed();
    if (!player || durationMs <= 0) return false;

    // VC 没有 SA 的手机任务；引爆器是手持设备，其模型由 modloader 替换
    const int handle = CPools::GetPedRef(player);
    plugin::Command<plugin::Commands::GIVE_WEAPON_TO_CHAR>(
        handle, WEAPONTYPE_DETONATOR, 1);
    plugin::Command<plugin::Commands::SET_CURRENT_CHAR_WEAPON>(
        handle, WEAPONTYPE_DETONATOR);
    return true;
}

const char* GetMissionStatus() {
    return CTheScripts::IsPlayerOnAMission() ? "On Mission" : "No Mission";
}

bool FailMission() {
    s_lastMissionId = 0;
    plugin::Command<plugin::Commands::FAIL_CURRENT_MISSION>();
    return true;
}

bool StartMission(int missionId) {
    if (missionId < 0) return false;
    if (!CanStartMission()) return false;
    CPlayerPed* player = FindPlayerPed();
    player->SetWantedLevel(0);
    s_lastMissionId = missionId;
    plugin::Command<plugin::Commands::LOAD_AND_LAUNCH_MISSION_INTERNAL>(missionId);
    return true;
}

bool PassMission() {
    if (!FindPlayerPed() || !CTheScripts::IsPlayerOnAMission()) return false;
    if (s_lastMissionId > 0) {
        plugin::Command<plugin::Commands::REGISTER_MISSION_PASSED>(s_lastMissionId);
    }
    plugin::Command<plugin::Commands::PLAY_MISSION_PASSED_TUNE>();
    // VC 同样需要 00D8 结束当前任务，否则只登记统计不会退出任务状态
    plugin::Command<plugin::Commands::MISSION_HAS_FINISHED>();
    s_lastMissionId = 0;
    return !CTheScripts::IsPlayerOnAMission();
}

bool SetMissionTimerFrozen(bool frozen) {
    CUserDisplay::OnscnTimer.m_bTimerFeezed = frozen;
    return true;
}

bool IsMissionTimerFrozen() {
    return CUserDisplay::OnscnTimer.m_bTimerFeezed;
}

} // namespace XBase::Detail::SceneBackend
