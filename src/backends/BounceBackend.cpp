#include "BounceBackend.h"

#include "BounceMath.h"

#include "CColModel.h"
#include "CEntity.h"
#include "CModelInfo.h"
#include "CPed.h"
#include "CTimer.h"
#include "CVehicle.h"
#include "RenderWare.h"
#include "plugin.h"
#include "rphanim.h"
#include "rwcore.h"

#include <XBase/Core.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace XBase::Detail::BounceBackend {
namespace {

struct SavedFrame {
    RwFrame* frame = nullptr;
    RwMatrix original{};
};

struct SavedBones {
    RwMatrix* matrices = nullptr;
    std::vector<RwMatrix> originals;
};

XBase::Bounce::Settings s_settings{};
double s_phase = 0.0;
bool s_initialized = false;
bool s_hooksActive = false;
std::vector<SavedFrame> s_savedFrames;
std::vector<SavedBones> s_savedBones;

bool AnyEffectEnabled() {
    return s_settings.enabled || s_settings.otherVehicles || s_settings.people;
}

bool IsPaused() {
    return CTimer::m_UserPause || CTimer::m_CodePause;
}

bool IsRenderable(const CEntity* entity) {
    if (!entity || !entity->m_pRwObject) return false;
    const int type = entity->m_pRwObject->type;
    return type == rpATOMIC || type == rpCLUMP;
}

RwFrame* RootFrame(CEntity* entity) {
    if (!IsRenderable(entity)) return nullptr;
    return static_cast<RwFrame*>(entity->m_pRwObject->parent);
}

Scale CurrentScale() {
    return GetScale(s_phase, s_settings.amplitude, s_settings.easing);
}

bool IsGroundVehicle(int vehicleClass) {
#if defined(GTASA)
    return vehicleClass == VEHICLE_AUTOMOBILE
        || vehicleClass == VEHICLE_MTRUCK
        || vehicleClass == VEHICLE_QUAD;
#elif defined(GTAVC)
 return vehicleClass == VEHICLE_AUTOMOBILE
 || vehicleClass == VEHICLE_BIKE;
#else
 return vehicleClass == VEHICLE_AUTOMOBILE;
#endif
}

bool IsVehicleEnabled(int vehicleClass) {
    return IsGroundVehicle(vehicleClass) ? s_settings.enabled : s_settings.otherVehicles;
}

bool IsPedInVehicle(const CPed* ped) {
#if defined(GTASA)
    return ped->bInVehicle;
#else
    return ped->m_bInVehicle;
#endif
}

int HierarchyNodeCount(const RpHAnimHierarchy* hierarchy) {
    if (!hierarchy) return 0;
    // All three SDK layouts start with flags and numNodes.
    return reinterpret_cast<const int*>(hierarchy)[1];
}

bool HierarchyHasLocalMatrices(const RpHAnimHierarchy* hierarchy) {
    if (!hierarchy) return true;
    return (reinterpret_cast<const int*>(hierarchy)[0] & rpHANIMHIERARCHYLOCALSPACEMATRICES) != 0;
}

RwV3d TransformPoint(const RwMatrix& matrix, float x, float y, float z) {
    return {
        matrix.pos.x + matrix.right.x * x + matrix.up.x * y + matrix.at.x * z,
        matrix.pos.y + matrix.right.y * x + matrix.up.y * y + matrix.at.y * z,
        matrix.pos.z + matrix.right.z * x + matrix.up.z * y + matrix.at.z * z,
    };
}

float GroundOffset(const CEntity* entity, const RwMatrix& basis, Scale scale) {
    if (!entity || entity->m_nModelIndex < 0) return 0.0f;
    const CBaseModelInfo* info = CModelInfo::GetModelInfo(entity->m_nModelIndex);
    if (!info || !info->m_pColModel) return 0.0f;

    const auto& box = info->m_pColModel->m_boundBox;
    float originalMin = std::numeric_limits<float>::infinity();
    float deformedMin = std::numeric_limits<float>::infinity();
    const float xs[] = {box.m_vecMin.x, box.m_vecMax.x};
    const float ys[] = {box.m_vecMin.y, box.m_vecMax.y};
    const float zs[] = {box.m_vecMin.z, box.m_vecMax.z};
    for (float x : xs) {
        for (float y : ys) {
            for (float z : zs) {
                const RwV3d point = TransformPoint(basis, x, y, z);
                const RwV3d deformed = TransformPoint(basis, x * scale.horizontal, y * scale.horizontal, z * scale.vertical);
                if (std::isfinite(point.z)) originalMin = std::min(originalMin, point.z);
                if (std::isfinite(deformed.z)) deformedMin = std::min(deformedMin, deformed.z);
            }
        }
    }
    if (!std::isfinite(originalMin) || !std::isfinite(deformedMin)) return 0.0f;
    return originalMin - deformedMin;
}

bool HasSavedFrame(const RwFrame* frame) {
    for (const SavedFrame& saved : s_savedFrames) {
        if (saved.frame == frame) return true;
    }
    return false;
}

bool HasSavedBones(const RwMatrix* matrices) {
    for (const SavedBones& saved : s_savedBones) {
        if (saved.matrices == matrices) return true;
    }
    return false;
}

void RestoreFrames() {
    for (const SavedBones& saved : s_savedBones) {
        if (!saved.matrices || saved.originals.empty()) continue;
        std::memcpy(saved.matrices, saved.originals.data(), saved.originals.size() * sizeof(RwMatrix));
    }
    s_savedBones.clear();

    for (const SavedFrame& saved : s_savedFrames) {
        if (!saved.frame) continue;
        *RwFrameGetMatrix(saved.frame) = saved.original;
        RwFrameUpdateObjects(saved.frame);
    }
    s_savedFrames.clear();
}

void DiscardFrames() {
    s_savedBones.clear();
    s_savedFrames.clear();
}

void DeformEntity(CEntity* entity, bool deformBones) {
    RwFrame* frame = RootFrame(entity);
    if (!frame || HasSavedFrame(frame)) return;

    const RwMatrix original = *RwFrameGetMatrix(frame);
    const Scale scale = CurrentScale();
    if (!std::isfinite(scale.horizontal) || !std::isfinite(scale.vertical)) return;
    if (std::abs(scale.horizontal - 1.0f) < 0.0001f && std::abs(scale.vertical - 1.0f) < 0.0001f) return;

    const float offset = GroundOffset(entity, original, scale);
    s_savedFrames.push_back({frame, original});
    RwMatrix deformed = DeformedMatrix(original, original, scale);
    deformed.pos.z += offset;
    *RwFrameGetMatrix(frame) = deformed;
    RwFrameUpdateObjects(frame);

    if (!deformBones) return;
    RpHAnimHierarchy* hierarchy = RpHAnimFrameGetHierarchy(frame);
    const int count = HierarchyNodeCount(hierarchy);
    if (!hierarchy || count <= 0 || count > 128 || HierarchyHasLocalMatrices(hierarchy)) return;
    RwMatrix* matrices = RpHAnimHierarchyGetMatrixArray(hierarchy);
    if (!matrices || HasSavedBones(matrices)) return;

    SavedBones saved;
    saved.matrices = matrices;
    saved.originals.assign(matrices, matrices + count);
    s_savedBones.push_back(std::move(saved));
    SavedBones& stored = s_savedBones.back();
    for (int index = 0; index < count; ++index) {
        RwMatrix bone = DeformedMatrix(stored.originals[static_cast<std::size_t>(index)], original, scale);
        bone.pos.z += offset;
        matrices[index] = bone;
    }
}

void OnVehicleRender(CVehicle* vehicle) {
    if (!vehicle || !s_settings.enabled && !s_settings.otherVehicles) return;
    if (!AnyEffectEnabled() || IsPaused() || !Core::IsWorldReady()) return;
    if (!IsVehicleEnabled(static_cast<int>(vehicle->m_nVehicleClass))) return;
    DeformEntity(vehicle, false);
}

void OnPedRender(CPed* ped) {
    if (!ped || !s_settings.people || IsPaused() || !Core::IsWorldReady()) return;
    if (IsPedInVehicle(ped) && ped->m_pVehicle
        && IsVehicleEnabled(static_cast<int>(ped->m_pVehicle->m_nVehicleClass))) {
        return;
    }
    DeformEntity(ped, true);
}

void OnVehicleDestroyed(CVehicle*) {
    RestoreFrames();
}

void OnPedDestroyed(CPed*) {
    RestoreFrames();
}

// 只在至少一项特效开启时才订阅渲染/析构事件并打 hook；全关时解挂，
// 避免默认未使用的 Bounce 去挂钩载具/行人渲染函数与其他载具插件冲突。
void SetRenderHooksActive(bool active) {
    if (s_hooksActive == active) return;
    s_hooksActive = active;
    if (active) {
        plugin::Events::vehicleRenderEvent += OnVehicleRender;
        plugin::Events::pedRenderEvent += OnPedRender;
        plugin::Events::vehicleDtorEvent += OnVehicleDestroyed;
        plugin::Events::pedDtorEvent += OnPedDestroyed;
        plugin::Events::gameProcessEvent.before += RestoreFrames;
        plugin::Events::drawingEvent.before += RestoreFrames;
    } else {
        plugin::Events::vehicleRenderEvent -= OnVehicleRender;
        plugin::Events::pedRenderEvent -= OnPedRender;
        plugin::Events::vehicleDtorEvent -= OnVehicleDestroyed;
        plugin::Events::pedDtorEvent -= OnPedDestroyed;
        plugin::Events::gameProcessEvent.before -= RestoreFrames;
        plugin::Events::drawingEvent.before -= RestoreFrames;
    }
}

} // namespace

bool Init() {
    if (s_initialized) return true;
    s_initialized = true;
    s_hooksActive = false;
    s_settings = {};
    s_phase = 0.0;
    s_savedFrames.clear();
    s_savedBones.clear();
    return true;
}

void NotifyGameInit() {
    // A load can destroy the old world before this callback, so the saved
    // frame pointers are no longer safe to dereference.
    DiscardFrames();
    s_phase = 0.0;
}

void Process() {
    RestoreFrames();
    if (!AnyEffectEnabled() || IsPaused()) return;
    const double step = std::clamp(static_cast<double>(CTimer::ms_fTimeStep), 0.0, 0.25);
    s_phase = AdvancePhase(s_phase, step, s_settings.bpm);
}

void Shutdown() {
    RestoreFrames();
    SetRenderHooksActive(false);
    s_initialized = false;
    s_phase = 0.0;
}

bool SetSettings(const XBase::Bounce::Settings& settings) {
    s_settings.enabled = settings.enabled;
    s_settings.otherVehicles = settings.otherVehicles;
    s_settings.people = settings.people;
    s_settings.bpm = std::clamp(settings.bpm, 20.0f, 300.0f);
    s_settings.amplitude = std::clamp(settings.amplitude, 0.0f, 0.75f);
    s_settings.easing = std::clamp(settings.easing, 0, 3);
    SetRenderHooksActive(AnyEffectEnabled());
    return true;
}

XBase::Bounce::Settings GetSettings() {
    return s_settings;
}

} // namespace XBase::Detail::BounceBackend
