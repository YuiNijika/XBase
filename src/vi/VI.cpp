#include <XBase/VI.h>

#include "vi/NativeInvoker.h"

#include <XBase/Log.h>
#include <XBase/Platform.h>

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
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

// Scarlett 1.0.2.1 库存布局。SET_INVENTORY_ITEM_COUNT 会先检查物品定义
// 的 [def+0x19] == 1，武器条目不满足该条件时会被静默跳过；因此武器计数
// 直接复用同一套库存读写函数，并在写入后回读确认。
constexpr std::uintptr_t kGetLocalPlayerInventory = 0x02EDE700;
constexpr std::uintptr_t kGetInventoryItemDef = 0x03338D40;
constexpr std::uintptr_t kInventoryForEachItemCollection = 0x02EB7360;
constexpr std::uintptr_t kInventoryFindFirstItemCallback = 0x02EB7310;
constexpr std::uintptr_t kInventoryGetItemCount = 0x000D15860;
constexpr std::uintptr_t kInventorySetItemCount = 0x001DE4920;
constexpr std::uint32_t kCashItemHash = 0x96F2DE61;
constexpr std::uint32_t kCurrencyCashHash = 0x7C407083;
constexpr std::int64_t kMaxCash = 1'000'000'000'000;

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
CashSnapshot g_cash;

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
std::atomic<bool> g_clockUnavailableLogged{false};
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

void SetClockUnavailable(const char* message) {
    {
        std::lock_guard lock(g_actionMutex);
        g_actionError = message;
    }
    // 预期状态只记录一次单行警告，避免每次切换都输出整段调用栈。
    if (!g_clockUnavailableLogged.exchange(true, std::memory_order_acq_rel)) {
        XBase::Log::Warn(message);
    }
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

struct InventoryItem {
    std::uint8_t padding[0x18];
    std::int64_t quantity;
};
static_assert(offsetof(InventoryItem, quantity) == 0x18);

struct alignas(16) FindItemCallback {
    InventoryItem** result;
    std::uint32_t keyFilter;
    std::uint32_t nameHash;
    std::uint8_t padding[0x40];
    bool (*invoke)(FindItemCallback*, void*, std::uint32_t);
};
static_assert(offsetof(FindItemCallback, result) == 0x00);
static_assert(offsetof(FindItemCallback, keyFilter) == 0x08);
static_assert(offsetof(FindItemCallback, nameHash) == 0x0C);
static_assert(offsetof(FindItemCallback, invoke) == 0x50);

struct InventoryApi {
    std::uintptr_t imageBase = 0;
    void* (*getLocalPlayerInventory)() = nullptr;
    const void* (*getItemDefinition)(std::uint32_t) = nullptr;
    void (*for_eachCollection)(
        void*, const void*, FindItemCallback*) = nullptr;
    std::int32_t (*getItemCount)(void*, std::uint32_t) = nullptr;
    void (*setItemCount)(
        void*, void*, std::uint32_t, std::int64_t, std::uint32_t) = nullptr;
};

bool IsExecutableAddress(std::uintptr_t address, std::uintptr_t moduleBase) {
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(reinterpret_cast<const void*>(address), &region,
            sizeof(region))) {
        return false;
    }
    if (region.State != MEM_COMMIT ||
        region.AllocationBase != reinterpret_cast<void*>(moduleBase) ||
        (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
        return false;
    }
    return (region.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ |
        PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

bool BuildInventoryApi(InventoryApi& api, const char** error) {
    if (!Detail::VI::Ready()) {
        if (error) *error = "Native 运行时尚未就绪";
        return false;
    }
    const Detail::VI::GameProfile* profile = Detail::VI::Profile();
    if (!profile || !profile->validated ||
        profile->id != "scarlett-1.0.2.1") {
        if (error) *error = "当前版本档未验证库存布局，已拒绝直接读写";
        return false;
    }
    api.imageBase = Detail::VI::ImageBase();
    if (!api.imageBase) {
        if (error) *error = "无法获取游戏映像基址";
        return false;
    }
    for (const std::uintptr_t rva : {
            kGetLocalPlayerInventory, kGetInventoryItemDef,
            kInventoryForEachItemCollection,
            kInventoryFindFirstItemCallback,
            kInventoryGetItemCount, kInventorySetItemCount}) {
        if (!IsExecutableAddress(api.imageBase + rva, api.imageBase)) {
            if (error) *error = "当前游戏映像缺少库存函数，已拒绝直接读写";
            return false;
        }
    }
    api.getLocalPlayerInventory =
        reinterpret_cast<decltype(api.getLocalPlayerInventory)>(
            api.imageBase + kGetLocalPlayerInventory);
    api.getItemDefinition =
        reinterpret_cast<decltype(api.getItemDefinition)>(
            api.imageBase + kGetInventoryItemDef);
    api.for_eachCollection =
        reinterpret_cast<decltype(api.for_eachCollection)>(
            api.imageBase + kInventoryForEachItemCollection);
    api.getItemCount =
        reinterpret_cast<decltype(api.getItemCount)>(
            api.imageBase + kInventoryGetItemCount);
    api.setItemCount =
        reinterpret_cast<decltype(api.setItemCount)>(
            api.imageBase + kInventorySetItemCount);
    return true;
}

bool ReadCashNow(std::int64_t& amount, const char** error) {
    InventoryApi api;
    if (!BuildInventoryApi(api, error)) return false;

    InventoryItem* cash = nullptr;
    __try {
        void* inventory = api.getLocalPlayerInventory();
        if (!inventory) {
            if (error) *error = "本地玩家库存尚未就绪";
            return false;
        }
        const void* definition = api.getItemDefinition(kCashItemHash);
        if (!definition) {
            if (error) *error = "当前版本没有现金物品定义";
            return false;
        }
        FindItemCallback find{};
        find.result = &cash;
        find.nameHash = kCurrencyCashHash;
        find.invoke = reinterpret_cast<decltype(find.invoke)>(
            api.imageBase + kInventoryFindFirstItemCallback);
        api.for_eachCollection(inventory, definition, &find);
        if (!cash) {
            if (error) *error = "本地玩家库存中没有现金物品";
            return false;
        }
        amount = cash->quantity;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (error) *error = "读取现金库存时发生异常";
        return false;
    }
    if (amount < 0) {
        if (error) *error = "现金数量为负数，已拒绝读取";
        return false;
    }
    return true;
}

bool WriteCashNow(std::int64_t desired, std::int64_t& previous,
    std::int64_t& actual, const char** error) {
    InventoryApi api;
    if (!BuildInventoryApi(api, error)) return false;
    if (desired < 0 || desired > kMaxCash) {
        if (error) *error = "现金数量超出允许范围";
        return false;
    }

    InventoryItem* cash = nullptr;
    __try {
        void* inventory = api.getLocalPlayerInventory();
        if (!inventory) {
            if (error) *error = "本地玩家库存尚未就绪";
            return false;
        }
        const void* definition = api.getItemDefinition(kCashItemHash);
        if (!definition) {
            if (error) *error = "当前版本没有现金物品定义";
            return false;
        }
        FindItemCallback find{};
        find.result = &cash;
        find.nameHash = kCurrencyCashHash;
        find.invoke = reinterpret_cast<decltype(find.invoke)>(
            api.imageBase + kInventoryFindFirstItemCallback);
        api.for_eachCollection(inventory, definition, &find);
        if (!cash) {
            if (error) *error = "本地玩家库存中没有现金物品";
            return false;
        }
        previous = cash->quantity;
        DWORD oldProtect = 0;
        if (!VirtualProtect(&cash->quantity, sizeof(cash->quantity),
                PAGE_READWRITE, &oldProtect)) {
            if (error) *error = "无法写入现金库存";
            return false;
        }
        cash->quantity = desired;
        DWORD ignored = 0;
        VirtualProtect(&cash->quantity, sizeof(cash->quantity),
            oldProtect, &ignored);
        actual = cash->quantity;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (error) *error = "写入现金库存时发生异常";
        return false;
    }
    if (actual != desired) {
        if (error) *error = "现金写入后回读不一致";
        return false;
    }
    return true;
}

bool ReadWeaponCountNow(std::uint32_t weaponHash, int& count,
    const char** error) {
    InventoryApi api;
    if (!BuildInventoryApi(api, error)) return false;
    __try {
        void* inventory = api.getLocalPlayerInventory();
        if (!inventory) {
            if (error) *error = "本地玩家库存尚未就绪";
            return false;
        }
        count = api.getItemCount(
            reinterpret_cast<std::uint8_t*>(inventory) + 0x190, weaponHash);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (error) *error = "读取武器数量时发生异常";
        return false;
    }
    return true;
}

bool WriteWeaponCountNow(const Entity& ped, std::uint32_t weaponHash,
    int count, int& actual, const char** error) {
    InventoryApi api;
    if (!BuildInventoryApi(api, error)) return false;
    Entity handle = ped;
    __try {
        void* inventory = api.getLocalPlayerInventory();
        if (!inventory) {
            if (error) *error = "本地玩家库存尚未就绪";
            return false;
        }
        void* container = reinterpret_cast<std::uint8_t*>(inventory) + 0x190;
        api.setItemCount(container, &handle, weaponHash, count, 0);
        actual = api.getItemCount(container, weaponHash);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (error) *error = "写入武器数量时发生异常";
        return false;
    }
    return true;
}

struct ActionOutcome {
    std::atomic<bool> done{false};
    bool ok = false;
    int actual = 0;
    std::string error;
};

bool WaitForOutcome(const std::shared_ptr<ActionOutcome>& outcome,
    const char* timeoutMessage) {
    if (!Detail::VI::FlushActions(3000)) {
        SetActionError(timeoutMessage);
        return false;
    }
    if (!outcome->done.load(std::memory_order_acquire)) {
        SetActionError(timeoutMessage);
        return false;
    }
    if (!outcome->ok) {
        SetActionError(outcome->error.empty()
            ? "库存动作失败" : outcome->error);
        return false;
    }
    ClearActionError();
    return true;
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

void StoreWeaponSnapshot(std::uint32_t hash, int quantity, int actualQuantity,
    bool infiniteAmmo, bool dispatched, bool verified) {
    std::lock_guard lock(g_snapshotMutex);
    g_weapon.hash = hash;
    g_weapon.quantity = quantity;
    g_weapon.actualQuantity = actualQuantity;
    g_weapon.infiniteAmmo = infiniteAmmo;
    g_weapon.dispatched = dispatched;
    g_weapon.verified = verified;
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
        g_cash = {};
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
                const bool restored = Detail::VI::WorldClockReady()
                    ? Detail::VI::InvokeChecked(kPauseClock, previousClockPaused)
                    : Detail::VI::SetWorldClockPaused(previousClockPaused);
                if (!restored) {
                    XBase::Log::Warn(
                        "VI: 世界时钟对象未就绪，跳过恢复暂停状态");
                }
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
        g_cash = {};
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
        g_cash = {};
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
        std::int64_t cashAmount = 0;
        bool cashValid = false;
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
        InventoryApi cashApi;
        const bool cashAvailable = BuildInventoryApi(cashApi, nullptr);
        if (cashAvailable && ped.IsValid()) {
            const char* cashError = nullptr;
            cashValid = ReadCashNow(cashAmount, &cashError);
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

            g_cash.amount = cashAmount;
            g_cash.valid = cashValid;
            g_cash.available = cashAvailable;
            g_cash.updatedAtMs = g_player.updatedAtMs;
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

CashSnapshot GetCashSnapshot() {
    std::lock_guard lock(g_snapshotMutex);
    return g_cash;
}

bool SetCash(std::int64_t amount) {
    if (Stopping()) return false;
    if (amount < 0 || amount > kMaxCash) {
        SetActionError("现金数量超出允许范围");
        return false;
    }
    InventoryApi api;
    const char* inventoryError = nullptr;
    if (!BuildInventoryApi(api, &inventoryError)) {
        SetActionError(inventoryError ? inventoryError : "现金库存不可用");
        return false;
    }
    auto outcome = std::make_shared<ActionOutcome>();
    if (!Detail::VI::Queue([amount, outcome] {
        std::int64_t previous = 0;
        std::int64_t actual = 0;
        const char* error = nullptr;
        if (!WriteCashNow(amount, previous, actual, &error)) {
            outcome->error = error ? error : "写入现金失败";
            outcome->done.store(true, std::memory_order_release);
            return;
        }
        {
            std::lock_guard lock(g_snapshotMutex);
            g_cash.amount = actual;
            g_cash.valid = true;
            g_cash.available = true;
            g_cash.updatedAtMs = XBase::Platform::MonotonicMilliseconds();
        }
        outcome->ok = true;
        outcome->actual = static_cast<int>(std::min<std::int64_t>(
            actual, 0x7FFFFFFF));
        char message[128]{};
        std::snprintf(message, sizeof(message),
            "VI: 现金 %lld -> %lld（回读确认）",
            static_cast<long long>(previous),
            static_cast<long long>(actual));
        XBase::Log::Info(message);
        outcome->done.store(true, std::memory_order_release);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    return WaitForOutcome(outcome, "现金动作等待游戏线程超时");
}

bool AddCash(std::int64_t delta) {
    if (Stopping()) return false;
    if (delta == 0 || delta < -kMaxCash || delta > kMaxCash) {
        SetActionError("现金增量无效");
        return false;
    }
    InventoryApi api;
    const char* inventoryError = nullptr;
    if (!BuildInventoryApi(api, &inventoryError)) {
        SetActionError(inventoryError ? inventoryError : "现金库存不可用");
        return false;
    }
    auto outcome = std::make_shared<ActionOutcome>();
    if (!Detail::VI::Queue([delta, outcome] {
        std::int64_t current = 0;
        std::int64_t previous = 0;
        std::int64_t actual = 0;
        const char* error = nullptr;
        if (!ReadCashNow(current, &error)) {
            outcome->error = error ? error : "读取现金失败";
            outcome->done.store(true, std::memory_order_release);
            return;
        }
        const std::int64_t target = std::clamp<std::int64_t>(
            current + delta, 0, kMaxCash);
        if (!WriteCashNow(target, previous, actual, &error)) {
            outcome->error = error ? error : "写入现金失败";
            outcome->done.store(true, std::memory_order_release);
            return;
        }
        {
            std::lock_guard lock(g_snapshotMutex);
            g_cash.amount = actual;
            g_cash.valid = true;
            g_cash.available = true;
            g_cash.updatedAtMs = XBase::Platform::MonotonicMilliseconds();
        }
        outcome->ok = true;
        outcome->actual = static_cast<int>(std::min<std::int64_t>(
            actual, 0x7FFFFFFF));
        char message[160]{};
        std::snprintf(message, sizeof(message),
            "VI: 现金 %lld + %lld = %lld（回读确认）",
            static_cast<long long>(previous),
            static_cast<long long>(delta),
            static_cast<long long>(actual));
        XBase::Log::Info(message);
        outcome->done.store(true, std::memory_order_release);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    return WaitForOutcome(outcome, "现金动作等待游戏线程超时");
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
    StoreWeaponSnapshot(weaponHash, 0, 0, enabled, false, false);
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
        StoreWeaponSnapshot(weaponHash, 0, 0, enabled, ok, false);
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
    InventoryApi api;
    result.inventory = BuildInventoryApi(api, nullptr);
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
    InventoryApi inventoryApi;
    const char* inventoryReason = nullptr;
    const bool canInventory = BuildInventoryApi(inventoryApi, &inventoryReason);
    if (!canGive && !canInventory) {
        SetActionError(inventoryReason
            ? inventoryReason : "当前版本缺少武器发放与库存写入能力");
        return false;
    }
    StoreWeaponSnapshot(weaponHash, quantity, 0, false, false, false);
    auto outcome = std::make_shared<ActionOutcome>();
    if (!Detail::VI::Queue([weaponHash, quantity, canGive, canInventory, outcome] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            outcome->error = "本地 Ped 尚未就绪";
            outcome->done.store(true, std::memory_order_release);
            return;
        }
        // GIVE_ITEM 只负责把武器登记进背包；真正的数量与弹药由库存写入
        // 函数设置。SET_INVENTORY_ITEM_COUNT 对武器会因物品类型检查静默
        // 返回，所以这里直接走同一套库存读写函数，避免“假成功”。
        // 已存在的武器不重复登记，避免产生第二个物品实例。
        int existing = 0;
        const bool hasExisting = canInventory &&
            ReadWeaponCountNow(weaponHash, existing, nullptr) && existing > 0;
        const bool giveOk = canGive && !hasExisting &&
            Detail::VI::InvokeChecked(kGiveItem, ped, weaponHash, 1);
        int actual = 0;
        bool verified = false;
        const char* writeError = nullptr;
        bool writeOk = true;
        if (canInventory) {
            writeOk = WriteWeaponCountNow(
                ped, weaponHash, quantity, actual, &writeError);
            // 库存写入失败时再回读一次：GIVE_ITEM 可能已经成功登记物品，
            // 此时仍然按真实数量返回成功，而不是误报失败。
            if (!writeOk) {
                int fallback = 0;
                if (ReadWeaponCountNow(weaponHash, fallback, nullptr) &&
                    fallback > 0) {
                    actual = fallback;
                    writeOk = true;
                    writeError = nullptr;
                }
            }
            if (!writeOk) {
                outcome->error = writeError
                    ? writeError : "武器库存写入失败";
                StoreWeaponSnapshot(weaponHash, quantity, 0,
                    false, false, false);
                outcome->done.store(true, std::memory_order_release);
                return;
            }
            verified = true;
        } else {
            actual = quantity;
        }
        const bool dispatched = verified ? actual > 0 : giveOk;
        StoreWeaponSnapshot(
            weaponHash, quantity, actual, false, dispatched, verified);
        outcome->actual = actual;
        outcome->ok = dispatched;
        if (!dispatched) {
            outcome->error = verified
                ? "武器写入后背包数量仍为 0：物品定义不匹配或库存服务拒绝"
                : "GIVE_ITEM 调用失败，且当前版本不支持库存直接写入";
            outcome->done.store(true, std::memory_order_release);
            return;
        }
        char message[128]{};
        std::snprintf(message, sizeof(message),
            "VI: 武器 0x%08X 数量=%d，回读=%d（GIVE_ITEM=%s）",
            weaponHash, quantity, actual,
            hasExisting ? "skip" : (giveOk ? "ok" : "fail"));
        XBase::Log::Info(message);
        outcome->done.store(true, std::memory_order_release);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    return WaitForOutcome(outcome, "武器动作等待游戏线程超时");
}

bool SetWeaponAmmo(std::uint32_t weaponHash, int count) {
    if (Stopping()) return false;
    if (weaponHash == 0) {
        SetActionError("武器无效");
        return false;
    }
    count = std::clamp(count, 0, 100000);
    if (!RequireHandlers({kGetPlayerPed})) return false;
    const bool canNative = Detail::VI::Find(kSetInventoryItemCount) != nullptr;
    InventoryApi inventoryApi;
    const char* inventoryReason = nullptr;
    const bool canInventory = BuildInventoryApi(inventoryApi, &inventoryReason);
    if (!canNative && !canInventory) {
        SetActionError(inventoryReason
            ? inventoryReason : "当前版本缺少武器库存写入能力");
        return false;
    }
    StoreWeaponSnapshot(weaponHash, count, 0, false, false, false);
    auto outcome = std::make_shared<ActionOutcome>();
    if (!Detail::VI::Queue([weaponHash, count, canNative, canInventory, outcome] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            outcome->error = "本地 Ped 尚未就绪";
            outcome->done.store(true, std::memory_order_release);
            return;
        }
        int actual = 0;
        bool verified = false;
        const char* writeError = nullptr;
        bool ok = false;
        if (canInventory) {
            ok = WriteWeaponCountNow(
                ped, weaponHash, count, actual, &writeError);
            if (!ok) {
                int fallback = 0;
                if (ReadWeaponCountNow(weaponHash, fallback, nullptr) &&
                    fallback == count) {
                    actual = fallback;
                    ok = true;
                    writeError = nullptr;
                }
            }
            if (!ok) {
                outcome->error = writeError
                    ? writeError : "写入武器弹药失败";
                StoreWeaponSnapshot(weaponHash, count, 0,
                    false, false, false);
                outcome->done.store(true, std::memory_order_release);
                return;
            }
            verified = true;
            ok = actual == count;
        } else {
            ok = Detail::VI::InvokeChecked(
                kSetInventoryItemCount, ped, weaponHash, count);
            actual = count;
        }
        StoreWeaponSnapshot(
            weaponHash, count, actual, false, ok, verified);
        outcome->actual = actual;
        outcome->ok = ok;
        if (!ok) {
            outcome->error = verified
                ? "弹药写入后回读与目标不一致：物品定义不匹配或数量被游戏限制"
                : "设置弹药失败：库存 Native 被隔离或参数不兼容";
            outcome->done.store(true, std::memory_order_release);
            return;
        }
        char message[96]{};
        std::snprintf(message, sizeof(message),
            "VI: 武器 0x%08X 弹药目标=%d，回读=%d",
            weaponHash, count, actual);
        XBase::Log::Info(message);
        outcome->done.store(true, std::memory_order_release);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    return WaitForOutcome(outcome, "弹药动作等待游戏线程超时");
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
        if (!Detail::VI::InvokeChecked(
                kSetClockTime, hour, minute, second, fireEvent)) {
            SetActionError("设置时间失败：Native 调用未完成");
        }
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
        if (!Detail::VI::InvokeChecked(kAddClockTime, hours, minutes, seconds)) {
            SetActionError("推进时间失败：Native 调用未完成");
        }
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool PauseClock(bool paused) {
    if (Stopping()) return false;
    if (!RequireHandlers({kIsClockPaused})) return false;
    if (!Detail::VI::Queue([paused] {
        bool previousPaused = false;
        previousPaused = Detail::VI::Invoke<bool>(kIsClockPaused);

        if (Detail::VI::Find(kPauseClock) && Detail::VI::WorldClockReady()) {
            // 当前脚本线程 TLS 可用：走游戏原生，行为最完整。
            if (!Detail::VI::InvokeChecked(kPauseClock, paused)) {
                SetActionError("暂停时钟失败：Native 调用未完成");
                return;
            }
        } else {
            if (!Detail::VI::SetWorldClockPaused(paused)) {
                // 主菜单、加载或任务转场中世界时钟尚未建立；直接写入会
                // 解引用空指针，因此安全拒绝，不调用 PAUSE_CLOCK。
                SetClockUnavailable(
                    "世界时钟尚未就绪（主菜单、加载或任务转场中），已取消暂停操作");
                return;
            }
            XBase::Log::Info(paused
                ? "VI: 已直接同步世界时钟暂停状态"
                : "VI: 已直接同步世界时钟恢复状态");
        }
        g_clockUnavailableLogged.store(false, std::memory_order_release);

        // 只在成功暂停后记录需要恢复的状态；用户主动取消暂停时立即
        // 释放所有权，避免退出游戏时把时钟再次暂停（效果延续过长）。
        if (paused) {
            if (!g_clockPauseOwned.exchange(true, std::memory_order_acq_rel)) {
                g_clockPreviousPaused.store(
                    previousPaused, std::memory_order_release);
            }
        } else {
            g_clockPauseOwned.store(false, std::memory_order_release);
            g_clockPreviousPaused.store(false, std::memory_order_release);
        }
        ClearActionError();
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

} // namespace XBase::VI
