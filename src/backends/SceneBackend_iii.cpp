#include "SceneBackend.h"

#include "CCutsceneMgr.h"
#include "CPlayerPed.h"
#include "CTheScripts.h"
#include "CUserDisplay.h"
#include "extensions/ScriptCommands.h"
#include "plugin.h"

namespace XBase::Detail::SceneBackend {

namespace {
int s_lastMissionId = 0;

// 任务脚本只能在外界、无过场、无进行中任务时载入，
// 否则会在地图尚未卸载或脚本栈未归还时启动，转场必崩。
bool CanStartMission() {
    CPlayerPed* player = FindPlayerPed();
    if (!player) return false;
    if (CTheScripts::OnAMissionFlag != 0) return false;
    if (CTheScripts::bAlreadyRunningAMissionScript) return false;
    // III 没有 VC 的 currArea，室内判定只能依赖过场与任务脚本状态
    return !CCutsceneMgr::ms_running && !CCutsceneMgr::ms_cutsceneProcessing;
}
}

bool UseMobilePhone(int) { return false; }

const char* GetMissionStatus() {
    return CTheScripts::OnAMissionFlag != 0 ? "On Mission" : "No Mission";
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
    if (!FindPlayerPed() || CTheScripts::OnAMissionFlag == 0) return false;
    if (s_lastMissionId > 0) {
        plugin::Command<plugin::Commands::REGISTER_MISSION_PASSED>(s_lastMissionId);
    }
    plugin::Command<plugin::Commands::PLAY_MISSION_PASSED_TUNE>();
    // III 的 00D8 才真正清掉任务标记并归还任务脚本，
    // 只发 0318 只会登记统计，任务状态仍停在 On Mission。
    plugin::Command<plugin::Commands::MISSION_HAS_FINISHED>();
    s_lastMissionId = 0;
    return CTheScripts::OnAMissionFlag == 0;
}

bool SetMissionTimerFrozen(bool frozen) {
    CUserDisplay::OnscnTimer.m_bDisabled = frozen;
    return true;
}

bool IsMissionTimerFrozen() {
    return CUserDisplay::OnscnTimer.m_bDisabled;
}

} // namespace XBase::Detail::SceneBackend
