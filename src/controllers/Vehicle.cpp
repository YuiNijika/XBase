#include <XBase/Vehicle.h>
#include <XBase/Core.h>
#include "plugin.h"
#include "CPlayerPed.h"
#include "CVehicle.h"
#include "CPools.h"
#include "CStreaming.h"
#include "CModelInfo.h"
#include "CRadar.h"
#include "CMenuManager.h"
#include "extensions/ScriptCommands.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <vector>
#include <windows.h>

namespace {

bool IsVehicleInPool(CVehicle* vehicle) {
    if (!vehicle) return false;
    for (CVehicle* v : CPools::ms_pVehiclePool) {
        if (v == vehicle) return true;
    }
    return false;
}

bool IsPlayerUsingVehicle(CVehicle* vehicle) {
    if (!vehicle || !IsVehicleInPool(vehicle)) return false;
    CPlayerPed* player = FindPlayerPed();
    if (!player) return false;
    return player->m_pVehicle == vehicle;
}

bool DeleteVehicle(CVehicle* vehicle) {
    if (!IsVehicleInPool(vehicle) || IsPlayerUsingVehicle(vehicle)) return false;
    const int handle = CPools::GetVehicleRef(vehicle);
    if (handle == 0) return false;
    plugin::Command<plugin::Commands::MARK_CAR_AS_NO_LONGER_NEEDED>(handle);
    plugin::Command<plugin::Commands::DELETE_CAR>(handle);
    return true;
}

void MarkNoLongerNeeded(CVehicle* vehicle) {
    if (!IsVehicleInPool(vehicle) || IsPlayerUsingVehicle(vehicle)) return;
    const int handle = CPools::GetVehicleRef(vehicle);
    if (handle == 0) return;
    plugin::Command<plugin::Commands::MARK_CAR_AS_NO_LONGER_NEEDED>(handle);
}

bool IsValidVehicleModel(unsigned int modelId) {
    const int model = static_cast<int>(modelId);
    return CModelInfo::IsVehicleModel(model) && !CModelInfo::IsTrailerModel(model);
}

bool IsAircraftModel(int model) {
    return CModelInfo::IsHeliModel(model) || CModelInfo::IsPlaneModel(model);
}

bool IsSpawnPositionClear(const CVector& pos) {
    for (CVehicle* v : CPools::ms_pVehiclePool) {
        if (!v) continue;
        const CVector other = v->GetPosition();
        const float dx = other.x - pos.x;
        const float dy = other.y - pos.y;
        const float dz = other.z - pos.z;
        if (dx * dx + dy * dy + dz * dz < 64.0f) return false;
    }
    return !plugin::Command<plugin::Commands::IS_POINT_OBSCURED_BY_A_MISSION_ENTITY>(
        pos.x - 3.0f, pos.y - 3.0f, pos.z - 1.0f,
        pos.x + 3.0f, pos.y + 3.0f, pos.z + 3.0f);
}

CVector FindSideSpawnPosition(CPlayerPed* player, const CVector& origin) {
    if (!player) return origin;

    const float heading = player->GetHeading() * 0.01745329252f;
    const float forwardX = std::sin(heading);
    const float forwardY = std::cos(heading);
    const float rightX = forwardY;
    const float rightY = -forwardX;

    const float offsets[][2] = {
        { 8.0f, 2.0f },
        { -8.0f, 2.0f },
        { 10.0f, -2.0f },
        { -10.0f, -2.0f },
        { 0.0f, 12.0f },
        { 0.0f, -12.0f },
        { 14.0f, 0.0f },
        { -14.0f, 0.0f }
    };

    for (const auto& offset : offsets) {
        CVector candidate(
            origin.x + rightX * offset[0] + forwardX * offset[1],
            origin.y + rightY * offset[0] + forwardY * offset[1],
            origin.z + 3.0f
        );

        float groundZ = candidate.z;
        if (plugin::Command<plugin::Commands::GET_GROUND_Z_FOR_3D_COORD>(candidate.x, candidate.y, candidate.z + 20.0f, &groundZ)) {
            candidate.z = groundZ + 1.0f;
        }

        if (IsSpawnPositionClear(candidate)) {
            return candidate;
        }
    }

    return CVector(origin.x + rightX * 14.0f, origin.y + rightY * 14.0f, origin.z + 1.0f);
}

} // namespace

namespace XBase::Vehicle {

void SetProofState(const Types::ProofState& state);
void Unflip();
void SetHeavy(bool enable);
void SetWatertight(bool enable);

namespace {
    bool s_disableParticles = false;
    CVehicle* s_particleVehicle = nullptr;
    bool s_savedDisableParticles = false;
    bool s_hasSavedDisableParticles = false;
    float s_speedLock = 0.0f;
    float s_targetSpeed = 0.0f;
    RuntimeOptions s_runtimeOptions;
    SpawnPolicy s_spawnPolicy;
    CVehicle* s_trackedVehicle = nullptr;
    bool s_autoDriveEnabled = false;
    float s_autoDriveSpeed = 35.0f;
    CVector s_autoDriveTarget;
    bool s_hasAutoDriveTarget = false;
    DWORD s_spawnWindowStart = 0;
    unsigned int s_spawnWindowCount = 0;
    bool s_spawnInProgress = false;
    std::deque<VehicleEvent> s_events;

    void PushEvent(VehicleEventType type, SpawnFailureReason reason, unsigned int modelId) {
        if (s_events.size() >= 32) s_events.pop_front();
        s_events.push_back({type, reason, modelId});
    }

    void ResetSpawnSession() {
        s_trackedVehicle = nullptr;
        s_spawnWindowStart = 0;
        s_spawnWindowCount = 0;
        s_spawnInProgress = false;
        s_events.clear();
    }

    Types::ProofState ReadProofState(CVehicle* vehicle) {
        Types::ProofState state;
        if (!vehicle) return state;
        state.bullet = vehicle->bBulletProof;
        state.collision = vehicle->bCollisionProof;
        state.explosion = vehicle->bExplosionProof;
        state.fire = vehicle->bFireProof;
        state.melee = vehicle->bMeleeProof;
#if defined(GTAVC)
        state.nonPlayer = vehicle->bImmuneToNonPlayerDamage;
#elif defined(GTA3)
        state.nonPlayer = vehicle->bOnlyDamagedByPlayer;
#elif defined(GTASA)
        state.nonPlayer = vehicle->bInvulnerable;
#endif
        return state;
    }

    void WriteProofState(CVehicle* vehicle, const Types::ProofState& state) {
        if (!vehicle) return;
        vehicle->bBulletProof = state.bullet;
        vehicle->bCollisionProof = state.collision;
        vehicle->bExplosionProof = state.explosion;
        vehicle->bFireProof = state.fire;
        vehicle->bMeleeProof = state.melee;
#if defined(GTAVC)
        vehicle->bImmuneToNonPlayerDamage = state.nonPlayer;
#elif defined(GTA3)
        vehicle->bOnlyDamagedByPlayer = state.nonPlayer;
#elif defined(GTASA)
        vehicle->bInvulnerable = state.nonPlayer;
#endif
    }

    struct TrackedVehicleState {
        CVehicle* vehicle = nullptr;
        Types::ProofState proofs;
        bool proofsApplied = false;
        bool heavyApplied = false;
        bool watertightApplied = false;
    };

    std::vector<TrackedVehicleState> s_trackedVehicles;

    TrackedVehicleState* FindTrackedVehicle(CVehicle* vehicle) {
        for (TrackedVehicleState& tracked : s_trackedVehicles) {
            if (tracked.vehicle == vehicle) return &tracked;
        }
        return nullptr;
    }

    TrackedVehicleState& EnsureTrackedVehicle(CVehicle* vehicle) {
        if (TrackedVehicleState* tracked = FindTrackedVehicle(vehicle)) return *tracked;
        TrackedVehicleState tracked;
        tracked.vehicle = vehicle;
        tracked.proofs = ReadProofState(vehicle);
        s_trackedVehicles.push_back(tracked);
        return s_trackedVehicles.back();
    }

    void RestoreTrackedVehicle(TrackedVehicleState& tracked) {
        if (!tracked.vehicle || !IsVehicleInPool(tracked.vehicle)) return;
        if (tracked.proofsApplied) WriteProofState(tracked.vehicle, tracked.proofs);
        if (tracked.heavyApplied) {
            plugin::Command<plugin::Commands::SET_CAR_HEAVY>(
                CPools::GetVehicleRef(tracked.vehicle), false);
        }
        if (tracked.watertightApplied) {
            plugin::Command<plugin::Commands::SET_CAR_WATERTIGHT>(
                CPools::GetVehicleRef(tracked.vehicle), false);
        }
    }

    void RestoreAllTrackedVehicles() {
        for (TrackedVehicleState& tracked : s_trackedVehicles) {
            RestoreTrackedVehicle(tracked);
        }
        s_trackedVehicles.clear();
    }

    void RestoreOtherVehicles(CVehicle* keep) {
        for (auto it = s_trackedVehicles.begin(); it != s_trackedVehicles.end();) {
            if (it->vehicle == keep) {
                ++it;
                continue;
            }
            RestoreTrackedVehicle(*it);
            it = s_trackedVehicles.erase(it);
        }
    }

    void RestoreDisableParticles() {
        if (s_hasSavedDisableParticles && s_particleVehicle && IsVehicleInPool(s_particleVehicle)) {
            s_particleVehicle->bDisableParticles = s_savedDisableParticles;
        }
        s_particleVehicle = nullptr;
        s_savedDisableParticles = false;
        s_hasSavedDisableParticles = false;
    }

    void ApplyDisableParticles(CVehicle* vehicle) {
        if (!s_disableParticles || !vehicle) {
            RestoreDisableParticles();
            return;
        }
        if (!s_hasSavedDisableParticles || s_particleVehicle != vehicle) {
            RestoreDisableParticles();
            s_particleVehicle = vehicle;
            s_savedDisableParticles = vehicle->bDisableParticles;
            s_hasSavedDisableParticles = true;
        }
        vehicle->bDisableParticles = true;
    }

    void ApplyAutoDriveSpeed(int handle, bool boat) {
        if (boat) {
            plugin::Command<plugin::Commands::SET_BOAT_CRUISE_SPEED>(handle, s_autoDriveSpeed);
        } else {
            plugin::Command<plugin::Commands::SET_CAR_CRUISE_SPEED>(handle, s_autoDriveSpeed);
        }
    }

    void ProcessAutoDrive(CVehicle* vehicle) {
        static CVehicle* s_lastVehicle = nullptr;
        static CVector s_lastTarget;
        static float s_lastSpeed = 0.0f;
        static bool s_taskIssued = false;

        if (!vehicle || !s_autoDriveEnabled || !s_hasAutoDriveTarget) {
            s_lastVehicle = nullptr;
            s_taskIssued = false;
            return;
        }

        const bool targetChanged = s_lastTarget.x != s_autoDriveTarget.x ||
            s_lastTarget.y != s_autoDriveTarget.y ||
            s_lastTarget.z != s_autoDriveTarget.z;
        if (s_taskIssued && s_lastVehicle == vehicle && !targetChanged) {
            // 巡航速度可以随时改写 不必重新下发行驶任务
            if (s_lastSpeed != s_autoDriveSpeed) {
                ApplyAutoDriveSpeed(CPools::GetVehicleRef(vehicle), CModelInfo::IsBoatModel(vehicle->m_nModelIndex));
                s_lastSpeed = s_autoDriveSpeed;
            }
            return;
        }

        const int handle = CPools::GetVehicleRef(vehicle);
        if (handle <= 0) {
            s_taskIssued = false;
            return;
        }

        const int model = vehicle->m_nModelIndex;
        if (CModelInfo::IsBoatModel(model)) {
            plugin::Command<plugin::Commands::BOAT_GOTO_COORDS>(handle, s_autoDriveTarget.x, s_autoDriveTarget.y, s_autoDriveTarget.z);
        } else if (CModelInfo::IsPlaneModel(model)) {
            CVector position = vehicle->GetPosition();
            if (position.z < 250.0f) {
                position.z = 300.0f;
                vehicle->SetPosn(position);
            }
            plugin::Command<plugin::Commands::PLANE_GOTO_COORDS>(handle, s_autoDriveTarget.x, s_autoDriveTarget.y, 300.0f, 30, 200);
        } else if (CModelInfo::IsHeliModel(model)) {
            CVector position = vehicle->GetPosition();
            if (position.z < 150.0f) {
                position.z = 200.0f;
                vehicle->SetPosn(position);
            }
            plugin::Command<plugin::Commands::HELI_GOTO_COORDS>(handle, s_autoDriveTarget.x, s_autoDriveTarget.y, 200.0f, 30, 200);
        } else if (!CModelInfo::IsTrainModel(model)) {
            plugin::Command<plugin::Commands::CAR_GOTO_COORDINATES>(handle, s_autoDriveTarget.x, s_autoDriveTarget.y, s_autoDriveTarget.z);
        } else {
            s_taskIssued = false;
            return;
        }

        ApplyAutoDriveSpeed(handle, CModelInfo::IsBoatModel(model));
        s_lastVehicle = vehicle;
        s_lastTarget = s_autoDriveTarget;
        s_lastSpeed = s_autoDriveSpeed;
        s_taskIssued = true;
    }

    void ProcessRuntimeOptions(CVehicle* vehicle) {
        if (!vehicle) {
            RestoreAllTrackedVehicles();
            return;
        }

        // 换车时先还原上一辆，避免无伤、加重、防水残留在所有坐过的载具上
        RestoreOtherVehicles(vehicle);

        if (!s_runtimeOptions.noDamage && !s_runtimeOptions.heavy && !s_runtimeOptions.watertight) {
            RestoreAllTrackedVehicles();
        } else {
            TrackedVehicleState& tracked = EnsureTrackedVehicle(vehicle);

            if (s_runtimeOptions.noDamage) {
                Types::ProofState proofs;
                proofs.bullet = true;
                proofs.collision = true;
                proofs.explosion = true;
                proofs.fire = true;
                proofs.melee = true;
                proofs.nonPlayer = true;
                WriteProofState(vehicle, proofs);
                tracked.proofsApplied = true;
            } else if (tracked.proofsApplied) {
                WriteProofState(vehicle, tracked.proofs);
                tracked.proofsApplied = false;
            }

            if (s_runtimeOptions.heavy) {
                plugin::Command<plugin::Commands::SET_CAR_HEAVY>(
                    CPools::GetVehicleRef(vehicle), true);
                tracked.heavyApplied = true;
            } else if (tracked.heavyApplied) {
                plugin::Command<plugin::Commands::SET_CAR_HEAVY>(
                    CPools::GetVehicleRef(vehicle), false);
                tracked.heavyApplied = false;
            }

            if (s_runtimeOptions.watertight) {
                plugin::Command<plugin::Commands::SET_CAR_WATERTIGHT>(
                    CPools::GetVehicleRef(vehicle), true);
                tracked.watertightApplied = true;
            } else if (tracked.watertightApplied) {
                plugin::Command<plugin::Commands::SET_CAR_WATERTIGHT>(
                    CPools::GetVehicleRef(vehicle), false);
                tracked.watertightApplied = false;
            }

            if (!tracked.proofsApplied && !tracked.heavyApplied && !tracked.watertightApplied) {
                s_trackedVehicles.erase(
                    std::remove_if(
                        s_trackedVehicles.begin(),
                        s_trackedVehicles.end(),
                        [vehicle](const TrackedVehicleState& item) {
                            return item.vehicle == vehicle;
                        }),
                    s_trackedVehicles.end());
            }
        }

        if (s_runtimeOptions.autoUnflip && vehicle->IsUpsideDown()) {
            Unflip();
        }
        if (s_runtimeOptions.speedLock) {
            float speed = vehicle->m_vecMoveSpeed.Magnitude();
            if (speed > s_runtimeOptions.speed) {
                vehicle->m_vecMoveSpeed *= s_runtimeOptions.speed / speed;
            }
        }
    }
}

static CVehicle* GetCurrentObject() {
    CPlayerPed* player = FindPlayerPed();
    if (!player) return nullptr;
    const int hplayer = CPools::GetPedRef(player);
    if (!plugin::Command<plugin::Commands::IS_CHAR_IN_ANY_CAR>(hplayer)) return nullptr;
    CVehicle* vehicle = player->m_pVehicle;
    return IsVehicleInPool(vehicle) ? vehicle : nullptr;
}

VehicleId GetCurrentId() {
    CVehicle* vehicle = GetCurrentObject();
    const int ref = vehicle ? CPools::GetVehicleRef(vehicle) : -1;
    return VehicleId{ref >= 0 ? static_cast<std::uint32_t>(ref) + 1u : 0u};
}
VehicleSnapshot GetSnapshot() {
    VehicleSnapshot snapshot;
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return snapshot;

    snapshot.id = GetCurrentId();
    snapshot.modelId = static_cast<unsigned int>(vehicle->m_nModelIndex);
    snapshot.health = vehicle->m_fHealth;
    snapshot.colors = GetColors();
    snapshot.lights = GetLights();
    snapshot.locked = GetLocked();
    snapshot.visible = GetVisible();
    snapshot.proofs = GetProofState();
    return snapshot;
}

void SetRuntimeOptions(const RuntimeOptions& options) {
    s_runtimeOptions = options;
    s_speedLock = options.speedLock ? options.speed : 0.0f;
}

void SetSpawnPolicy(const SpawnPolicy& policy) {
    s_spawnPolicy = policy;
}

SpawnPolicy GetSpawnPolicy() {
    return s_spawnPolicy;
}

SpawnResult SpawnEx(unsigned int modelId, const SpawnOptions& options) {
    SpawnResult result;
    if (!IsValidVehicleModel(modelId)) {
        result.failure = SpawnFailureReason::InvalidModel;
        PushEvent(VehicleEventType::SpawnRejected, result.failure, modelId);
        return result;
    }
    if (s_spawnInProgress) {
        result.failure = SpawnFailureReason::SpawnInProgress;
        PushEvent(VehicleEventType::SpawnRejected, result.failure, modelId);
        return result;
    }
    const DWORD now = GetTickCount();
    if (s_spawnPolicy.windowMs == 0 || s_spawnPolicy.maxSpawns == 0 ||
        (s_spawnWindowStart != 0 && now - s_spawnWindowStart < s_spawnPolicy.windowMs &&
         s_spawnWindowCount >= s_spawnPolicy.maxSpawns)) {
        result.failure = SpawnFailureReason::RateLimited;
        PushEvent(VehicleEventType::SpawnRejected, result.failure, modelId);
        return result;
    }
    if (s_spawnWindowStart == 0 || now - s_spawnWindowStart >= s_spawnPolicy.windowMs) {
        s_spawnWindowStart = now;
        s_spawnWindowCount = 0;
    }
    ++s_spawnWindowCount;
    s_spawnInProgress = true;
    const bool spawned = Spawn(modelId, options);
    s_spawnInProgress = false;
    if (!spawned) {
        result.failure = SpawnFailureReason::BackendRejected;
        PushEvent(VehicleEventType::SpawnRejected, result.failure, modelId);
        return result;
    }
    result.success = true;
    CVehicle* current = GetCurrentObject();
    const int ref = current ? CPools::GetVehicleRef(current) : -1;
    result.vehicle = VehicleId{ref >= 0 ? static_cast<std::uint32_t>(ref) + 1u : 0u};
    if (options.asDriver && current) {
        if (options.cleanupPrevious && s_trackedVehicle && s_trackedVehicle != current &&
            IsVehicleInPool(s_trackedVehicle)) {
            MarkNoLongerNeeded(s_trackedVehicle);
            PushEvent(VehicleEventType::PreviousVehicleCleaned, SpawnFailureReason::None, modelId);
        }
        s_trackedVehicle = current;
    }
    PushEvent(VehicleEventType::Spawned, SpawnFailureReason::None, modelId);
    return result;
}

bool PollEvent(VehicleEvent& event) {
    if (s_events.empty()) return false;
    event = s_events.front();
    s_events.pop_front();
    return true;
}

void NotifyGameInit() {
    RestoreAllTrackedVehicles();
    RestoreDisableParticles();
    ResetSpawnSession();
}

void Shutdown() {
    RestoreAllTrackedVehicles();
    RestoreDisableParticles();
    ResetSpawnSession();
    s_autoDriveEnabled = false;
    s_autoDriveSpeed = 35.0f;
    s_hasAutoDriveTarget = false;
    s_autoDriveTarget = CVector(0.0f, 0.0f, 0.0f);
    s_spawnPolicy = SpawnPolicy{};
    s_disableParticles = false;
    s_runtimeOptions = RuntimeOptions{};
    s_speedLock = 0.0f;
    s_targetSpeed = 0.0f;
}

void Process() {
    if (!Core::IsWorldReady()) return;
    CVehicle* vehicle = GetCurrentObject();
    ProcessRuntimeOptions(vehicle);
    ProcessAutoDrive(vehicle);
    ApplyDisableParticles(vehicle);

    if (vehicle) {
        if (s_speedLock > 0.0f) {
            float speed = vehicle->m_vecMoveSpeed.Magnitude();
            if (speed > s_speedLock) {
                vehicle->m_vecMoveSpeed *= s_speedLock / speed;
            }
        }

        if (s_targetSpeed > 0.0f) {
            CVector forward = vehicle->GetForward();
            CVector targetVel = forward * s_targetSpeed;
            vehicle->m_vecMoveSpeed = targetVel;
        }
    }
}

void Repair() {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    vehicle->Fix();
    vehicle->m_fHealth = 1000.0f;
}

void Start() {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    CPlayerPed* player = FindPlayerPed();
    if (!player || player->m_pVehicle != vehicle) return;
    const CVector forward = vehicle->GetForward();
    vehicle->m_vecMoveSpeed = CVector(forward.x * 0.8f, forward.y * 0.8f, forward.z * 0.8f);
}

void Stop() {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    vehicle->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
    vehicle->m_vecTurnSpeed = CVector(0.0f, 0.0f, 0.0f);
}

void SetEngine(bool enable) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    vehicle->bEngineBroken = !enable;
    vehicle->bEngineOn = enable;
}

void Unflip() {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle || !vehicle->IsUpsideDown()) return;
    const int handle = CPools::GetVehicleRef(vehicle);
    float roll = 0.0f;
    plugin::Command<plugin::Commands::GET_CAR_ROLL>(handle, &roll);
    roll += 180.0f;
    plugin::Command<plugin::Commands::SET_CAR_ROLL>(handle, roll);
    plugin::Command<plugin::Commands::SET_CAR_ROLL>(handle, roll);
    Stop();
}

void SetHeavy(bool enable) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    plugin::Command<plugin::Commands::SET_CAR_HEAVY>(CPools::GetVehicleRef(vehicle), enable);
}

void SetWatertight(bool enable) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    plugin::Command<plugin::Commands::SET_CAR_WATERTIGHT>(CPools::GetVehicleRef(vehicle), enable);
}

float GetHealth() {
    CVehicle* vehicle = GetCurrentObject();
    return vehicle ? vehicle->m_fHealth : 0.0f;
}

void SetHealth(float health) {
    CVehicle* vehicle = GetCurrentObject();
    if (vehicle) vehicle->m_fHealth = health;
}

bool GetLights() {
    CVehicle* vehicle = GetCurrentObject();
    return vehicle ? vehicle->bLightsOn : false;
}

void SetLights(bool enable) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    vehicle->bLightsOn = enable;
    vehicle->m_nOverrideLights = enable ? 2 : 1;
}

bool GetLocked() {
    CVehicle* vehicle = GetCurrentObject();
    return vehicle ? vehicle->m_eDoorLock == DOORLOCK_LOCKED_PLAYER_INSIDE : false;
}

void SetLocked(bool enable) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    vehicle->m_eDoorLock = enable ? DOORLOCK_LOCKED_PLAYER_INSIDE : DOORLOCK_UNLOCKED;
}

Types::ProofState GetProofState() {
    return ReadProofState(GetCurrentObject());
}

void SetProofState(const Types::ProofState& state) {
    WriteProofState(GetCurrentObject(), state);
}

bool GetVisible() {
    CVehicle* vehicle = GetCurrentObject();
    return vehicle ? vehicle->bIsVisible : false;
}

void SetVisible(bool enable) {
    CVehicle* vehicle = GetCurrentObject();
    if (vehicle) vehicle->bIsVisible = enable;
}

bool TryGetAlwaysSkidMarks(bool& value) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return false;
    value = vehicle->bAlwaysSkidMarks;
    return true;
}

bool SetAlwaysSkidMarks(bool enable) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return false;
    vehicle->bAlwaysSkidMarks = enable;
    return true;
}

bool TryGetDriverTargetable(bool& value) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return false;
    value = vehicle->bVehicleCanBeTargetted;
    return true;
}

bool SetDriverTargetable(bool enable) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return false;
    vehicle->bVehicleCanBeTargetted = enable;
    return true;
}

bool TryGetHeatSeekingTargetable(bool& value) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return false;
    value = vehicle->bVehicleCanBeTargettedByHS;
    return true;
}

bool SetHeatSeekingTargetable(bool enable) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return false;
    vehicle->bVehicleCanBeTargettedByHS = enable;
    return true;
}

bool TryGetPetrolTankWeakPoint(bool& value) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return false;
    value = vehicle->bPetrolTankIsWeakPoint;
    return true;
}

bool SetPetrolTankWeakPoint(bool enable) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return false;
    vehicle->bPetrolTankIsWeakPoint = enable;
    return true;
}

bool TryGetSirenOrAlarm(bool& value) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return false;
    value = vehicle->bSirenOrAlarm;
    return true;
}

bool SetSirenOrAlarm(bool enable) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return false;
    vehicle->bSirenOrAlarm = enable;
    return true;
}

bool TryGetTakeLessDamage(bool& value) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return false;
    value = vehicle->bTakeLessDamage;
    return true;
}

bool SetTakeLessDamage(bool enable) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return false;
    vehicle->bTakeLessDamage = enable;
    return true;
}

Colors GetColors() {
    Colors colors;
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return colors;
    colors.primary = vehicle->m_nPrimaryColor;
    colors.secondary = vehicle->m_nSecondaryColor;
    colors.tertiary = vehicle->m_nTertiaryColor;
    colors.quaternary = vehicle->m_nQuaternaryColor;
    return colors;
}

void SetColors(const Colors& colors) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    vehicle->m_nPrimaryColor = static_cast<unsigned char>(colors.primary);
    vehicle->m_nSecondaryColor = static_cast<unsigned char>(colors.secondary);
    vehicle->m_nTertiaryColor = static_cast<unsigned char>(colors.tertiary);
    vehicle->m_nQuaternaryColor = static_cast<unsigned char>(colors.quaternary);
    plugin::Command<plugin::Commands::CHANGE_CAR_COLOUR>(
        CPools::GetVehicleRef(vehicle), vehicle->m_nPrimaryColor, vehicle->m_nSecondaryColor);
}

int GetPrimaryColor() {
    CVehicle* vehicle = GetCurrentObject();
    return vehicle ? vehicle->m_nPrimaryColor : 0;
}

int GetSecondaryColor() {
    CVehicle* vehicle = GetCurrentObject();
    return vehicle ? vehicle->m_nSecondaryColor : 0;
}

void SetPrimaryColor(int color) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    vehicle->m_nPrimaryColor = static_cast<unsigned char>(color);
    int hveh = CPools::GetVehicleRef(vehicle);
    plugin::Command<plugin::Commands::CHANGE_CAR_COLOUR>(hveh, vehicle->m_nPrimaryColor, vehicle->m_nSecondaryColor);
}

void SetSecondaryColor(int color) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    vehicle->m_nSecondaryColor = static_cast<unsigned char>(color);
    int hveh = CPools::GetVehicleRef(vehicle);
    plugin::Command<plugin::Commands::CHANGE_CAR_COLOUR>(hveh, vehicle->m_nPrimaryColor, vehicle->m_nSecondaryColor);
}

int GetPaintjob() {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return -1;
    int result = -1;
    int hveh = CPools::GetVehicleRef(vehicle);
    plugin::Command<plugin::Commands::GET_CURRENT_VEHICLE_PAINTJOB>(hveh, &result);
    return result;
}

bool SetPaintjob(int paintjob) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return false;
    int hveh = CPools::GetVehicleRef(vehicle);
    plugin::Command<plugin::Commands::GIVE_VEHICLE_PAINTJOB>(hveh, paintjob);
    return true;
}

void AddUpgrade(unsigned int modelId) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    const int model = static_cast<int>(modelId);
    CStreaming::RequestModel(model, PRIORITY_REQUEST);
    CStreaming::LoadAllRequestedModels(false);
    vehicle->AddVehicleUpgrade(model);
    plugin::Command<plugin::Commands::MARK_MODEL_AS_NO_LONGER_NEEDED>(model);
}

void RemoveUpgrade(unsigned int modelId) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    vehicle->RemoveVehicleUpgrade(static_cast<int>(modelId));
}

void RemoveAllUpgrades() {
    CVehicle* vehicle = GetCurrentObject();
    if (vehicle) vehicle->RemoveAllUpgrades();
}

int GetUpgrade(int slot) {
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle || slot < 0 || slot >= 15) return -1;
    return vehicle->m_anUpgrades[slot];
}

void OpenDoor(int doorIndex) {
    if (!Core::IsWorldReady()) return;
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    int hveh = CPools::GetVehicleRef(vehicle);
    plugin::Command<plugin::Commands::OPEN_CAR_DOOR>(hveh, doorIndex);
}

void PopDoor(int doorIndex) {
    if (!Core::IsWorldReady()) return;
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    int hveh = CPools::GetVehicleRef(vehicle);
    plugin::Command<plugin::Commands::POP_CAR_DOOR>(hveh, doorIndex, false);
}

void WarpToSeat(int seatIndex) {
    if (!Core::IsWorldReady()) return;
    CPlayerPed* player = FindPlayerPed();
    if (!player) return;
    CVehicle* vehicle = GetCurrentObject();
    if (!vehicle) return;
    int hveh = CPools::GetVehicleRef(vehicle);
    int hplayer = CPools::GetPedRef(player);
    if (seatIndex == 0) {
        plugin::Command<plugin::Commands::WARP_CHAR_INTO_CAR>(hplayer, hveh);
    } else {
        plugin::Command<plugin::Commands::WARP_CHAR_INTO_CAR_AS_PASSENGER>(hplayer, hveh, seatIndex);
    }
}

bool SetAutoDriveToWaypoint(bool enable, float speed) {
    s_autoDriveSpeed = speed < 1.0f ? 1.0f : speed;
    if (!enable) {
        s_autoDriveEnabled = false;
        s_hasAutoDriveTarget = false;
        return true;
    }
    const auto index = static_cast<unsigned int>(LOWORD(FrontEndMenuManager.m_nTargetBlipIndex));
    if (index >= MAX_RADAR_TRACES || CRadar::ms_RadarTrace[index].m_nRadarSprite != RADAR_SPRITE_WAYPOINT) {
        s_autoDriveEnabled = false;
        s_hasAutoDriveTarget = false;
        return false;
    }
    const tRadarTrace& blip = CRadar::ms_RadarTrace[index];
    s_autoDriveTarget = blip.m_vecPos;
    s_autoDriveEnabled = true;
    s_hasAutoDriveTarget = true;
    return true;
}

bool SetTrafficDensity(float density) {
    *reinterpret_cast<float*>(0x8A5B20) = density;
    return true;
}

bool TryGetTrafficDensity(float& density) {
    density = *reinterpret_cast<float*>(0x8A5B20);
    return true;
}

bool TryGetDisableParticles(bool& value) {
    value = s_disableParticles;
    return true;
}

bool SetDisableParticles(bool enable) {
    s_disableParticles = enable;
    if (!enable) {
        RestoreDisableParticles();
    }
    return true;
}

void ApplySpeedLock(float speed) {
    s_speedLock = speed;
}

void ApplyTargetSpeed(float speed) {
    s_targetSpeed = speed;
}

void RestoreTargetSpeed() {
    s_targetSpeed = 0.0f;
}

void BlowUpAll() {
    CPlayerPed* player = FindPlayerPed();
    if (!player) return;
    for (CVehicle* vehicle : CPools::ms_pVehiclePool) {
        if (vehicle) vehicle->BlowUpCar(player, false);
    }
}

bool SetVehicleForwardSpeed(CVehicle* vehicle, float speed) {
    if (!vehicle) return false;
    CPlayerPed* player = FindPlayerPed();
    if (!player || player->m_pVehicle != vehicle) return false;
    const float velocity = speed / 50.0f;
    vehicle->m_vecMoveSpeed = vehicle->GetForward() * velocity;
    return true;
}

bool Spawn(unsigned int modelId, const SpawnOptions& options) {
    if (!IsValidVehicleModel(modelId)) return false;

    CPlayerPed* player = FindPlayerPed();
    if (!player) return false;

    const int model = static_cast<int>(modelId);
    const int hplayer = CPools::GetPedRef(player);
    const int interior = player->m_nAreaCode;
    CVector pos = player->GetPosition();
    float speed = 0.0f;

    CVehicle* previousVehicle = nullptr;
    int previousVehicleHandle = 0;

    if (options.asDriver && options.cleanupPrevious && plugin::Command<plugin::Commands::IS_CHAR_IN_ANY_CAR>(hplayer)) {
        previousVehicle = player->m_pVehicle;
        if (previousVehicle) {
            previousVehicleHandle = CPools::GetVehicleRef(previousVehicle);
            pos = previousVehicle->GetPosition();
            plugin::Command<plugin::Commands::GET_CAR_SPEED>(previousVehicleHandle, &speed);
            plugin::Command<plugin::Commands::WARP_CHAR_FROM_CAR_TO_COORD>(hplayer, pos.x, pos.y, pos.z);
            if (CModelInfo::IsTrainModel(previousVehicle->m_nModelIndex)) {
                plugin::Command<plugin::Commands::MARK_MISSION_TRAIN_AS_NO_LONGER_NEEDED>(previousVehicleHandle);
            } else {
                plugin::Command<plugin::Commands::MARK_CAR_AS_NO_LONGER_NEEDED>(previousVehicleHandle);
            }
        }
    } else if (!options.cleanupPrevious) {
        pos = FindSideSpawnPosition(player, pos);
    }

    if (interior == 0) {
        if (options.aircraftInAir && IsAircraftModel(model)) {
            pos.z = 400.0f;
        } else if (options.cleanupPrevious) {
            pos.z -= 5.0f;
        }
    }

    CStreaming::RequestModel(model, PRIORITY_REQUEST);
    CStreaming::LoadAllRequestedModels(false);

    int hveh = 0;
    if (options.asDriver) {
        plugin::Command<plugin::Commands::CREATE_CAR>(model, pos.x, pos.y, pos.z + (options.cleanupPrevious ? 4.0f : 1.0f), &hveh);
    } else {
        if (options.cleanupPrevious) {
            player->TransformFromObjectSpace(pos, CVector(0.0f, 10.0f, 0.0f));
        }
        plugin::Command<plugin::Commands::CREATE_CAR>(model, pos.x, pos.y, pos.z + 1.0f, &hveh);
    }
    if (hveh == 0) return false;
    plugin::Command<plugin::Commands::MARK_MODEL_AS_NO_LONGER_NEEDED>(model);

    CVehicle* spawned = reinterpret_cast<CVehicle*>(CPools::GetVehicle(hveh));
    if (!spawned) return false;

    spawned->SetHeading(player->GetHeading() + (options.asDriver ? 0.0f : 55.0f));
    spawned->m_eDoorLock = DOORLOCK_UNLOCKED;
    spawned->m_nAreaCode = interior;
    spawned->bHasBeenOwnedByPlayer = true;

    if (options.asDriver) {
        plugin::Command<plugin::Commands::WARP_CHAR_INTO_CAR>(hplayer, hveh);
        if (speed > 0.0f) SetVehicleForwardSpeed(spawned, speed);
    }

    plugin::Command<plugin::Commands::MARK_CAR_AS_NO_LONGER_NEEDED>(hveh);
    return true;
}

bool Spawn(unsigned int modelId) {
    return Spawn(modelId, SpawnOptions{});
}

} // namespace XBase::Vehicle
