#pragma once

#include <XBase/Scene.h>

namespace XBase::Detail::SceneBackend {

const char* GetMissionStatus();
bool FailMission();
bool StartMission(int missionId);
bool PassMission();
bool SetMissionTimerFrozen(bool frozen);
bool IsMissionTimerFrozen();

} // namespace XBase::Detail::SceneBackend
