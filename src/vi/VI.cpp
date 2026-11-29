#include <XBase/VI.h>

#include "vi/NativeInvoker.h"

#include <XBase/Log.h>
#include <XBase/Platform.h>

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

namespace XBase::VI {
namespace {

// Scarlett 1.0.2.1 已公开验证过的 Native hash。未知版本只做 handler 查询，
// 不因为这些常量存在就假定调用成功。
constexpr std::uint64_t kGetPlayerPed = 0x2DFE46C8D8A0DAA1;
constexpr std::uint64_t kSetEntityInvincible = 0x3BD903475A3C78C9;
constexpr std::uint64_t kSetPedStaminaFullFraction = 0x76405DE098A97F2F;
constexpr std::uint64_t kSetPlayerWantedLevel = 0x88C97E5E37D82C5F;
constexpr std::uint64_t kSetMaxWantedLevel = 0x11DC91E6D75B42D3;
constexpr std::uint64_t kIsWaypointActive = 0x3954A11BDFD4E440;
constexpr std::uint64_t kGetWaypointCoords = 0x3C0878C4D64CF2F8;
constexpr std::uint64_t kGetVehiclePedIsIn = 0xE5D157829F6B52FE;
constexpr std::uint64_t kGetEntityCoords = 0x6C660BB25792A0F9;
constexpr std::uint64_t kSetEntityCoords = 0x53E25C7ADC65CCAE;

constexpr std::uint64_t kSetEntityHealth = 0x3F1794613C2B48AB;
constexpr std::uint64_t kGetPedMaxHealth = 0x49EC11AA34BD501D;
constexpr std::uint64_t kSetPlayerInfiniteAmmo = 0x0C193C41D7E53FD3;
constexpr std::uint64_t kClearPlayerInfiniteAmmo = 0x16CFD25ABCDDB94E;
constexpr std::uint64_t kGiveItem = 0x338DA2FB7665FB50;
constexpr std::uint64_t kSetInventoryItemCount = 0xEE189281A02E1E0F;

constexpr std::uint64_t kSetVehicleFixed = 0x562E51A9867EED7D;
constexpr std::uint64_t kSetVehicleEngineOn = 0x3465D18749B305EB;
constexpr std::uint64_t kSetVehiclePreset = 0x6641A3E95C5A9BCF;
constexpr std::uint64_t kAddVehicleRecipe = 0xF8D9720AB9633C40;
constexpr std::uint64_t kRemoveVehicleRecipe = 0xBAF45734DD937C4E;
constexpr std::uint64_t kSetVehicleExtra = 0xADABD80B915ED8C2;
constexpr std::uint64_t kSetVehicleDirtLevel = 0xAB0EAE71BC5183FC;
constexpr std::uint64_t kGetEntityRotation = 0x3CD34B701F635079;
constexpr std::uint64_t kSetEntityRotation = 0x0121BBE16337CEB2;
constexpr std::uint64_t kGetEntityUpsideDown = 0xBE5526B5EF621C25;

constexpr std::uint64_t kSetClockTime = 0x04D21127C5AD3A60;
constexpr std::uint64_t kAddClockTime = 0x88FE2CC95483DAE3;
constexpr std::uint64_t kPauseClock = 0x6D40C881B2E5A6F3;
constexpr std::uint64_t kIsClockPaused = 0xE140157F368C1995;
constexpr std::uint64_t kGetClockHours = 0x3D4E6E6637D30DF7;
constexpr std::uint64_t kGetClockMinutes = 0x47DC2440B1E9DDCE;
constexpr std::uint64_t kGetClockSeconds = 0x9D4A0F7F49EFE541;

constexpr std::uint64_t kRefreshIntervalMs = 400;
constexpr int kMaxWantedLevel = 6;

std::mutex g_snapshotMutex;
PlayerSnapshot g_player;
WeaponSnapshot g_weapon;
VehicleSnapshot g_vehicle;
WorldSnapshot g_world;

std::mutex g_actionMutex;
std::string g_actionError;

std::atomic<bool> g_playerGod{false};
std::atomic<bool> g_vehicleGod{false};
std::atomic<bool> g_playerInfiniteAmmo{false};
std::atomic<bool> g_infiniteAmmoApplied{false};
std::atomic<std::uint32_t> g_infiniteAmmoWeapon{0};
std::atomic<bool> g_wantedFrozen{false};
std::atomic<int> g_frozenWantedLevel{0};
std::atomic<bool> g_clockPauseOwned{false};
std::atomic<bool> g_clockPreviousPaused{false};
std::atomic<bool> g_refreshQueued{false};
std::atomic<bool> g_stopping{false};
std::atomic<std::uint64_t> g_lastRefreshMs{0};

std::mutex g_godMutex;
Entity g_lastGodPed;
Entity g_lastGodVehicle;

void SetActionError(std::string message) {
    {
        std::lock_guard lock(g_actionMutex);
        g_actionError = message;
    }
    XBase::Log::Error(message);
}

void ClearActionError() {
    std::lock_guard lock(g_actionMutex);
    g_actionError.clear();
}

bool RequireHandlers(std::initializer_list<std::uint64_t> hashes) {
    for (const std::uint64_t hash : hashes) {
        if (!Detail::VI::Find(hash)) {
            char message[160]{};
            std::snprintf(message, sizeof(message),
                "Native handler 缺失：0x%016llX（当前版本未验证或不支持）",
                static_cast<unsigned long long>(hash));
            SetActionError(message);
            return false;
        }
    }
    return true;
}

bool RequireHandlers(const std::vector<std::uint64_t>& hashes) {
    for (const std::uint64_t hash : hashes) {
        if (!Detail::VI::Find(hash)) {
            char message[160]{};
            std::snprintf(message, sizeof(message),
                "Native handler 缺失：0x%016llX（当前版本未验证或不支持）",
                static_cast<unsigned long long>(hash));
            SetActionError(message);
            return false;
        }
    }
    return true;
}

bool Stopping() {
    if (!g_stopping.load(std::memory_order_acquire)) return false;
    SetActionError("VI 运行时正在关闭，动作已拒绝");
    return true;
}

bool HavePlayer() {
    return Detail::VI::Find(kGetPlayerPed) != nullptr;
}

Entity GetPlayerPed() {
    return Detail::VI::Invoke<Entity>(kGetPlayerPed, std::int32_t{0});
}

bool ApplyInvincible(const Entity& entity, bool enabled) {
    if (!entity.IsValid()) return false;
    Detail::VI::Invoke<void>(kSetEntityInvincible, entity, enabled);
    return true;
}

void RestorePersistentStateNow() {
    std::lock_guard lock(g_godMutex);
    if (g_lastGodPed.IsValid()) ApplyInvincible(g_lastGodPed, false);
    if (g_lastGodVehicle.IsValid()) ApplyInvincible(g_lastGodVehicle, false);
    g_lastGodPed = {};
    g_lastGodVehicle = {};
}

void ApplyPendingPersistentState(const Entity& ped, const Entity& vehicle) {
    std::lock_guard lock(g_godMutex);
    if (g_playerGod.load(std::memory_order_acquire)) {
        if (ped.IsValid() && ped != g_lastGodPed) {
            ApplyInvincible(ped, true);
            g_lastGodPed = ped;
        }
    } else if (g_lastGodPed.IsValid()) {
        ApplyInvincible(g_lastGodPed, false);
        g_lastGodPed = {};
    }

    if (g_vehicleGod.load(std::memory_order_acquire)) {
        if (vehicle.IsValid()) {
            if (vehicle != g_lastGodVehicle) {
                if (g_lastGodVehicle.IsValid()) ApplyInvincible(g_lastGodVehicle, false);
                ApplyInvincible(vehicle, true);
                g_lastGodVehicle = vehicle;
            }
        } else if (g_lastGodVehicle.IsValid()) {
            ApplyInvincible(g_lastGodVehicle, false);
            g_lastGodVehicle = {};
        }
    } else if (g_lastGodVehicle.IsValid()) {
        ApplyInvincible(g_lastGodVehicle, false);
        g_lastGodVehicle = {};
    }
}

void ApplyPendingAmmoState(const Entity& ped) {
    if (!g_playerInfiniteAmmo.load(std::memory_order_acquire) || !ped.IsValid()) return;
    if (!Detail::VI::Find(kSetPlayerInfiniteAmmo)) return;
    Detail::VI::Invoke<void>(kSetPlayerInfiniteAmmo, ped, true,
        g_infiniteAmmoWeapon.load(std::memory_order_acquire));
    g_infiniteAmmoApplied.store(true, std::memory_order_release);
}

void StoreWeaponSnapshot(std::uint32_t hash, int quantity, bool infiniteAmmo,
    bool dispatched) {
    std::lock_guard lock(g_snapshotMutex);
    g_weapon.hash = hash;
    g_weapon.quantity = quantity;
    g_weapon.infiniteAmmo = infiniteAmmo;
    g_weapon.dispatched = dispatched;
    g_weapon.updatedAtMs = XBase::Platform::MonotonicMilliseconds();
}

void ApplyPendingWantedState(const Entity& ped) {
    if (!g_wantedFrozen.load(std::memory_order_acquire) || !ped.IsValid()) return;
    if (!Detail::VI::Find(kSetPlayerWantedLevel)) return;
    if (Detail::VI::Find(kSetMaxWantedLevel)) {
        Detail::VI::Invoke<void>(kSetMaxWantedLevel, kMaxWantedLevel);
    }
    Detail::VI::Invoke<void>(kSetPlayerWantedLevel, ped,
        g_frozenWantedLevel.load(std::memory_order_acquire));
}

bool QueueVehicleAction(std::initializer_list<std::uint64_t> hashes,
    std::function<void(const Entity&)> action) {
    if (Stopping()) return false;
    std::vector<std::uint64_t> required(hashes);
    required.push_back(kGetPlayerPed);
    required.push_back(kGetVehiclePedIsIn);
    if (!RequireHandlers(required)) return false;
    if (!Detail::VI::Queue([action = std::move(action)] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        const Entity vehicle = Detail::VI::Invoke<Entity>(
            kGetVehiclePedIsIn, ped, false);
        if (!vehicle.IsValid()) {
            SetActionError("当前未乘坐载具");
            return;
        }
        action(vehicle);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool WaypointToVector(Vector3& out) {
    if (!Detail::VI::Invoke<bool>(kIsWaypointActive)) return false;
    out = Detail::VI::Invoke<Vector3>(kGetWaypointCoords);
    return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z) &&
        !(out.x == 0.0f && out.y == 0.0f);
}

void UpdateRuntimeImageInfo(RuntimeInfo& info) {
    const std::uintptr_t base = Detail::VI::ImageBase();
    info.imageBase = base;
    if (!base) return;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    info.imageTimestamp = nt->FileHeader.TimeDateStamp;
    info.imageSize = nt->OptionalHeader.SizeOfImage;
}

} // namespace

bool Initialize(bool allowUnknownProfile) {
    if (Detail::VI::HookInstalled()) {
        SetActionError("VI 运行时仍持有未移除的 Hook，必须重启游戏后再初始化");
        return false;
    }
    ClearActionError();
    g_stopping.store(false, std::memory_order_release);
    {
        std::lock_guard lock(g_snapshotMutex);
        g_weapon = {};
    }
    const bool ok = Detail::VI::Initialize(allowUnknownProfile);
    if (!ok) {
        SetActionError(Detail::VI::LastError());
        return false;
    }
    return true;
}

bool Shutdown() {
    g_stopping.store(true, std::memory_order_release);
    const bool hadPlayerGod = g_playerGod.exchange(false, std::memory_order_acq_rel);
    const bool hadVehicleGod = g_vehicleGod.exchange(false, std::memory_order_acq_rel);
    const bool hadInfiniteAmmo =
        g_playerInfiniteAmmo.exchange(false, std::memory_order_acq_rel) ||
        g_infiniteAmmoApplied.exchange(false, std::memory_order_acq_rel);
    const bool hadClockPause =
        g_clockPauseOwned.exchange(false, std::memory_order_acq_rel);
    const bool previousClockPaused =
        g_clockPreviousPaused.exchange(false, std::memory_order_acq_rel);
    g_wantedFrozen.store(false, std::memory_order_release);

    bool hasTrackedState =
        hadPlayerGod || hadVehicleGod || hadInfiniteAmmo || hadClockPause;
    {
        std::lock_guard lock(g_godMutex);
        hasTrackedState = hasTrackedState ||
            g_lastGodPed.IsValid() || g_lastGodVehicle.IsValid();
    }
    if (hasTrackedState && Detail::VI::Ready()) {
        const bool queued = Detail::VI::Queue([hadClockPause, previousClockPaused] {
            RestorePersistentStateNow();
            if (Detail::VI::Find(kGetPlayerPed) &&
                Detail::VI::Find(kClearPlayerInfiniteAmmo)) {
                const Entity ped = GetPlayerPed();
                if (ped.IsValid()) {
                    Detail::VI::Invoke<void>(kClearPlayerInfiniteAmmo, ped);
                }
            }
            if (hadClockPause && Detail::VI::Find(kPauseClock)) {
                Detail::VI::Invoke<void>(kPauseClock, previousClockPaused);
            }
        });
        if (!queued || !Detail::VI::FlushActions(1000)) {
            XBase::Log::Warn(
                "VI: 关闭前未能确认恢复无敌/无限弹药状态，效果可能保留到下次读档");
        }
    }

    const bool safe = Detail::VI::Shutdown();
    g_infiniteAmmoWeapon.store(0, std::memory_order_release);
    {
        std::lock_guard lock(g_snapshotMutex);
        g_weapon = {};
        g_player = {};
        g_vehicle = {};
        g_world = {};
    }
    g_frozenWantedLevel.store(0, std::memory_order_release);
    {
        std::lock_guard lock(g_godMutex);
        g_lastGodPed = {};
        g_lastGodVehicle = {};
    }
    {
        std::lock_guard lock(g_snapshotMutex);
        g_player = {};
        g_vehicle = {};
        g_world = {};
    }
    g_refreshQueued.store(false, std::memory_order_release);
    g_lastRefreshMs.store(0, std::memory_order_release);
    return safe;
}

bool IsReady() {
    return Detail::VI::Ready();
}

RuntimeInfo GetRuntimeInfo() {
    RuntimeInfo info;
    info.state = Detail::VI::State();
    info.ready = Detail::VI::Ready();
    info.hookInstalled = Detail::VI::HookInstalled();
    info.handlerCount = Detail::VI::HandlerCount();
    info.imageBase = Detail::VI::ImageBase();
    UpdateRuntimeImageInfo(info);

    const Detail::VI::GameProfile* profile = Detail::VI::Profile();
    info.profile = profile ? profile->name.data() : "unknown";
    info.profileValidated = profile && profile->validated;

    static thread_local std::string status;
    status = Detail::VI::Status();
    info.status = status.c_str();
    return info;
}

const char* LastError() {
    static thread_local std::string copy;
    {
        std::lock_guard lock(g_actionMutex);
        copy = g_actionError;
    }
    if (copy.empty()) {
        copy = Detail::VI::LastError();
    }
    return copy.c_str();
}

bool HasHandler(std::uint64_t hash) {
    return Detail::VI::Find(hash) != nullptr;
}

bool HandlersAvailable() {
    constexpr std::uint64_t hashes[] = {
        kGetPlayerPed,
        kSetEntityInvincible,
        kSetPedStaminaFullFraction,
        kSetPlayerWantedLevel,
        kSetMaxWantedLevel,
        kIsWaypointActive,
        kGetWaypointCoords,
        kGetVehiclePedIsIn,
        kGetEntityCoords,
        kSetEntityCoords,
    };
    for (const std::uint64_t hash : hashes) {
        if (!Detail::VI::Find(hash)) return false;
    }
    return true;
}

bool Refresh() {
    if (g_stopping.load(std::memory_order_acquire)) return false;
    if (!Detail::VI::Ready() || g_refreshQueued.exchange(true, std::memory_order_acq_rel)) {
        return false;
    }
    const std::uint64_t now = XBase::Platform::MonotonicMilliseconds();
    if (now - g_lastRefreshMs.load(std::memory_order_acquire) < kRefreshIntervalMs) {
        g_refreshQueued.store(false, std::memory_order_release);
        return false;
    }
    g_lastRefreshMs.store(now, std::memory_order_release);
    if (!Detail::VI::Queue([] {
        struct RefreshQueueGuard {
            ~RefreshQueueGuard() {
                g_refreshQueued.store(false, std::memory_order_release);
            }
        } queueGuard;

        const Entity ped = GetPlayerPed();
        Entity vehicle;
        Vector3 position;
        Vector3 vehiclePosition;
        Vector3 vehicleRotation;
        float maxHealth = 0.0f;
        bool upsideDown = false;
        int hour = 0;
        int minute = 0;
        int second = 0;
        bool clockPaused = false;
        bool clockValid = false;
        if (ped.IsValid()) {
            position = Detail::VI::Invoke<Vector3>(kGetEntityCoords, ped, true);
            vehicle = Detail::VI::Invoke<Entity>(kGetVehiclePedIsIn, ped, false);
            if (Detail::VI::Find(kGetPedMaxHealth)) {
                maxHealth = Detail::VI::Invoke<float>(kGetPedMaxHealth, ped);
            }
            if (vehicle.IsValid()) {
                vehiclePosition = Detail::VI::Invoke<Vector3>(
                    kGetEntityCoords, vehicle, true);
                if (Detail::VI::Find(kGetEntityRotation)) {
                    vehicleRotation = Detail::VI::Invoke<Vector3>(
                        kGetEntityRotation, vehicle, 2);
                }
                if (Detail::VI::Find(kGetEntityUpsideDown)) {
                    upsideDown = Detail::VI::Invoke<bool>(kGetEntityUpsideDown, vehicle);
                }
            }
        }
        if (Detail::VI::Find(kGetClockHours) && Detail::VI::Find(kGetClockMinutes) &&
            Detail::VI::Find(kGetClockSeconds)) {
            hour = Detail::VI::Invoke<int>(kGetClockHours);
            minute = Detail::VI::Invoke<int>(kGetClockMinutes);
            second = Detail::VI::Invoke<int>(kGetClockSeconds);
            if (Detail::VI::Find(kIsClockPaused)) {
                clockPaused = Detail::VI::Invoke<bool>(kIsClockPaused);
            }
            clockValid = true;
        }

        {
            std::lock_guard lock(g_snapshotMutex);
            g_player.ped = ped;
            g_player.position = position;
            g_player.maxHealth = maxHealth;
            g_player.valid = ped.IsValid();
            g_player.updatedAtMs = XBase::Platform::MonotonicMilliseconds();

            g_vehicle.vehicle = vehicle;
            g_vehicle.position = vehiclePosition;
            g_vehicle.rotation = vehicleRotation;
            g_vehicle.upsideDown = upsideDown;
            g_vehicle.valid = vehicle.IsValid();
            g_vehicle.updatedAtMs = g_player.updatedAtMs;

            g_world.hour = hour;
            g_world.minute = minute;
            g_world.second = second;
            g_world.clockPaused = clockPaused;
            g_world.valid = clockValid;
            g_world.updatedAtMs = g_player.updatedAtMs;
        }
        ApplyPendingPersistentState(ped, vehicle);
        ApplyPendingAmmoState(ped);
        ApplyPendingWantedState(ped);
    })) {
        g_refreshQueued.store(false, std::memory_order_release);
        return false;
    }
    return true;
}

PlayerSnapshot GetPlayerSnapshot() {
    std::lock_guard lock(g_snapshotMutex);
    return g_player;
}

VehicleSnapshot GetVehicleSnapshot() {
    std::lock_guard lock(g_snapshotMutex);
    return g_vehicle;
}

bool SetPlayerInvincible(bool enabled) {
    if (Stopping()) return false;
    g_playerGod.store(enabled, std::memory_order_release);
    if (!Detail::VI::Ready()) {
        SetActionError("Native 运行时尚未就绪，无敌状态会在就绪后应用");
        return false;
    }
    if (!RequireHandlers({kGetPlayerPed, kSetEntityInvincible})) return false;
    if (!Detail::VI::Queue([enabled] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        std::lock_guard lock(g_godMutex);
        ApplyInvincible(ped, enabled);
        g_lastGodPed = enabled ? ped : Entity{};
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool SetVehicleInvincible(bool enabled) {
    if (Stopping()) return false;
    g_vehicleGod.store(enabled, std::memory_order_release);
    if (!Detail::VI::Ready()) {
        SetActionError("Native 运行时尚未就绪，载具无敌会在就绪后应用");
        return false;
    }
    if (!RequireHandlers({kGetPlayerPed, kGetVehiclePedIsIn, kSetEntityInvincible})) {
        return false;
    }
    if (!Detail::VI::Queue([enabled] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) return;
        const Entity vehicle = Detail::VI::Invoke<Entity>(kGetVehiclePedIsIn, ped, false);
        std::lock_guard lock(g_godMutex);
        if (enabled) {
            if (vehicle.IsValid()) {
                if (g_lastGodVehicle.IsValid() && g_lastGodVehicle != vehicle) {
                    ApplyInvincible(g_lastGodVehicle, false);
                }
                ApplyInvincible(vehicle, true);
                g_lastGodVehicle = vehicle;
            }
        } else {
            if (g_lastGodVehicle.IsValid()) ApplyInvincible(g_lastGodVehicle, false);
            if (vehicle.IsValid() && vehicle != g_lastGodVehicle) {
                ApplyInvincible(vehicle, false);
            }
            g_lastGodVehicle = {};
        }
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool PlayerInvincible() {
    return g_playerGod.load(std::memory_order_acquire);
}

bool VehicleInvincible() {
    return g_vehicleGod.load(std::memory_order_acquire);
}

bool RefillPlayerStamina() {
    if (Stopping()) return false;
    if (!RequireHandlers({kGetPlayerPed, kSetPedStaminaFullFraction})) return false;
    if (!Detail::VI::Queue([] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        Detail::VI::Invoke<void>(kSetPedStaminaFullFraction, ped, 1.0f);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool SetWantedLevel(int level) {
    if (Stopping()) return false;
    if (!RequireHandlers({kGetPlayerPed, kSetPlayerWantedLevel, kSetMaxWantedLevel})) {
        return false;
    }
    level = level < 0 ? 0 : (level > kMaxWantedLevel ? kMaxWantedLevel : level);
    if (g_wantedFrozen.load(std::memory_order_acquire)) {
        g_frozenWantedLevel.store(level, std::memory_order_release);
    }
    if (!Detail::VI::Queue([level] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        Detail::VI::Invoke<void>(kSetMaxWantedLevel, kMaxWantedLevel);
        Detail::VI::Invoke<void>(kSetPlayerWantedLevel, ped, level);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool ClearWantedLevel() {
    return SetWantedLevel(0);
}

bool SetPlayerHealth(float health) {
    if (Stopping()) return false;
    if (!std::isfinite(health)) {
        SetActionError("生命值无效");
        return false;
    }
    health = std::clamp(health, 0.0f, 1000.0f);
    if (!RequireHandlers({kGetPlayerPed, kSetEntityHealth})) return false;
    if (!Detail::VI::Queue([health] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        Detail::VI::Invoke<void>(kSetEntityHealth, ped, health);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool RefillPlayerHealth() {
    if (Stopping()) return false;
    if (!RequireHandlers({kGetPlayerPed, kGetPedMaxHealth, kSetEntityHealth})) {
        return false;
    }
    if (!Detail::VI::Queue([] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        float maxHealth = Detail::VI::Invoke<float>(kGetPedMaxHealth, ped);
        if (!std::isfinite(maxHealth) || maxHealth <= 0.0f) maxHealth = 200.0f;
        Detail::VI::Invoke<void>(kSetEntityHealth, ped, maxHealth);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool FreezeWantedLevel(bool enabled, int level) {
    level = level < 0 ? 0 : (level > kMaxWantedLevel ? kMaxWantedLevel : level);
    g_wantedFrozen.store(enabled, std::memory_order_release);
    g_frozenWantedLevel.store(level, std::memory_order_release);
    if (!enabled) {
        ClearActionError();
        return true;
    }
    return SetWantedLevel(level);
}

bool WantedLevelFrozen() {
    return g_wantedFrozen.load(std::memory_order_acquire);
}

bool SetPlayerInfiniteAmmo(bool enabled, std::uint32_t weaponHash) {
    if (Stopping()) return false;
    if (enabled) {
        if (!RequireHandlers({kGetPlayerPed, kSetPlayerInfiniteAmmo})) return false;
    } else if (!RequireHandlers({kGetPlayerPed, kClearPlayerInfiniteAmmo})) {
        return false;
    }
    g_playerInfiniteAmmo.store(enabled, std::memory_order_release);
    g_infiniteAmmoWeapon.store(weaponHash, std::memory_order_release);
    StoreWeaponSnapshot(weaponHash, 0, enabled, false);
    if (!Detail::VI::Queue([enabled, weaponHash] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        bool ok = false;
        if (enabled) {
            ok = Detail::VI::InvokeChecked(
                kSetPlayerInfiniteAmmo, ped, true, weaponHash);
            g_infiniteAmmoApplied.store(true, std::memory_order_release);
        } else {
            ok = Detail::VI::InvokeChecked(kClearPlayerInfiniteAmmo, ped);
            g_infiniteAmmoApplied.store(false, std::memory_order_release);
        }
        StoreWeaponSnapshot(weaponHash, 0, enabled, ok);
        if (!ok) {
            SetActionError("无限弹药 Native 调用失败");
        }
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool PlayerInfiniteAmmo() {
    return g_playerInfiniteAmmo.load(std::memory_order_acquire);
}

WeaponSnapshot GetWeaponSnapshot() {
    std::lock_guard lock(g_snapshotMutex);
    WeaponSnapshot snapshot = g_weapon;
    snapshot.infiniteAmmo = g_playerInfiniteAmmo.load(std::memory_order_acquire);
    return snapshot;
}

WeaponDiagnostics GetWeaponDiagnostics() {
    WeaponDiagnostics result;
    result.giveItem = Detail::VI::Find(kGiveItem) != nullptr;
    result.setCount = Detail::VI::Find(kSetInventoryItemCount) != nullptr;
    result.infiniteAmmo = Detail::VI::Find(kSetPlayerInfiniteAmmo) != nullptr;
    result.clearInfiniteAmmo =
        Detail::VI::Find(kClearPlayerInfiniteAmmo) != nullptr;
    return result;
}

bool GiveWeapon(std::uint32_t weaponHash, int quantity) {
    if (Stopping()) return false;
    if (weaponHash == 0 || quantity <= 0) {
        SetActionError("武器或数量无效");
        return false;
    }
    quantity = std::clamp(quantity, 1, 1000);
    if (!RequireHandlers({kGetPlayerPed})) return false;
    const bool canGive = Detail::VI::Find(kGiveItem) != nullptr;
    const bool canSetCount = Detail::VI::Find(kSetInventoryItemCount) != nullptr;
    if (!canGive && !canSetCount) {
        SetActionError("当前版本缺少武器发放与库存写入 Native");
        return false;
    }
    StoreWeaponSnapshot(weaponHash, quantity, false, false);
    if (!Detail::VI::Queue([weaponHash, quantity, canGive, canSetCount] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        // GIVE_ITEM 在离线/故事模式下可能被库存服务拒绝；随后用
        // SET_INVENTORY_ITEM_COUNT 兜底，保证已有物品能刷新数量。
        const bool giveOk = canGive &&
            Detail::VI::InvokeChecked(kGiveItem, ped, weaponHash, quantity);
        const bool countOk = canSetCount &&
            Detail::VI::InvokeChecked(
                kSetInventoryItemCount, ped, weaponHash, quantity);
        const bool dispatched = giveOk || countOk;
        StoreWeaponSnapshot(weaponHash, quantity, false, dispatched);
        if (!dispatched) {
            SetActionError("武器 Native 调用失败：离线库存服务限制或参数不兼容");
            return;
        }
        char message[128]{};
        std::snprintf(message, sizeof(message),
            "VI: 已派发武器 0x%08X x%d（GIVE_ITEM=%s, SET_COUNT=%s）",
            weaponHash, quantity, giveOk ? "ok" : "fail",
            countOk ? "ok" : "fail");
        XBase::Log::Info(message);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool SetWeaponAmmo(std::uint32_t weaponHash, int count) {
    if (Stopping()) return false;
    if (weaponHash == 0) {
        SetActionError("武器无效");
        return false;
    }
    count = std::clamp(count, 0, 100000);
    if (!RequireHandlers({kGetPlayerPed, kSetInventoryItemCount})) return false;
    StoreWeaponSnapshot(weaponHash, count, false, false);
    if (!Detail::VI::Queue([weaponHash, count] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        const bool ok = Detail::VI::InvokeChecked(
            kSetInventoryItemCount, ped, weaponHash, count);
        StoreWeaponSnapshot(weaponHash, count, false, ok);
        if (!ok) {
            SetActionError("设置弹药失败：库存 Native 被隔离或参数不兼容");
            return;
        }
        char message[96]{};
        std::snprintf(message, sizeof(message),
            "VI: 已设置武器 0x%08X 弹药为 %d", weaponHash, count);
        XBase::Log::Info(message);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool TeleportToWaypoint(bool includeVehicle) {
    if (Stopping()) return false;
    if (!RequireHandlers({
            kGetPlayerPed, kIsWaypointActive, kGetWaypointCoords,
            kGetVehiclePedIsIn, kSetEntityCoords})) {
        return false;
    }
    if (!Detail::VI::Queue([includeVehicle] {
        Vector3 target;
        if (!WaypointToVector(target)) {
            SetActionError("当前没有可用的地图标点");
            return;
        }
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        Entity entity = ped;
        if (includeVehicle) {
            const Entity vehicle = Detail::VI::Invoke<Entity>(
                kGetVehiclePedIsIn, ped, false);
            if (vehicle.IsValid()) entity = vehicle;
        }
        Detail::VI::Invoke<void>(kSetEntityCoords, entity, target,
            false, false, false, 0.0f);
        XBase::Log::Info("VI: 传送到地图标点完成");
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool TeleportTo(float x, float y, float z, bool includeVehicle) {
    if (Stopping()) return false;
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
        SetActionError("目标坐标无效");
        return false;
    }
    if (!RequireHandlers({kGetPlayerPed, kGetVehiclePedIsIn, kSetEntityCoords})) {
        return false;
    }
    const Vector3 target{x, y, z};
    if (!Detail::VI::Queue([target, includeVehicle] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        Entity entity = ped;
        if (includeVehicle) {
            const Entity vehicle = Detail::VI::Invoke<Entity>(
                kGetVehiclePedIsIn, ped, false);
            if (vehicle.IsValid()) entity = vehicle;
        }
        Detail::VI::Invoke<void>(kSetEntityCoords, entity, target,
            false, false, false, 0.0f);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool TeleportVehicleToWaypoint() {
    if (Stopping()) return false;
    if (!RequireHandlers({
            kGetPlayerPed, kGetVehiclePedIsIn, kIsWaypointActive,
            kGetWaypointCoords, kSetEntityCoords})) {
        return false;
    }
    if (!Detail::VI::Queue([] {
        Vector3 target;
        if (!WaypointToVector(target)) {
            SetActionError("当前没有可用的地图标点");
            return;
        }
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        const Entity vehicle = Detail::VI::Invoke<Entity>(
            kGetVehiclePedIsIn, ped, false);
        if (!vehicle.IsValid()) {
            SetActionError("当前未乘坐载具");
            return;
        }
        Detail::VI::Invoke<void>(kSetEntityCoords, vehicle, target,
            false, false, false, 0.0f);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool RepairVehicle() {
    return QueueVehicleAction({kSetVehicleFixed}, [](const Entity& vehicle) {
        Detail::VI::Invoke<void>(kSetVehicleFixed, vehicle);
    });
}

bool SetVehicleEngine(bool on) {
    return QueueVehicleAction({kSetVehicleEngineOn}, [on](const Entity& vehicle) {
        Detail::VI::Invoke<void>(kSetVehicleEngineOn, vehicle, on, true, true);
    });
}

bool SetVehiclePreset(std::int32_t presetHash) {
    if (presetHash == 0) {
        SetActionError("载具外观预设无效");
        return false;
    }
    return QueueVehicleAction({kSetVehiclePreset}, [presetHash](const Entity& vehicle) {
        Detail::VI::Invoke<void>(kSetVehiclePreset, vehicle, presetHash);
    });
}

bool AddVehicleRecipe(std::int32_t recipeHash) {
    if (recipeHash == 0) {
        SetActionError("载具改装配方无效");
        return false;
    }
    return QueueVehicleAction({kAddVehicleRecipe}, [recipeHash](const Entity& vehicle) {
        Detail::VI::Invoke<void>(kAddVehicleRecipe, vehicle, recipeHash);
    });
}

bool RemoveVehicleRecipe(std::int32_t recipeHash) {
    if (recipeHash == 0) {
        SetActionError("载具改装配方无效");
        return false;
    }
    return QueueVehicleAction({kRemoveVehicleRecipe}, [recipeHash](const Entity& vehicle) {
        Detail::VI::Invoke<void>(kRemoveVehicleRecipe, vehicle, recipeHash);
    });
}

bool SetVehicleExtra(std::int32_t extraId, bool enabled) {
    if (extraId < 0 || extraId > 31) {
        SetActionError("载具额外件索引必须在 0 到 31 之间");
        return false;
    }
    return QueueVehicleAction({kSetVehicleExtra}, [extraId, enabled](const Entity& vehicle) {
        Detail::VI::Invoke<void>(kSetVehicleExtra, vehicle, extraId, enabled);
    });
}

bool SetVehicleDirtLevel(float level) {
    if (!std::isfinite(level)) {
        SetActionError("脏污程度无效");
        return false;
    }
    level = std::clamp(level, 0.0f, 1.0f);
    return QueueVehicleAction({kSetVehicleDirtLevel}, [level](const Entity& vehicle) {
        Detail::VI::Invoke<void>(kSetVehicleDirtLevel, vehicle, level);
    });
}

bool FlipVehicleUpright() {
    return QueueVehicleAction({kGetEntityRotation, kSetEntityRotation},
        [](const Entity& vehicle) {
            const Vector3 rotation = Detail::VI::Invoke<Vector3>(
                kGetEntityRotation, vehicle, 2);
            const Vector3 upright{0.0f, 0.0f, rotation.z};
            Detail::VI::Invoke<void>(kSetEntityRotation, vehicle, upright, 2, true);
        });
}

WorldSnapshot GetWorldSnapshot() {
    std::lock_guard lock(g_snapshotMutex);
    return g_world;
}

bool SetClockTime(int hour, int minute, int second, bool fireEvent) {
    if (Stopping()) return false;
    hour = std::clamp(hour, 0, 23);
    minute = std::clamp(minute, 0, 59);
    second = std::clamp(second, 0, 59);
    if (!RequireHandlers({kSetClockTime})) return false;
    if (!Detail::VI::Queue([hour, minute, second, fireEvent] {
        Detail::VI::Invoke<void>(kSetClockTime, hour, minute, second, fireEvent);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool AddClockTime(int hours, int minutes, int seconds) {
    if (Stopping()) return false;
    hours = std::clamp(hours, -23, 23);
    minutes = std::clamp(minutes, -59, 59);
    seconds = std::clamp(seconds, -59, 59);
    if (!RequireHandlers({kAddClockTime})) return false;
    if (!Detail::VI::Queue([hours, minutes, seconds] {
        Detail::VI::Invoke<void>(kAddClockTime, hours, minutes, seconds);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool PauseClock(bool paused) {
    if (Stopping()) return false;
    if (!RequireHandlers({kPauseClock})) return false;
    if (!Detail::VI::Queue([paused] {
        bool previousPaused = false;
        if (Detail::VI::Find(kIsClockPaused)) {
            previousPaused = Detail::VI::Invoke<bool>(kIsClockPaused);
        }
        if (!g_clockPauseOwned.exchange(true, std::memory_order_acq_rel)) {
            g_clockPreviousPaused.store(previousPaused, std::memory_order_release);
        }
        Detail::VI::Invoke<void>(kPauseClock, paused);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

} // namespace XBase::VI
