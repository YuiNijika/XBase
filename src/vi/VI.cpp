#include <XBase/VI.h>

#include "vi/NativeInvoker.h"

#include <XBase/Log.h>
#include <XBase/Platform.h>
#include <XBase/VIWebView.h>

#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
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

// 2026-11-30 对 Scarlett 1.0.2.1 的 handler 复核：
// 生命读写都是整数返回，SLOT 布局与旧版公开数据库标注的 float 版本不同。
constexpr std::uint64_t kGetEntityHealth = 0x158C3F087DC97878;
constexpr std::uint64_t kGetPedMaxHealth = 0x17CDB10CB8FF5BE9;
constexpr std::uint64_t kSetEntityHealth = 0x742054EA53D89812;
constexpr std::uint64_t kDoesEntityExist = 0xD1F0E9882BD42914;
constexpr std::uint64_t kSetPlayerInfiniteAmmo = 0x494358BE0455E1F9;
constexpr std::uint64_t kRefillAmmoInCurrentPedWeapon = 0x543FAA0BF5D54848;
constexpr std::uint64_t kGiveItem = 0x338DA2FB7665FB50;
constexpr std::uint64_t kSetInventoryItemCount = 0xEE189281A02E1E0F;
// 游戏脚本自己给 Ped 发武器的原生。反汇编 handler 得到的真实参数顺序是
// (Entity ped, BOOL equip, Hash weapon)，与数据库猜测的“武器在前”相反。
// 它直接写入 Ped 武器管理器，不经过物品目录/库存服务，因此不会被静默丢弃。
constexpr std::uint64_t kGiveWeaponToPed = 0x0C193C41D7E53FD3;
// Ped 对象 +0x1CC0 是武器管理器：+0x18 桶数组、+0x20 桶数量，
// 每个 16 字节节点为 {u32 Ped 索引, u32 武器句柄, void* next}。
constexpr std::uintptr_t kPedWeaponOwnerOffset = 0x1CC0;

constexpr std::uint64_t kGetStamina = 0x76C5574A88A5E358;
constexpr std::uint64_t kGetMaxStamina = 0x49EC11AA34BD501D;
constexpr std::uint64_t kGetStaminaDepletion = 0xA65F76A47DA0922A;
constexpr std::uint64_t kGetStaminaRecharge = 0x09CB540F1897814D;
constexpr std::uint64_t kSetStaminaDepletion = 0x7A276DB410A5C2DD;
constexpr std::uint64_t kSetStaminaRecharge = 0xC5754B5BCBA36066;

// Scarlett 1.0.2.1 库存布局。SET_INVENTORY_ITEM_COUNT 会先检查物品定义
// 的 [def+0x19] == 1，武器条目不满足该条件时会被静默跳过；因此武器计数
// 直接复用同一套库存读写函数，并在写入后回读确认。
constexpr std::uintptr_t kGetLocalPlayerInventory = 0x02EDE700;
constexpr std::uintptr_t kGetInventoryItemDef = 0x03338D40;
constexpr std::uintptr_t kInventoryForEachItemCollection = 0x02EB7360;
constexpr std::uintptr_t kInventoryFindFirstItemCallback = 0x02EB7310;
constexpr std::uintptr_t kInventoryGetItemCount = 0x000D15860;
constexpr std::uintptr_t kInventorySetItemCount = 0x001DE4920;
// GIVE_ITEM 使用的物品定义索引：count(u16) 与 24 字节记录数组指针。
// 记录 +0x00 是物品 hash，+0x08 是条目数组，+0x10 是 u16 条目数，按 hash
// 升序排列。发放前必须在这张表里命中，否则库存服务会静默丢弃。
constexpr std::uintptr_t kItemDefinitionCount = 0x0AA552B0;
constexpr std::uintptr_t kItemDefinitionArray = 0x0AA552A8;
// 库存物品定义表（0x20 字节记录）：记录的 +0x08 是定义对象，定义对象里
// +0x08 是子物品 hash 数组、+0x10 是 u16 子项数。getItemDefinition 就是从
// 这里二分查找，因此枚举这张表拿到的 key 才是库存事务认识的物品 hash。
constexpr std::uintptr_t kInventoryDefinitionTable = 0x0ABB75A0;
// 同一张表对象里还有一份 0x68 字节的完整物品目录（+0x58 数组、+0x60 u16
// 数量）。加物品事务会先在这份目录里按 hash 二分查找，查不到就静默返回；
// 武器目录键是 WEAPONSPEC_*，记录里的 0xE4DF46D5 属性再指向武器容器定义。
constexpr std::uintptr_t kItemCatalogueCount = 0x60;
constexpr std::uintptr_t kItemCatalogueArray = 0x58;
constexpr std::size_t kItemCatalogueStride = 0x68;
constexpr std::uint32_t kWeaponPropertyHash = 0xE4DF46D5;
// 0x3339ED0 是引擎自己的“目录键 → 物品定义”解析入口：先查 0x68 目录，
// 再取记录的 0xE4DF46D5 武器属性找到容器定义。加物品事务内部也走它，
// 因此返回值非空才算这个键真的能被发放。
constexpr std::uintptr_t kResolveCatalogueItem = 0x03339ED0;
constexpr std::uintptr_t kInventoryItemFromCollection = 0x02EB6CA0;
constexpr std::uint32_t kInventoryAnyFilter = 0xA1212100;
constexpr std::uint32_t kCashItemHash = 0x96F2DE61;
constexpr std::uint32_t kCurrencyCashHash = 0x7C407083;
constexpr std::int64_t kMaxCash = 1'000'000'000'000;

constexpr std::uint64_t kSetVehicleFixed = 0x562E51A9867EED7D;
constexpr std::uint64_t kSetVehicleEngineOn = 0x3465D18749B305EB;
constexpr std::uint64_t kSetVehiclePreset = 0x6641A3E95C5A9BCF;
constexpr std::uint64_t kAddVehicleRecipe = 0xF8D9720AB9633C40;
constexpr std::uint64_t kRemoveVehicleRecipe = 0xBAF45734DD937C4E;
constexpr std::uint64_t kSetVehicleExtra = 0xADABD80B915ED8C2;
constexpr std::uint64_t kSetVehicleDirtLevel = 0x116EA2F58A73CB9F;
constexpr std::uint64_t kGetEntityRotation = 0x3CD34B701F635079;
constexpr std::uint64_t kSetEntityRotation = 0x0121BBE16337CEB2;
constexpr std::uint64_t kGetEntityUpsideDown = 0xBE5526B5EF621C25;
constexpr std::uint64_t kGetEntityHeading = 0x91D0AAF83DCF226A;
constexpr std::uint64_t kGetEntityModel = 0x6DEF2C9A2589560C;
constexpr std::uint64_t kIsModelValid = 0xF848F103C6D37271;
constexpr std::uint64_t kIsModelAVehicle = 0xD21824F5CAB09D98;
constexpr std::uint64_t kRequestModel = 0x9DB903CF05D701C5;
constexpr std::uint64_t kHasModelLoaded = 0x622A2E49ED7C4747;
constexpr std::uint64_t kSetModelAsNoLongerNeeded = 0xD742B065B5269106;
constexpr std::uint64_t kRequestCollisionAtCoord = 0xAF2E76B07C5728E9;
constexpr std::uint64_t kSetEntityVisible = 0x37B27ED0E86B4B03;
constexpr std::uint64_t kIsEntityVisible = 0x805BFB3500369134;
constexpr std::uint64_t kSetPedCanRagdoll = 0xA95AB1D54ED7C88F;
constexpr std::uint64_t kSetPedLongBreath = 0xD7261ADD945BD73A;
constexpr std::uint64_t kSetVehicleTyresCanBurst = 0xCAEF901A142F5B16;
constexpr std::uint64_t kGetPedArmourMax = 0x9B2B5774602469A3;
constexpr std::uint64_t kSetPedArmour = 0xC3357AF4A6E5DEC9;
constexpr std::uint64_t kSetVehicleFuel = 0x27AF2B2CB362AC7B;
constexpr std::uint64_t kSetFocus = 0x99BABF1DDA091077;
constexpr std::uint64_t kClearFocus = 0x1B6C104179335083;
constexpr std::uint64_t kHasCollisionLoadedAtCoord = 0xEC63BA54940423B9;
constexpr std::uint64_t kGetGroundZForCoord = 0x9CE61954D5D63565;
constexpr std::uint64_t kSetEntityCoordsAndHeading = 0xA3DF0FC3F6E71CA9;
constexpr std::uint64_t kFreezeEntity = 0x294E68AB82610485;
constexpr std::uint64_t kIsEntityFrozen = 0xA848BFF0F7C2B682;
constexpr std::uint64_t kSetEntityCollision = 0xB7EC78A51FA7F137;
constexpr std::uint64_t kIsEntityCollisionDisabled = 0xF0BA562555D0522C;
constexpr std::uint64_t kSetEntityVelocity = 0x91692E90E3664484;
constexpr std::uint64_t kGetCameraRotation = 0xA7D6A859FDAD2D4A;
constexpr std::uint64_t kNitroFill = 0xF8608BD96BB7A1E7;

constexpr std::uint64_t kSetRank = 0xC9441974E6FA0BD7;
constexpr std::uint64_t kSetStat = 0x6A19A1115B220A20;
constexpr std::uint64_t kSetRelationship = 0xE511D254B392363D;
constexpr std::uint64_t kSetRelationshipGrade = 0x3F29BC097139E9E0;
constexpr std::uint64_t kGetRelationship = 0x90E741FD01D39097;
constexpr std::uint64_t kSetCriminalScore = 0x4FA3A918D3A62600;
constexpr std::uint64_t kGetCriminalLevel = 0x6FD083FFCF8D1155;
constexpr std::uint64_t kGetCriminalState = 0x8E7E5529D775CC9F;
constexpr std::uint64_t kResetCriminalRecord = 0xB99BA0E3611EFFBB;
constexpr std::uint64_t kTransitionCriminalRecord = 0x708516B9C4A33070;

constexpr std::uint64_t kSetClockTime = 0x04D21127C5AD3A60;
constexpr std::uint64_t kAddClockTime = 0x88FE2CC95483DAE3;
constexpr std::uint64_t kPauseClock = 0x6D40C881B2E5A6F3;
constexpr std::uint64_t kIsClockPaused = 0xE140157F368C1995;
constexpr std::uint64_t kGetClockHours = 0x3D4E6E6637D30DF7;
constexpr std::uint64_t kGetClockMinutes = 0x47DC2440B1E9DDCE;
constexpr std::uint64_t kGetClockSeconds = 0x9D4A0F7F49EFE541;
constexpr std::uint64_t kSetTimeScale = 0xAF7AB7A9697D509F;
constexpr std::uint64_t kGetWeather = 0xCBD0EB0DF539864D;
constexpr std::uint64_t kSetWeather = 0x5E2192A205C1C357;

constexpr std::uintptr_t kTimeScaleRequestRva = 0x06DD88F4;
constexpr std::uintptr_t kWeatherCountRva = 0x0AB45E80;
constexpr std::uintptr_t kWeatherTableRva = 0x0AB45EB8;
constexpr std::uintptr_t kWeatherFrozenRva = 0x0AB461D0;
constexpr std::uintptr_t kResolvePedRva = 0x0526E340;
constexpr std::uintptr_t kResolveInventoryComponentRva = 0x004DD470;
constexpr std::uintptr_t kResolveWeaponComponentRva = 0x052DA260;
constexpr std::uintptr_t kVehicleSpawnRequestRva = 0x04ABE250;
constexpr std::uintptr_t kEntityGuidRva = 0x002A6520;
constexpr std::uintptr_t kVehiclePoolRva = 0x0ABBE8C8;
constexpr std::uintptr_t kResolveEntityRva = 0x007BA630;
constexpr std::uintptr_t kNoRagdollComponentRva = 0x050F21C0;
constexpr std::uintptr_t kSetRagdollStateRva = 0x00EC7D40;
constexpr std::uintptr_t kBreathComponentRva = 0x05049640;
constexpr std::uintptr_t kBreathFallbackRva = 0x00A78F00;
constexpr std::uintptr_t kTyresComponentRva = 0x0515D910;
constexpr std::uintptr_t kVehiclePartComponentRva = 0x04E681D0;
constexpr std::uintptr_t kGetVehiclePartRva = 0x01244DC0;
constexpr std::uintptr_t kRelationshipObjectRva = 0x0A94B7A8;
constexpr std::uintptr_t kCashBalanceRva = 0x00B1EF00;
constexpr std::uintptr_t kCashGrantRva = 0x01BDFAB0;
constexpr std::uintptr_t kCashRewardVtableRva = 0x0670ED20;
constexpr std::uintptr_t kCashInvalidTransactionRva = 0x0AB3CD80;

constexpr std::uint32_t kCharacterHashes[] = {0x2FE5AF54, 0x257E5BAC};
constexpr std::uint32_t kCharacterScopes[] = {0xB3634B85, 0x25350E5C};
constexpr std::uint32_t kAttributeItems[] = {
    0x9DCAFF51, 0xBCE54899, 0x5370CE85, 0x3FCF821A};
constexpr std::uint32_t kNitroCategory = 0xCF237743;
constexpr std::uint32_t kNitroPart = 0x587B20F4;
constexpr std::uint32_t kCashRewardHash = 0x64C35A35;
constexpr std::int64_t kMaxTransactionCash = 10'000'000;
constexpr std::int64_t kCashBatch = 100'000;

constexpr std::uint64_t kRefreshIntervalMs = 400;
constexpr std::uint64_t kVehicleSpawnTimeoutMs = 20000;
constexpr std::uint64_t kVehicleSpawnPollMs = 100;
constexpr std::uint64_t kTeleportTimeoutMs = 12000;
constexpr std::uint64_t kTeleportVerifyDelayMs = 100;
constexpr float kTeleportVerifyDistance = 5.0f;
constexpr std::uint64_t kProgressStepMs = 1500;
constexpr std::uint64_t kRelationshipGradeDelayMs = 250;
constexpr std::uint64_t kCashTransactionTimeoutMs = 10000;
constexpr std::uint64_t kTransientIntervalMs = 16;
constexpr float kLongBreathSeconds = 100000.0f;
constexpr int kMaxArmourParts = 6;
constexpr float kMaxArmourValue = 100000.0f;
constexpr int kMaxAttributeRank = 100;
constexpr int kAttributeRankOffset = 30;
constexpr int kMaxRelationshipPoints = 100;
constexpr int kMaxCriminalLevel = 3;
constexpr int kMaxWantedLevel = 6;

constexpr std::uint32_t kStatKindPrimary = 0xE118B47Eu;
constexpr std::uint32_t kStatKindSecondary = 0x87F41B44u;
constexpr std::uint32_t kCriminalActionUp = 0xA03E7082u;
constexpr std::uint32_t kCriminalActionFromFour = 0x6D9937B9u;
constexpr std::uint32_t kCriminalActionDefault = 0x5BF31C91u;
constexpr float kCriminalFallbackScores[] = {
    -85.0f, -56.0f, -26.0f, 0.0f};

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
std::atomic<int> g_maxWantedLevel{6};
std::atomic<bool> g_clockPauseOwned{false};
std::atomic<bool> g_clockPreviousPaused{false};
std::atomic<bool> g_clockUnavailableLogged{false};
std::atomic<bool> g_refreshQueued{false};
std::atomic<bool> g_stopping{false};
std::atomic<std::uint64_t> g_lastRefreshMs{0};

std::mutex g_godMutex;
Entity g_lastGodPed;
Entity g_lastGodVehicle;

struct AmmoFlagState {
    bool valid = false;
    bool inventory = false;
    bool weapon = false;
    bool weaponValid = false;
};

struct StaminaState {
    bool active = false;
    Entity ped;
    float depletion = 0.0f;
    float recharge = 0.0f;
    bool haveOriginal = false;
    float originalDepletion = 0.0f;
    float originalRecharge = 0.0f;
};

struct WeatherState {
    bool valid = false;
    std::uint32_t previous = 0;
    std::uint32_t next = 0;
    float blend = 0.0f;
    bool frozen = false;
};

std::mutex g_modifierMutex;
Entity g_ammoPed;
AmmoFlagState g_ammoOriginal;
StaminaState g_stamina;
bool g_timeScaleOwned = false;
float g_originalTimeScale = 1.0f;
bool g_weatherOwned = false;
WeatherState g_originalWeather;

constexpr std::size_t kProtectionCount = 5;

struct ProtectionApplied {
    Entity entity;
    bool active = false;
    bool flag = false;
    float number = 0.0f;
    int state = 0;
};

std::mutex g_protectionMutex;
std::array<std::atomic<bool>, kProtectionCount> g_protectionDesired{};
std::array<ProtectionApplied, kProtectionCount> g_protectionApplied{};
std::atomic<float> g_noclipSpeed{10.0f};
std::atomic<std::uint64_t> g_lastNoclipMs{0};

enum class TeleportPhase {
    Idle,
    Loading,
    Verifying,
    Placed,
    Timeout,
    Cancelled,
    Failed,
};

const char* TeleportPhaseName(TeleportPhase phase) {
    switch (phase) {
    case TeleportPhase::Idle: return "idle";
    case TeleportPhase::Loading: return "loading";
    case TeleportPhase::Verifying: return "verifying";
    case TeleportPhase::Placed: return "placed";
    case TeleportPhase::Timeout: return "timeout";
    case TeleportPhase::Cancelled: return "cancelled";
    case TeleportPhase::Failed: return "failed";
    default: return "idle";
    }
}

struct TeleportWork {
    bool active = false;
    bool useVehicle = false;
    bool vehicleOnly = false;
    bool ground = false;
    bool moved = false;
    Entity ped;
    Entity entity;
    Vector3 target;
    float heading = 0.0f;
    std::uint64_t startedAtMs = 0;
    std::uint64_t placedAtMs = 0;
    unsigned readySamples = 0;
    TeleportPhase phase = TeleportPhase::Idle;
};

std::mutex g_teleportMutex;
TeleportWork g_teleport;
std::atomic<bool> g_teleportBusy{false};

struct LocationRecord {
    std::string name;
    Vector3 position;
    float heading = 0.0f;
};

std::mutex g_locationMutex;
std::vector<LocationRecord> g_locations;
bool g_locationsLoaded = false;

enum class ProgressPhase {
    Idle,
    Pending,
    Applied,
    Failed,
    CashPending,
    CashComplete,
    CashFailed,
};

const char* ProgressPhaseName(ProgressPhase phase) {
    switch (phase) {
    case ProgressPhase::Idle: return "idle";
    case ProgressPhase::Pending: return "pending";
    case ProgressPhase::Applied: return "applied";
    case ProgressPhase::Failed: return "failed";
    case ProgressPhase::CashPending: return "cashPending";
    case ProgressPhase::CashComplete: return "cashComplete";
    case ProgressPhase::CashFailed: return "cashFailed";
    default: return "idle";
    }
}

struct CriminalWork {
    bool active = false;
    int target = 0;
    int steps = 0;
    bool fallback = false;
    std::uint64_t startedAtMs = 0;
    std::uint64_t dueAtMs = 0;
};

struct CashTransactionWork {
    bool active = false;
    Entity ped;
    void* owner = nullptr;
    std::int64_t remaining = 0;
    std::int64_t expected = 0;
    std::uint64_t submittedAtMs = 0;
    std::uint32_t transaction = 0;
};

std::mutex g_progressMutex;
int g_pendingRelation = -1;
std::uint64_t g_relationDueAtMs = 0;
std::uintptr_t g_relationOwner = 0;
CriminalWork g_criminal[2];
CashTransactionWork g_cashTransaction;
ProgressPhase g_progressPhase = ProgressPhase::Idle;

enum class NitroPhase {
    Idle,
    Installing,
    Active,
    Restoring,
};

struct NitroState {
    Entity vehicle;
    std::uint32_t original = 0;
    NitroPhase phase = NitroPhase::Idle;
    std::uint64_t submittedAtMs = 0;
};

std::mutex g_nitroMutex;
NitroState g_nitro;
std::atomic<bool> g_nitroDesired{false};

std::atomic<bool> g_transientQueued{false};
std::atomic<std::uint64_t> g_lastTransientMs{0};

struct VehiclePreset {
    std::uint64_t model;
    const char* internalName;
    const char* displayName;
    std::size_t category;
};

constexpr VehiclePreset kVehiclePresets[] = {
#include "vi/vehicle_catalog.inc"
};

constexpr const char* kVehicleCategoriesZh[] = {
    "超跑", "跑车", "经典跑车", "肌肉车", "双门轿跑", "轿车",
    "紧凑型车", "SUV", "皮卡", "越野车", "厢型车", "摩托车",
    "自行车", "船艇", "直升机", "飞机", "应急车辆", "军用车辆",
    "卡车", "作业车辆", "工业车辆", "多功能车", "挂车", "列车", "其他",
};

constexpr const char* kVehicleCategoriesEn[] = {
    "Super", "Sports", "Sports Classics", "Muscle", "Coupes", "Sedans",
    "Compacts", "SUVs", "Pickups", "Off-Road", "Vans", "Motorcycles",
    "Bicycles", "Boats", "Helicopters", "Planes", "Emergency", "Military",
    "Trucks", "Service", "Industrial", "Utility", "Trailers", "Trains", "Other",
};

static_assert(std::size(kVehicleCategoriesZh) ==
    std::size(kVehicleCategoriesEn));

enum class SpawnPhase {
    Idle,
    Loading,
    Submitted,
    Detected,
    Ambiguous,
    Timeout,
    Rejected,
    Cancelled,
    PoolUnavailable,
    InvalidModel,
    Stopped,
};

const char* SpawnPhaseName(SpawnPhase phase) {
    switch (phase) {
    case SpawnPhase::Idle: return "idle";
    case SpawnPhase::Loading: return "loading";
    case SpawnPhase::Submitted: return "submitted";
    case SpawnPhase::Detected: return "detected";
    case SpawnPhase::Ambiguous: return "ambiguous";
    case SpawnPhase::Timeout: return "timeout";
    case SpawnPhase::Rejected: return "rejected";
    case SpawnPhase::Cancelled: return "cancelled";
    case SpawnPhase::PoolUnavailable: return "poolUnavailable";
    case SpawnPhase::InvalidModel: return "invalidModel";
    case SpawnPhase::Stopped: return "stopped";
    default: return "unknown";
    }
}

struct alignas(16) NativeVector3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float reserved = 0.0f;
};
static_assert(sizeof(NativeVector3) == 16);

struct alignas(16) VehicleSpawnRequest {
    std::uint64_t model{};
    std::uint32_t randomType{};
    std::uint32_t reserved0{};
    void* variation{};
    std::uint32_t variationHash{};
    std::int32_t region{-1};
    NativeVector3 position{};
    float heading{};
    float groundOffset{};
    std::uint8_t flags[0x18]{};
    float tuning{};
    float placementRadius{3.0f};
    std::uint64_t reserved1{};
    std::uint32_t modCapacity{9};
    std::uint32_t modCount{};
    std::uint32_t* mods{};
    std::uint32_t inlineMods[9]{};
    std::uint32_t reserved2[3]{};
    NativeVector3 rotation{};
    std::uint32_t scriptHash{};
    std::int32_t sourceIndex{-1};
    float extraTuning{};
    std::uint32_t reserved3{};
};
static_assert(sizeof(VehicleSpawnRequest) == 0xC0);
static_assert(offsetof(VehicleSpawnRequest, position) == 0x20);
static_assert(offsetof(VehicleSpawnRequest, mods) == 0x68);
static_assert(offsetof(VehicleSpawnRequest, inlineMods) == 0x70);
static_assert(offsetof(VehicleSpawnRequest, extraTuning) == 0xB8);

struct VehiclePool {
    std::uintptr_t storage{};
    std::uint32_t stride{};
    std::uint32_t capacity{};
    std::uint32_t used{};
    std::uint32_t reserved{};
    std::uintptr_t pages{};
    std::uint64_t freeHead{};
    std::uintptr_t slots{};
    std::uint32_t mask{};
    std::uint32_t padding{};
};
static_assert(sizeof(VehiclePool) == 0x38);
static_assert(offsetof(VehiclePool, slots) == 0x28);

struct VehicleSpawnWork {
    bool active = false;
    bool submitted = false;
    Entity ped;
    std::uint64_t model = 0;
    Vector3 target;
    float heading = 0.0f;
    std::uint64_t startedAtMs = 0;
    std::uint64_t submittedAtMs = 0;
    std::uint64_t nextPollMs = 0;
    std::uint32_t requestId = 0;
    VehiclePool pool;
    std::vector<std::uint32_t> before;
    SpawnPhase phase = SpawnPhase::Idle;
};

VehicleSpawnWork g_vehicleSpawn;
std::mutex g_vehicleSpawnStatusMutex;
VehicleSpawnStatus g_vehicleSpawnStatus;

void PublishVehicleSpawnStatus(const VehicleSpawnWork& work,
    const Entity& detected = {}) {
    std::lock_guard lock(g_vehicleSpawnStatusMutex);
    g_vehicleSpawnStatus.busy = work.active;
    g_vehicleSpawnStatus.submitted = work.submitted;
    g_vehicleSpawnStatus.detected = work.phase == SpawnPhase::Detected;
    g_vehicleSpawnStatus.model = work.model;
    g_vehicleSpawnStatus.vehicle = detected;
    g_vehicleSpawnStatus.state = SpawnPhaseName(work.phase);
    g_vehicleSpawnStatus.startedAtMs = work.startedAtMs;
}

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

void PublishArmourParts(int parts) {
    std::lock_guard lock(g_snapshotMutex);
    g_player.armourParts = parts;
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

bool VerifiedScarlettProfile() {
    const Detail::VI::GameProfile* profile = Detail::VI::Profile();
    return profile && profile->validated && profile->id == "scarlett-1.0.2.1";
}

template <typename T>
bool SafeRead(std::uintptr_t address, T& value) {
    if (!address) return false;
    __try {
        std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(T));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template <typename T>
bool SafeWrite(std::uintptr_t address, const T& value) {
    if (!address) return false;
    __try {
        DWORD oldProtect = 0;
        if (!VirtualProtect(reinterpret_cast<void*>(address), sizeof(T),
                PAGE_READWRITE, &oldProtect)) {
            return false;
        }
        std::memcpy(reinterpret_cast<void*>(address), &value, sizeof(T));
        DWORD ignored = 0;
        VirtualProtect(reinterpret_cast<void*>(address), sizeof(T),
            oldProtect, &ignored);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadAmmoFlags(const Entity& ped, AmmoFlagState& state) {
    if (!ped.IsValid() || !VerifiedScarlettProfile()) return false;
    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base) return false;
    __try {
        const auto resolvePed = reinterpret_cast<void* (*)(const Entity*)>(
            base + kResolvePedRva);
        Entity handle = ped;
        void* entity = resolvePed(&handle);
        if (!entity) return false;

        std::uint32_t componentId = 0;
        std::memcpy(&componentId,
            static_cast<std::uint8_t*>(entity) + 0x9C,
            sizeof(componentId));
        const auto resolveInventory = reinterpret_cast<void* (*)(std::uint32_t)>(
            base + kResolveInventoryComponentRva);
        const auto inventory = reinterpret_cast<std::uintptr_t>(
            resolveInventory(componentId));
        if (!inventory) return false;

        std::uint8_t inventoryFlags = 0;
        std::memcpy(&inventoryFlags,
            reinterpret_cast<const void*>(inventory + 0x44E),
            sizeof(inventoryFlags));
        state.inventory = (inventoryFlags & 1u) != 0;

        const auto resolveWeapon = reinterpret_cast<void* (*)(void*)>(
            base + kResolveWeaponComponentRva);
        const auto weapon = reinterpret_cast<std::uintptr_t>(
            resolveWeapon(entity));
        state.weaponValid = weapon != 0;
        state.weapon = false;
        if (weapon) {
            std::uint32_t weaponFlags = 0;
            std::memcpy(&weaponFlags,
                reinterpret_cast<const void*>(weapon + 0x15D4),
                sizeof(weaponFlags));
            state.weapon = (weaponFlags & (1u << 11)) != 0;
        }
        state.valid = true;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        state = {};
        return false;
    }
}

bool RestoreAmmoFlag(const Entity& ped, bool enabled) {
    if (!ped.IsValid() || !VerifiedScarlettProfile()) return false;
    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base) return false;
    __try {
        const auto resolvePed = reinterpret_cast<void* (*)(const Entity*)>(
            base + kResolvePedRva);
        Entity handle = ped;
        void* entity = resolvePed(&handle);
        if (!entity) return false;
        const auto resolveWeapon = reinterpret_cast<void* (*)(void*)>(
            base + kResolveWeaponComponentRva);
        const auto weapon = reinterpret_cast<std::uintptr_t>(
            resolveWeapon(entity));
        if (!weapon) return false;
        std::uint32_t flags = 0;
        std::memcpy(&flags,
            reinterpret_cast<const void*>(weapon + 0x15D4),
            sizeof(flags));
        flags = (flags & ~(1u << 11)) |
            (static_cast<std::uint32_t>(enabled) << 11);
        DWORD oldProtect = 0;
        if (!VirtualProtect(reinterpret_cast<void*>(weapon + 0x15D4),
                sizeof(flags), PAGE_READWRITE, &oldProtect)) {
            return false;
        }
        std::memcpy(reinterpret_cast<void*>(weapon + 0x15D4),
            &flags, sizeof(flags));
        DWORD ignored = 0;
        VirtualProtect(reinterpret_cast<void*>(weapon + 0x15D4),
            sizeof(flags), oldProtect, &ignored);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadTimeScale(float& value) {
    if (!VerifiedScarlettProfile()) return false;
    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base || !SafeRead(base + kTimeScaleRequestRva, value)) return false;
    return std::isfinite(value) && value > 0.0f;
}

std::vector<std::uint32_t> LoadedWeatherTypes() {
    std::vector<std::uint32_t> result;
    if (!VerifiedScarlettProfile()) return result;
    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base) return result;
    std::uint32_t count = 0;
    std::uintptr_t table = 0;
    if (!SafeRead(base + kWeatherCountRva, count) || count == 0 || count > 512) {
        return result;
    }
    if (!SafeRead(base + kWeatherTableRva, table) || !table) return result;
    result.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index) {
        std::uint32_t hash = 0;
        if (!SafeRead(table + static_cast<std::uintptr_t>(index) * 0x38, hash)) {
            result.clear();
            return result;
        }
        if (hash == 0) continue;
        if (std::find(result.begin(), result.end(), hash) == result.end()) {
            result.push_back(hash);
        }
    }
    return result;
}

bool ReadWeatherState(WeatherState& state) {
    if (!VerifiedScarlettProfile()) return false;
    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base) return false;
    std::uint8_t frozen = 0;
    if (!SafeRead(base + kWeatherFrozenRva, frozen)) return false;
    state.frozen = frozen != 0;
    state.valid = true;
    return true;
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

// item meta 索引记录：hash、保留字段、定义指针/标记，以及 +0x10 的 u16 集合数。
struct alignas(8) ItemDefinitionRecord {
    std::uint32_t hash;
    std::uint32_t reserved;
    std::uint64_t definition;
    std::uint16_t collectionCount;
    std::uint16_t padding;
    std::uint32_t tail;
};
static_assert(sizeof(ItemDefinitionRecord) == 0x18);
static_assert(offsetof(ItemDefinitionRecord, collectionCount) == 0x10);

struct InventoryApi {
    std::uintptr_t imageBase = 0;
    void* (*getLocalPlayerInventory)() = nullptr;
    const void* (*getItemDefinition)(std::uint32_t) = nullptr;
    void (*for_eachCollection)(
        void*, const void*, FindItemCallback*) = nullptr;
    std::int64_t (*getItemCount)(void*, std::uint32_t) = nullptr;
    void (*setItemCount)(
        void*, void*, std::uint32_t, std::int64_t, std::uint32_t) = nullptr;
    InventoryItem* (*itemFromCollection)(
        void*, std::uint16_t, std::uint32_t, std::uint32_t) = nullptr;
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

bool ExecutableRva(std::uintptr_t rva) {
    const std::uintptr_t base = Detail::VI::ImageBase();
    return base && IsExecutableAddress(base + rva, base);
}

std::uintptr_t ResolveEntityAddress(const Entity& entity) noexcept {
    if (!entity.IsValid() || !VerifiedScarlettProfile()) return 0;
    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base || !IsExecutableAddress(base + kResolveEntityRva, base)) return 0;
    __try {
        Entity copy = entity;
        const auto resolve = reinterpret_cast<std::uintptr_t (*)(const Entity*)>(
            base + kResolveEntityRva);
        return resolve(&copy);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

std::uintptr_t ResolveComponentAddress(
    const Entity& entity, std::uintptr_t getterRva) noexcept {
    if (!entity.IsValid() || !VerifiedScarlettProfile()) return 0;
    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base || !IsExecutableAddress(base + getterRva, base)) return 0;
    const std::uintptr_t address = ResolveEntityAddress(entity);
    std::uint32_t componentId = 0;
    if (!address || !SafeRead(address + 0x9C, componentId)) return 0;
    __try {
        const auto resolve = reinterpret_cast<std::uintptr_t (*)(std::uint32_t)>(
            base + getterRva);
        return resolve(componentId);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool ReadRagdollState(const Entity& entity, int& state) noexcept {
    const std::uintptr_t component =
        ResolveComponentAddress(entity, kNoRagdollComponentRva);
    std::uint32_t flags = 0;
    if (!component || !SafeRead(component + 0x4AC, flags)) return false;
    state = static_cast<int>(flags & 0xFu);
    return true;
}

bool ReadBreathLimit(const Entity& entity, float& limit) noexcept {
    const std::uintptr_t component =
        ResolveComponentAddress(entity, kBreathComponentRva);
    std::uintptr_t data = 0;
    if (component && SafeRead(component + 0x20, data) &&
        SafeRead(data + 0x1C, limit) && std::isfinite(limit)) {
        return true;
    }
    const std::uintptr_t base = Detail::VI::ImageBase();
    const std::uintptr_t address = ResolveEntityAddress(entity);
    if (!base || !address ||
        !IsExecutableAddress(base + kBreathFallbackRva, base)) {
        return false;
    }
    __try {
        const auto readLimit = reinterpret_cast<float (*)(void*)>(
            base + kBreathFallbackRva);
        limit = readLimit(reinterpret_cast<void*>(address));
        return std::isfinite(limit);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadVehiclePart(const Entity& entity, std::uint32_t category,
    std::uint32_t& part) noexcept {
    const std::uintptr_t base = Detail::VI::ImageBase();
    const std::uintptr_t address = ResolveEntityAddress(entity);
    std::uint32_t componentId = 0;
    if (!base || !address || !SafeRead(address + 0x9C, componentId) ||
        !ExecutableRva(kVehiclePartComponentRva) ||
        !ExecutableRva(kGetVehiclePartRva)) {
        return false;
    }
    __try {
        const auto readPart = reinterpret_cast<void (*)(std::uint32_t*,
            std::uint32_t, std::uint32_t)>(base + kGetVehiclePartRva);
        readPart(&part, componentId, category);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::size_t ProtectionIndex(Protection feature) {
    switch (feature) {
    case Protection::NoRagdoll: return 0;
    case Protection::Invisible: return 1;
    case Protection::LongBreath: return 2;
    case Protection::BulletproofTyres: return 3;
    case Protection::Noclip: return 4;
    default: return kProtectionCount;
    }
}

bool CaptureProtection(
    Protection feature, const Entity& entity, ProtectionApplied& state) {
    switch (feature) {
    case Protection::NoRagdoll:
        if (!ReadRagdollState(entity, state.state)) return false;
        break;
    case Protection::Invisible:
        if (!Detail::VI::Find(kIsEntityVisible)) return false;
        state.flag = Detail::VI::Invoke<bool>(kIsEntityVisible, entity);
        break;
    case Protection::LongBreath:
        if (!ReadBreathLimit(entity, state.number)) return false;
        break;
    case Protection::BulletproofTyres: {
        const std::uintptr_t component =
            ResolveComponentAddress(entity, kTyresComponentRva);
        std::uint32_t flags = 0;
        if (!component || !SafeRead(component + 0x10, flags)) return false;
        state.flag = (flags & 0x20u) != 0;
        break;
    }
    case Protection::Noclip:
        if (!Detail::VI::Find(kIsEntityFrozen) ||
            !Detail::VI::Find(kIsEntityCollisionDisabled)) {
            return false;
        }
        state.flag = !Detail::VI::Invoke<bool>(
            kIsEntityCollisionDisabled, entity);
        state.state =
            Detail::VI::Invoke<bool>(kIsEntityFrozen, entity) ? 1 : 0;
        break;
    default:
        return false;
    }
    state.entity = entity;
    state.active = true;
    return true;
}

bool EntityExists(const Entity& entity) {
    if (!entity.IsValid()) return false;
    if (!Detail::VI::Find(kDoesEntityExist)) return true;
    return Detail::VI::Invoke<bool>(kDoesEntityExist, entity);
}

void RestoreProtectionLocked(std::size_t index) {
    ProtectionApplied& state = g_protectionApplied[index];
    if (state.active && EntityExists(state.entity)) {
        switch (static_cast<Protection>(index)) {
        case Protection::NoRagdoll:
            if (ExecutableRva(kNoRagdollComponentRva) &&
                ExecutableRva(kSetRagdollStateRva)) {
                const std::uintptr_t component = ResolveComponentAddress(
                    state.entity, kNoRagdollComponentRva);
                const std::uintptr_t base = Detail::VI::ImageBase();
                if (component && base) {
                    __try {
                        reinterpret_cast<void (*)(void*, int)>(
                            base + kSetRagdollStateRva)(
                            reinterpret_cast<void*>(component), state.state);
                    } __except (EXCEPTION_EXECUTE_HANDLER) {
                    }
                }
            }
            break;
        case Protection::Invisible:
            Detail::VI::Invoke<void>(
                kSetEntityVisible, state.entity, state.flag);
            break;
        case Protection::LongBreath:
            Detail::VI::Invoke<void>(
                kSetPedLongBreath, state.entity, state.number);
            break;
        case Protection::BulletproofTyres:
            Detail::VI::Invoke<void>(
                kSetVehicleTyresCanBurst, state.entity, state.flag);
            break;
        case Protection::Noclip:
            Detail::VI::Invoke<void>(
                kSetEntityVelocity, state.entity, Vector3{});
            Detail::VI::Invoke<void>(
                kSetEntityCollision, state.entity, state.flag, true);
            Detail::VI::Invoke<void>(
                kFreezeEntity, state.entity, state.state != 0);
            g_lastNoclipMs.store(0, std::memory_order_release);
            break;
        default:
            break;
        }
    }
    state = {};
}

void NoclipMove(const Entity& entity) {
    Detail::VI::Invoke<void>(kFreezeEntity, entity, true);
    Detail::VI::Invoke<void>(kSetEntityCollision, entity, false, true);
    Detail::VI::Invoke<void>(kSetEntityVelocity, entity, Vector3{});
    if (XBase::VIWebView::IsVisible() ||
        g_teleportBusy.load(std::memory_order_acquire)) {
        return;
    }

    const HWND foreground = GetForegroundWindow();
    DWORD processId = 0;
    GetWindowThreadProcessId(foreground, &processId);
    if (processId != GetCurrentProcessId()) return;

    const auto key = [](int value) {
        return (GetAsyncKeyState(value) & 0x8000) ? 1.0f : 0.0f;
    };
    const float forward = key('W') - key('S');
    const float side = key('D') - key('A');
    const float up = key(VK_SPACE) - key(VK_CONTROL);
    const float length = std::sqrt(forward * forward + side * side + up * up);
    if (length <= 0.0f) return;

    const std::uint64_t now = XBase::Platform::MonotonicMilliseconds();
    const std::uint64_t previous =
        g_lastNoclipMs.exchange(now, std::memory_order_acq_rel);
    const float elapsed = previous
        ? std::min((now - previous) / 1000.0f, 0.05f) : 0.0f;
    g_lastNoclipMs.store(now, std::memory_order_release);
    if (elapsed <= 0.0f) return;

    const Vector3 rotation =
        Detail::VI::Invoke<Vector3>(kGetCameraRotation, 2);
    Vector3 position =
        Detail::VI::Invoke<Vector3>(kGetEntityCoords, entity, true);
    if (!std::isfinite(rotation.x) || !std::isfinite(rotation.z) ||
        !std::isfinite(position.x) || !std::isfinite(position.y) ||
        !std::isfinite(position.z)) {
        return;
    }

    const float yaw = rotation.z;
    const float pitch = rotation.x;
    const float speed = g_noclipSpeed.load(std::memory_order_acquire) *
        elapsed * (key(VK_SHIFT) ? 3.0f : 1.0f) / length;
    position.x += (-std::sin(yaw) * std::cos(pitch) * forward +
        std::cos(yaw) * side) * speed;
    position.y += (std::cos(yaw) * std::cos(pitch) * forward +
        std::sin(yaw) * side) * speed;
    position.z += (std::sin(pitch) * forward + up) * speed;
    Detail::VI::Invoke<void>(kSetEntityCoordsAndHeading, entity, position,
        Detail::VI::Invoke<float>(kGetEntityHeading, entity), false,
        std::int32_t{0}, 0.0f);
}

Entity ProtectionTarget(std::size_t index, const Entity& ped,
    const Entity& vehicle) {
    if (index == ProtectionIndex(Protection::BulletproofTyres)) return vehicle;
    if (index == ProtectionIndex(Protection::Noclip) && vehicle.IsValid()) {
        return vehicle;
    }
    return ped;
}

void TickProtections(const Entity& ped, const Entity& vehicle) {
    std::lock_guard lock(g_protectionMutex);
    for (std::size_t index = 0; index < kProtectionCount; ++index) {
        const Protection feature = static_cast<Protection>(index);
        const Entity target = ProtectionTarget(index, ped, vehicle);
        ProtectionApplied& state = g_protectionApplied[index];
        const bool wanted =
            g_protectionDesired[index].load(std::memory_order_acquire);
        if (!wanted || !target.IsValid() || state.entity != target) {
            RestoreProtectionLocked(index);
            if (!wanted) continue;
        }
        if (!target.IsValid() || !EntityExists(target)) continue;
        if (!state.active && !CaptureProtection(feature, target, state)) {
            continue;
        }
        switch (feature) {
        case Protection::NoRagdoll:
            Detail::VI::Invoke<void>(kSetPedCanRagdoll, target, false);
            break;
        case Protection::Invisible:
            Detail::VI::Invoke<void>(kSetEntityVisible, target, false);
            break;
        case Protection::LongBreath:
            Detail::VI::Invoke<void>(
                kSetPedLongBreath, target, kLongBreathSeconds);
            break;
        case Protection::BulletproofTyres:
            Detail::VI::Invoke<void>(kSetVehicleTyresCanBurst, target, false);
            break;
        case Protection::Noclip:
            NoclipMove(target);
            break;
        default:
            break;
        }
    }
}

void RestoreAllProtections() {
    std::lock_guard lock(g_protectionMutex);
    for (std::size_t index = 0; index < kProtectionCount; ++index) {
        g_protectionDesired[index].store(false, std::memory_order_release);
        RestoreProtectionLocked(index);
    }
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
            kInventoryGetItemCount, kInventorySetItemCount,
            kInventoryItemFromCollection}) {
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
    api.itemFromCollection =
        reinterpret_cast<decltype(api.itemFromCollection)>(
            api.imageBase + kInventoryItemFromCollection);
    return true;
}

bool ReadCashNow(std::int64_t& amount, const char** error,
    bool* missingItem = nullptr) {
    if (missingItem) *missingItem = false;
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
            if (missingItem) *missingItem = true;
            if (error) *error = "当前存档没有现金条目（余额为 0）；"
                "请先用交易式加现金或先在游戏内获得现金";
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
    std::int64_t& actual, const char** error, bool* missingItem = nullptr) {
    if (missingItem) *missingItem = false;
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
            if (missingItem) *missingItem = true;
            if (error) *error = "当前存档没有现金条目（余额为 0）；"
                "请先用交易式加现金或先在游戏内获得现金";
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

// 武器不是固定槽位里的 int，而是库存集合中的物品实例：
//   inventory(组件) -> 若干 collection -> item 实例（数量在 +0x18）
// 旧实现把武器 hash 当成 inventory+0x190 的哈希表键，键不存在时
// GET_ITEM_COUNT 返回 0，随后 SET_INVENTORY_ITEM_COUNT 又被服务层静默拒绝。
// 这里改为用游戏自己的定义表枚举集合，找到真实实例后直接写 +0x18。
struct WeaponItemScan {
    FindItemCallback callback;
    std::uint32_t target;
    InventoryItem* item;
    std::uint32_t matchedName;
    bool anyName;
};

InventoryApi* g_scanApi = nullptr;

bool ScanWeaponItemCallback(
    FindItemCallback* base, void* collection, std::uint32_t nameHash) {
    auto* scan = reinterpret_cast<WeaponItemScan*>(base);
    if (!scan || !g_scanApi || !collection) return false;
    if (!scan->anyName && nameHash != scan->target) return true;
    __try {
        auto* bytes = static_cast<std::uint8_t*>(collection);
        void* owner = *reinterpret_cast<void**>(bytes + 0x08);
        const auto index = *reinterpret_cast<std::uint16_t*>(bytes + 0x10);
        scan->item = g_scanApi->itemFromCollection(
            owner, index, nameHash, kInventoryAnyFilter);
        if (scan->item) {
            scan->matchedName = nameHash;
            return false;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

bool ScanDefinitionForWeapon(InventoryApi& api, void* inventory,
    const void* definition, std::uint32_t weaponHash,
    InventoryItem** item, std::uint32_t* matchedName = nullptr,
    bool anyName = false) {
    if (!definition || !inventory) return false;
    WeaponItemScan scan{};
    scan.callback.result = &scan.item;
    scan.callback.nameHash = weaponHash;
    scan.callback.invoke = &ScanWeaponItemCallback;
    scan.target = weaponHash;
    scan.anyName = anyName;
    g_scanApi = &api;
    __try {
        api.for_eachCollection(inventory, definition, &scan.callback);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_scanApi = nullptr;
        return false;
    }
    g_scanApi = nullptr;
    if (scan.item) {
        if (item) *item = scan.item;
        if (matchedName) *matchedName = scan.matchedName;
    }
    return scan.item != nullptr;
}

struct WeaponDefinitionCache {
    std::mutex mutex;
    // 缓存只在同一个武器规格下复用；不同武器共用全局缓存会把弹药写到
    // 上一把枪的实例上。
    std::uint32_t weaponKey = 0;
    const void* definition = nullptr;
    std::uint32_t definitionHash = 0;
    std::uint32_t nameHash = 0;
};

WeaponDefinitionCache g_weaponDefinition;

// 武器规格 hash（WEAPONSPEC_*）不是库存物品 hash。GIVE_ITEM 会拿参数去
// 物品定义表里二分查找，查不到就直接丢弃；真正能进背包的是配方
// （WEAPONRECIPE_*）或预设（WEAPONPRESET_*）。这里内置 20 把目录武器的
// 映射，未收录的规格会退回原 hash 并如实报告失败。
struct WeaponItemMapping {
    std::uint32_t spec;
    std::uint32_t item;
};

constexpr WeaponItemMapping kWeaponItems[] = {
    // 优先使用玩家向的 WEAPONPRESET_*_STANDARD：NPC 的 AMBIENT_* 配方
    // 只由 loadout 直接挂在 NPC 身上，不进玩家库存目录。
    {0x63701876, 0x6AD6A697}, // Duke 1922 / PISTOL_SERVICE_STANDARD
    {0x5875B5DC, 0x25DF60B3}, // Klose K17 / PISTOL_POLYMER_STANDARD
    {0x29EB8AE0, 0xA80C74D1}, // Kalinga .50 / PISTOL_FIFTYCAL_LPN
    {0x241C85A2, 0x09C23E69}, // Wortham W-10 / SMG_MICRO_STANDARD
    {0x42A2194A, 0x6238F88D}, // Schlamm DW-9 / SMG_COMBATPDW_KOLT
    {0x78F78BAD, 0x24DE69E6}, // AdB PD-90 / SMG_ASSAULT_STANDARD
    {0xF238661C, 0x097F53AD}, // Moreland 850 / SHOTGUN_PUMPACTION_STANDARD
    {0xA4C51AAE, 0xC7B68B95}, // Girardi Super400 / SHOTGUN_COMBAT_FCHAPTER
    {0x5DD5E66D, 0xBA1880BA}, // Kozlov KZ-59 / AUTORIFLE_ASSAULT_STANDARD
    {0x298D4E30, 0xAE11DBA5}, // Duke 556 / AUTORIFLE_CARBINE_STANDARD
    {0xD20C3144, 0xA010C03D}, // AdB FRA / AUTORIFLE_BATTLE_ERJON
    {0x2F824957, 0xFA6BE834}, // FF-SR / SNIPER_SERVICE_LPN
    {0xF6F083A9, 0x37C99354}, // FF-50 / SNIPER_HEAVY_PENT
    {0xD1882243, 0x636719B7}, // AdB M350 / HEAVY_COMBATMG_STANDARD
    {0x1FEF3CBD, 0x48F1A820}, // Hauners H-AT / LAUNCHED_RPG_STANDARD
    {0x9A605B86, 0xE079F2A8}, // Hillinger Boomer / COMPACTGL_STANDARD
    {0x7115D13A, 0x087C514F}, // Deever Tech GLR40 / GRENADE_STANDARD
    {0x29E48687, 0xFE3A3574}, // Baseball Bat / MELEE_BAT_WOOD
    {0xED6E6008, 0x75828886}, // Machete / MELEE_MACHETE_STANDARD
    {0x6B992EEE, 0xD3B62165}, // Hunting Knife / MELEE_KNIFE_HUNTER
};

std::uint32_t WeaponItemHashForSpec(std::uint32_t weaponSpecHash) {
    if (!weaponSpecHash) return 0;
    for (const WeaponItemMapping& entry : kWeaponItems) {
        if (entry.spec == weaponSpecHash) return entry.item;
    }
    return 0;
}

// GIVE_ITEM 的 worker 会先在 0x0AA552A8/_0x0AA552B0 这张 24 字节记录表里
// 二分查找物品 hash，找不到就静默返回。这里做同样的只读查询，用来在发放
// 前确认 hash 是否真的能进库存，而不是靠“试一次看看”。
bool ItemGiveTableContains(std::uint32_t hash, bool& known) {
    known = false;
    if (!hash) return false;
    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base) return false;
    __try {
        const auto count = *reinterpret_cast<const std::uint16_t*>(
            base + kItemDefinitionCount);
        const auto* array = *reinterpret_cast<std::uint8_t* const*>(
            base + kItemDefinitionArray);
        if (!array || count == 0 || count > 8192) return false;
        known = true;
        std::uint16_t low = 0;
        std::uint16_t high = count;
        while (low < high) {
            const std::uint16_t mid = static_cast<std::uint16_t>(
                (low + high) / 2);
            const std::uint32_t value =
                *reinterpret_cast<const std::uint32_t*>(
                    array + static_cast<std::size_t>(mid) * 0x18);
            if (value == hash) return true;
            if (value < hash) {
                low = static_cast<std::uint16_t>(mid + 1);
            } else {
                high = mid;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        known = false;
    }
    return false;
}

// 32 字节物品定义记录：+0x00 hash、+0x08 子项 hash 数组、+0x10 u16 子项数。
// GIVE_ITEM 走的是在线库存服务，本作单人档的物品索引表里没有武器条目；
// 引擎自己的加物品事务（SET_INVENTORY_ITEM_COUNT 内部使用的同一函数）才
// 是离线可用路径。它按“定义记录 key”操作，因此要先在这里定位武器所属定义。
struct ItemDefinitionEntry {
    std::uint32_t hash = 0;
    const std::uint8_t* definition = nullptr;
};

bool ReadItemDefinitionEntry(const std::uint8_t* array, std::uint16_t index,
    ItemDefinitionEntry& entry) {
    __try {
        const auto* record = array + static_cast<std::size_t>(index) * 0x20;
        entry.hash = *reinterpret_cast<const std::uint32_t*>(record);
        entry.definition = record + 0x08;
        return entry.hash != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::size_t EnumerateItemDefinitions(std::uintptr_t base,
    std::vector<ItemDefinitionEntry>& entries) {
    entries.clear();
    if (!base) return 0;
    const std::uint8_t* array = nullptr;
    std::uint16_t count = 0;
    __try {
        auto* table = *reinterpret_cast<std::uint8_t**>(
            base + kInventoryDefinitionTable);
        if (table) {
            count = *reinterpret_cast<const std::uint16_t*>(table + 0xB8);
            array = *reinterpret_cast<std::uint8_t* const*>(table + 0xB0);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    if (!array || count == 0 || count > 8192) return 0;
    entries.reserve(count);
    for (std::uint16_t index = 0; index < count; ++index) {
        ItemDefinitionEntry entry;
        if (ReadItemDefinitionEntry(array, index, entry)) {
            entries.push_back(entry);
        }
    }
    return entries.size();
}

// 定义记录 +0x08 存的是“属性对象指针”，属性对象 +0x08 才是
// {u32 key, u32 value} 数组、+0x10 是 u16 数量。早期实现把
// 记录 +0x08 当成属性对象本体，少了一层解引用，于是所有容器与子项
// 查询都读到无关内存，表现为“父物品永远是 0”。
const std::uint8_t* DefinitionProperties(const std::uint8_t* recordEntry) {
    if (!recordEntry) return nullptr;
    const std::uint8_t* properties = nullptr;
    __try {
        properties =
            *reinterpret_cast<const std::uint8_t* const*>(recordEntry);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        properties = nullptr;
    }
    return properties;
}

bool DefinitionContainsHash(const ItemDefinitionEntry& entry,
    std::uint32_t target) {
    if (!target) return false;
    const std::uint8_t* properties = DefinitionProperties(entry.definition);
    if (!properties) return false;
    __try {
        const auto count = *reinterpret_cast<const std::uint16_t*>(
            properties + 0x10);
        if (count == 0 || count > 512) return false;
        const auto* array = *reinterpret_cast<const std::uint32_t* const*>(
            properties + 0x08);
        if (!array) return false;
        for (std::uint16_t index = 0; index < count; ++index) {
            if (array[index * 2] == target ||
                array[index * 2 + 1] == target) {
                return true;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return false;
}

// 找到包含目标配方/规格 hash 的定义记录，返回记录的 key（即库存事务使用的
// 物品 hash）与可用定义指针。
std::uint32_t FindDefinitionContaining(
    const std::vector<ItemDefinitionEntry>& entries, std::uint32_t target,
    const std::uint8_t** definitionOut) {
    if (!target) return 0;
    for (const ItemDefinitionEntry& entry : entries) {
        if (DefinitionContainsHash(entry, target)) {
            if (definitionOut) *definitionOut = entry.definition;
            return entry.hash;
        }
    }
    return 0;
}

// 完整物品目录（0x68 字节记录）是否收录该 hash。事务内部用同一份目录做
// 二分查找，这里先查一遍，避免把不存在的 hash 交给事务白等。
bool ItemCatalogueContains(std::uintptr_t base, std::uint32_t hash) {
    if (!base || !hash) return false;
    bool found = false;
    __try {
        auto* table = *reinterpret_cast<std::uint8_t**>(
            base + kInventoryDefinitionTable);
        if (!table) return false;
        const auto count = *reinterpret_cast<const std::uint16_t*>(
            table + kItemCatalogueCount);
        auto* array = *reinterpret_cast<std::uint8_t* const*>(
            table + kItemCatalogueArray);
        if (!array || count == 0) return false;
        std::uint16_t low = 0;
        std::uint16_t high = count;
        while (low < high) {
            const std::uint16_t mid = static_cast<std::uint16_t>(
                (low + high) / 2);
            const auto* record =
                array + static_cast<std::size_t>(mid) * kItemCatalogueStride;
            const std::uint32_t key =
                *reinterpret_cast<const std::uint32_t*>(record);
            if (key == hash) {
                found = true;
                break;
            }
            if (key < hash) {
                low = static_cast<std::uint16_t>(mid + 1);
            } else {
                high = mid;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        found = false;
    }
    return found;
}

// 目录键是否真能被引擎的加物品事务解析出容器定义。事务内部第一步就是
// 0x3339ED0，解析失败会直接静默返回，所以这个检查等价于“键可用”。
bool CatalogueKeyResolvable(std::uint32_t key) {
    if (!key) return false;
    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base) return false;
    void* definition = nullptr;
    __try {
        using ResolveFn = void* (*)(std::uint32_t, void*);
        auto resolve =
            reinterpret_cast<ResolveFn>(base + kResolveCatalogueItem);
        definition = resolve(key, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        definition = nullptr;
    }
    return definition != nullptr;
}

const std::uint8_t* ResolveContainerDefinition(std::uint32_t container) {
    if (!container) return nullptr;
    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base) return nullptr;
    const std::uint8_t* definition = nullptr;
    __try {
        using ResolveFn = void* (*)(std::uint32_t);
        auto resolve =
            reinterpret_cast<ResolveFn>(base + kGetInventoryItemDef);
        definition = static_cast<const std::uint8_t*>(resolve(container));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        definition = nullptr;
    }
    return definition;
}

struct WeaponItemCandidate {
    std::uint32_t key = 0;
    std::uint32_t container = 0;
    bool resolvable = false;
    bool containerMatches = false;
};

// 收集所有可能发放这把枪的目录键：内置映射的预设、武器规格本身，以及
// 目录里带 0xE4DF46D5 武器属性、容器定义包含预设/规格的记录键。
void CollectWeaponItemCandidates(std::uint32_t preset, std::uint32_t spec,
    std::vector<WeaponItemCandidate>& out) {
    out.clear();
    const auto pushUnique = [&out](std::uint32_t key, std::uint32_t container,
                                bool containerMatches) {
        if (!key) return;
        for (const WeaponItemCandidate& item : out) {
            if (item.key == key) return;
        }
        WeaponItemCandidate item;
        item.key = key;
        item.container = container;
        item.containerMatches = containerMatches;
        item.resolvable = CatalogueKeyResolvable(key);
        out.push_back(item);
    };
    if (preset) pushUnique(preset, 0, false);
    if (spec && spec != preset) pushUnique(spec, 0, false);

    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base) return;
    __try {
        auto* table = *reinterpret_cast<std::uint8_t**>(
            base + kInventoryDefinitionTable);
        if (!table) return;
        const auto count = *reinterpret_cast<const std::uint16_t*>(
            table + kItemCatalogueCount);
        auto* array = *reinterpret_cast<std::uint8_t* const*>(
            table + kItemCatalogueArray);
        if (!array || count == 0 || count > 8192) return;
        for (std::uint16_t index = 0; index < count; ++index) {
            const auto* record = array +
                static_cast<std::size_t>(index) * kItemCatalogueStride;
            const std::uint32_t key =
                *reinterpret_cast<const std::uint32_t*>(record);
            const std::uint8_t* properties =
                DefinitionProperties(record + 0x08);
            if (!key || !properties) continue;
            const auto propertyCount = *reinterpret_cast<
                const std::uint16_t*>(properties + 0x10);
            if (propertyCount == 0 || propertyCount > 512) continue;
            const auto* propertyArray = *reinterpret_cast<
                const std::uint32_t* const*>(properties + 0x08);
            if (!propertyArray) continue;
            std::uint32_t container = 0;
            for (std::uint16_t slot = 0; slot < propertyCount; ++slot) {
                if (propertyArray[slot * 2] == kWeaponPropertyHash) {
                    container = propertyArray[slot * 2 + 1];
                    break;
                }
            }
            if (!container) continue;
            const std::uint8_t* containerDefinition =
                ResolveContainerDefinition(container);
            if (!containerDefinition) continue;
            const ItemDefinitionEntry entry{container, containerDefinition};
            const bool matches = DefinitionContainsHash(entry, preset) ||
                DefinitionContainsHash(entry, spec);
            if (matches) pushUnique(key, container, true);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
}

// 先按“引擎可解析 + 容器命中”排序，再按可解析排序；全部不可解析时
// 返回空，调用方应立即报错而不是白等 4 秒。
std::vector<std::uint32_t> RankWeaponItemCandidates(
    std::vector<WeaponItemCandidate> candidates) {
    std::stable_sort(candidates.begin(), candidates.end(),
        [](const WeaponItemCandidate& left, const WeaponItemCandidate& right) {
            const int leftScore =
                (left.resolvable ? 2 : 0) + (left.containerMatches ? 1 : 0);
            const int rightScore =
                (right.resolvable ? 2 : 0) + (right.containerMatches ? 1 : 0);
            return leftScore > rightScore;
        });
    std::vector<std::uint32_t> keys;
    for (const WeaponItemCandidate& item : candidates) {
        if (item.resolvable) keys.push_back(item.key);
    }
    return keys;
}

// 发放彻底失败时打印目录里“带武器属性”的前几条记录：键、容器、容器前
// 几个子项，以及是否包含目标预设/规格。下一次定位就能直接读出正确键。
void LogWeaponCatalogueSample(std::uint32_t preset, std::uint32_t spec,
    std::size_t limit) {
    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base) return;
    __try {
        auto* table = *reinterpret_cast<std::uint8_t**>(
            base + kInventoryDefinitionTable);
        if (!table) return;
        const auto count = *reinterpret_cast<const std::uint16_t*>(
            table + kItemCatalogueCount);
        auto* array = *reinterpret_cast<std::uint8_t* const*>(
            table + kItemCatalogueArray);
        if (!array || count == 0 || count > 8192) return;
        std::size_t shown = 0;
        std::uint32_t withWeapon = 0;
        for (std::uint16_t index = 0; index < count && shown < limit;
             ++index) {
            const auto* record = array +
                static_cast<std::size_t>(index) * kItemCatalogueStride;
            const std::uint32_t key =
                *reinterpret_cast<const std::uint32_t*>(record);
            const std::uint8_t* properties =
                DefinitionProperties(record + 0x08);
            if (!key || !properties) continue;
            const auto propertyCount = *reinterpret_cast<
                const std::uint16_t*>(properties + 0x10);
            if (propertyCount == 0 || propertyCount > 512) continue;
            const auto* propertyArray = *reinterpret_cast<
                const std::uint32_t* const*>(properties + 0x08);
            if (!propertyArray) continue;
            std::uint32_t container = 0;
            for (std::uint16_t slot = 0; slot < propertyCount; ++slot) {
                if (propertyArray[slot * 2] == kWeaponPropertyHash) {
                    container = propertyArray[slot * 2 + 1];
                    break;
                }
            }
            if (!container) continue;
            ++withWeapon;
            const std::uint8_t* containerDefinition =
                ResolveContainerDefinition(container);
            if (!containerDefinition) continue;
            const std::uint8_t* containerProperties =
                DefinitionProperties(containerDefinition);
            if (!containerProperties) continue;
            const auto childCount = *reinterpret_cast<const std::uint16_t*>(
                containerProperties + 0x10);
            const auto* childArray = *reinterpret_cast<
                const std::uint32_t* const*>(containerProperties + 0x08);
            if (!childArray || childCount > 512) continue;
            const ItemDefinitionEntry entry{container, containerDefinition};
            const bool matches = DefinitionContainsHash(entry, preset) ||
                DefinitionContainsHash(entry, spec);
            char line[384]{};
            int used = std::snprintf(line, sizeof(line),
                "VI:   目录 0x%08X 容器 0x%08X 子项 %u%s",
                key, container, static_cast<unsigned>(childCount),
                matches ? "（命中）" : "");
            for (std::uint16_t slot = 0;
                 slot < childCount && slot < 4; ++slot) {
                if (used < 0 ||
                    static_cast<std::size_t>(used) >= sizeof(line)) {
                    break;
                }
                const int written = std::snprintf(line + used,
                    sizeof(line) - static_cast<std::size_t>(used),
                    " 0x%08X=0x%08X", childArray[slot * 2],
                    childArray[slot * 2 + 1]);
                if (written < 0) break;
                used += written;
            }
            if (used > 0) XBase::Log::Info(line);
            ++shown;
        }
        char summary[160]{};
        std::snprintf(summary, sizeof(summary),
            "VI: 目录共 %u 条，带武器属性 %u 条，已展示 %zu 条",
            static_cast<unsigned>(count), withWeapon, shown);
        XBase::Log::Info(summary);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        XBase::Log::Warn("VI: 目录采样读取异常");
    }
}

// 引擎加物品事务：rcx = inventory+0x190、rdx = &Entity、r8d = 物品 hash、
// r9 = 数量、栈参 = 标志。它按“需要多少就补多少”处理，不检查可堆叠位。
bool AddInventoryItemNow(InventoryApi& api, void* inventory, const Entity& ped,
    std::uint32_t itemHash, int count, const char** error) {
    if (!api.setItemCount || !inventory || !itemHash || count <= 0) {
        if (error) *error = "库存加物品接口不可用";
        return false;
    }
    __try {
        Entity local = ped;
        auto* map = static_cast<std::uint8_t*>(inventory) + 0x190;
        api.setItemCount(map, &local, itemHash, count, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (error) *error = "库存加物品时发生异常";
        return false;
    }
}

// 直接读库存哈希表里的物品数量。库存事务和 getItemDefinition 用的是同一套
// 物品 hash，因此这里既能用来确认事务是否真的落地，也能在实例扫描失败时
// 兜底判断“物品已存在但定义表没暴露实例”。
bool InventoryItemCountNow(InventoryApi& api, void* inventory,
    std::uint32_t itemHash, std::int64_t& count) {
    count = 0;
    if (!api.getItemCount || !inventory || !itemHash) return false;
    __try {
        auto* map = static_cast<std::uint8_t*>(inventory) + 0x190;
        count = api.getItemCount(map, itemHash);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// 单独封装，避免在带 C++ 对象展开的函数里直接写 __try（MSVC C2712）。
void* LocalPlayerInventoryNow(InventoryApi& api) {
    void* inventory = nullptr;
    __try {
        inventory = api.getLocalPlayerInventory();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        inventory = nullptr;
    }
    return inventory;
}

// Ped 武器管理器当前登记了多少把武器。GIVE_WEAPON_TO_PED 是延迟生效的，
// 发放前后各取一次快照，只有“本 Ped 的武器句柄数增加”才算真正成功，
// 避免把原生调用当成发放成功。
struct PedWeaponOwnerSnapshot {
    bool valid = false;
    int pedIndex = 0;
    int buckets = 0;
    int weapons = 0;
    std::uint32_t lastHandle = 0;
    std::uintptr_t owner = 0;
};

PedWeaponOwnerSnapshot SnapshotPedWeapons(const Entity& ped) {
    PedWeaponOwnerSnapshot snapshot;
    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base || !ped.IsValid()) return snapshot;
    __try {
        const auto resolvePed = reinterpret_cast<void* (*)(void*)>(
            base + kResolvePedRva);
        Entity handle = ped;
        auto* object = static_cast<std::uint8_t*>(resolvePed(&handle));
        if (!object) return snapshot;
        snapshot.pedIndex = static_cast<int>(
            *reinterpret_cast<const std::uint32_t*>(object + 0x9C));
        auto* owner = object + kPedWeaponOwnerOffset;
        snapshot.owner = reinterpret_cast<std::uintptr_t>(owner);
        const std::int32_t buckets =
            *reinterpret_cast<const std::int32_t*>(owner + 0x20);
        auto* array = *reinterpret_cast<std::uint8_t* const*>(owner + 0x18);
        if (buckets <= 0 || buckets > 8192 || !array) return snapshot;
        snapshot.buckets = buckets;
        snapshot.valid = true;
        for (std::int32_t index = 0; index < buckets; ++index) {
            auto* node =
                *reinterpret_cast<std::uint8_t* const*>(array + index * 8);
            int guard = 0;
            while (node && guard++ < 4096) {
                const auto key =
                    *reinterpret_cast<const std::uint32_t*>(node);
                const auto value =
                    *reinterpret_cast<const std::uint32_t*>(node + 4);
                if (key == static_cast<std::uint32_t>(snapshot.pedIndex)) {
                    ++snapshot.weapons;
                    snapshot.lastHandle = value;
                }
                node = *reinterpret_cast<std::uint8_t* const*>(node + 8);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        snapshot.valid = false;
    }
    return snapshot;
}

// 发放失败时打印武器管理器头部，便于确认版本偏移是否变化。
void LogWeaponOwnerBlock(std::uintptr_t owner) {
    if (!owner) return;
    char line[384]{};
    int used = std::snprintf(line, sizeof(line), "VI: 武器管理器 %p",
        reinterpret_cast<void*>(owner));
    __try {
        for (int index = 0; index < 8; ++index) {
            if (used < 0 ||
                static_cast<std::size_t>(used) >= sizeof(line)) {
                break;
            }
            const auto value =
                *reinterpret_cast<const std::uint64_t*>(owner + index * 8);
            const int written = std::snprintf(line + used,
                sizeof(line) - static_cast<std::size_t>(used), " %016llX",
                static_cast<unsigned long long>(value));
            if (written < 0) break;
            used += written;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        XBase::Log::Warn("VI: 武器管理器读取异常");
        return;
    }
    XBase::Log::Warn(line);
}

// 按库存哈希表写数量：引擎会把绝对值换算成增量，0 表示删除。
bool WriteWeaponCountViaMap(InventoryApi& api, void* inventory,
    const Entity& ped, std::uint32_t itemHash, int count, int& actual,
    const char** error) {
    actual = 0;
    if (!api.setItemCount || !inventory || !itemHash) {
        if (error) *error = "库存哈希表接口不可用";
        return false;
    }
    __try {
        auto* map = static_cast<std::uint8_t*>(inventory) + 0x190;
        Entity local = ped;
        api.setItemCount(map, &local, itemHash, count, 0);
        const std::int64_t after = api.getItemCount(map, itemHash);
        actual = static_cast<int>(std::min<std::int64_t>(
            after, std::numeric_limits<int>::max()));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (error) *error = "写入库存哈希表时发生异常";
        return false;
    }
    if (actual != count) {
        if (error) *error = "库存哈希表写入后回读不一致";
        return false;
    }
    return true;
}

// 失败诊断：把库存里真实存在的物品 hash 和它们的子项 hash 打到日志里。
// 有了这份清单，下一次就不必再靠猜“配方还是预设才是物品键”。
void LogDefinitionChildren(const ItemDefinitionEntry& entry,
    std::uint32_t limit) {
    const std::uint8_t* properties = DefinitionProperties(entry.definition);
    if (!properties) return;
    __try {
        const auto count = *reinterpret_cast<const std::uint16_t*>(
            properties + 0x10);
        const auto* array = *reinterpret_cast<const std::uint32_t* const*>(
            properties + 0x08);
        if (!array || count == 0 || count > 512) return;
        const std::uint32_t shown =
            count < limit ? count : limit;
        char line[192]{};
        int used = std::snprintf(line, sizeof(line),
            "VI:   子项[%u/%u]", static_cast<unsigned>(shown),
            static_cast<unsigned>(count));
        for (std::uint32_t index = 0; index < shown; ++index) {
            if (used < 0 || static_cast<std::size_t>(used) >= sizeof(line)) break;
            const int written = std::snprintf(line + used,
                sizeof(line) - static_cast<std::size_t>(used),
                " 0x%08X=0x%08X", array[index * 2], array[index * 2 + 1]);
            if (written < 0) break;
            used += written;
        }
        XBase::Log::Info(line);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        XBase::Log::Warn("VI:   子项读取异常");
    }
}

void LogInventoryDiagnostics() {
    InventoryApi api;
    if (!BuildInventoryApi(api, nullptr)) return;
    void* inventory = LocalPlayerInventoryNow(api);
    if (!inventory) return;
    std::vector<ItemDefinitionEntry> entries;
    if (EnumerateItemDefinitions(Detail::VI::ImageBase(), entries) == 0) return;
    XBase::Log::Info("VI: 库存诊断开始，列出非空物品条目");
    int shown = 0;
    for (const ItemDefinitionEntry& entry : entries) {
        std::int64_t count = 0;
        if (!InventoryItemCountNow(api, inventory, entry.hash, count) ||
            count <= 0) {
            continue;
        }
        char line[128]{};
        std::snprintf(line, sizeof(line),
            "VI:   库存条目 0x%08X = %lld", entry.hash,
            static_cast<long long>(count));
        XBase::Log::Info(line);
        LogDefinitionChildren(entry, 6);
        if (++shown >= 24) {
            XBase::Log::Info("VI: 库存诊断已截断（最多 24 条）");
            break;
        }
    }
    XBase::Log::Info("VI: 库存诊断结束");
}

InventoryItem* FindWeaponItem(InventoryApi& api, void* inventory,
    std::uint32_t weaponHash, std::uint32_t* definitionHash,
    const char** error, std::uint32_t* nameHashOut = nullptr,
    std::uint32_t extraCandidate = 0) {
    if (!inventory) {
        if (error) *error = "本地玩家库存尚未就绪";
        return nullptr;
    }
    std::scoped_lock lock(g_weaponDefinition.mutex);
    InventoryItem* item = nullptr;
    std::uint32_t matchedName = 0;

    // 已确认过的真实定义：后续弹药读写直接复用，避免每次重复查找。
    // 必须同时校验武器规格，否则读写 A 枪弹药会命中 B 枪的缓存实例。
    if (g_weaponDefinition.definition &&
        g_weaponDefinition.weaponKey == weaponHash) {
        if (ScanDefinitionForWeapon(api, inventory,
                g_weaponDefinition.definition, 0, &item, &matchedName, true)) {
            if (definitionHash) {
                *definitionHash = g_weaponDefinition.definitionHash;
            }
            if (nameHashOut) *nameHashOut = matchedName;
            return item;
        }
    }

    // 依次尝试“配方/预设 hash”和“规格 hash”。配方命中时，实例名是第三级
    // 物品名，不能再用规格 hash 精确匹配，因此统一走 anyName 扫描。
    const std::uint32_t itemHash = WeaponItemHashForSpec(weaponHash);
    const std::uint32_t candidates[3] = {itemHash, extraCandidate, weaponHash};
    for (std::size_t index = 0; index < 3; ++index) {
        const std::uint32_t candidate = candidates[index];
        if (!candidate) continue;
        bool duplicate = false;
        for (std::size_t previous = 0; previous < index; ++previous) {
            if (candidates[previous] == candidate) duplicate = true;
        }
        if (duplicate) continue;
        const void* definition = api.getItemDefinition(candidate);
        if (!definition) {
            // 重试期间同一条缺失会连续出现，按武器节流，避免刷屏。
            static std::mutex logMutex;
            static std::unordered_map<std::uint32_t, ULONGLONG> lastLogged;
            bool shouldLog = false;
            {
                std::lock_guard lock(logMutex);
                const ULONGLONG now = GetTickCount64();
                const auto it = lastLogged.find(weaponHash);
                if (it == lastLogged.end() || now - it->second > 10000) {
                    lastLogged[weaponHash] = now;
                    shouldLog = true;
                }
            }
            if (shouldLog) {
                char message[128]{};
                std::snprintf(message, sizeof(message),
                    "VI: 物品定义表缺少 0x%08X（武器 0x%08X），无法扫描实例",
                    candidate, weaponHash);
                XBase::Log::Warn(message);
            }
            continue;
        }
        if (ScanDefinitionForWeapon(api, inventory, definition, candidate,
                &item, &matchedName, true)) {
            g_weaponDefinition.weaponKey = weaponHash;
            g_weaponDefinition.definition = definition;
            g_weaponDefinition.definitionHash = candidate;
            g_weaponDefinition.nameHash = matchedName;
            if (definitionHash) *definitionHash = candidate;
            if (nameHashOut) *nameHashOut = matchedName;
            return item;
        }
    }
    if (error) *error = "背包中没有该武器实例";
    return nullptr;
}

bool WriteWeaponCountToItem(InventoryItem* item, int count, int& actual,
    const char** error) {
    actual = 0;
    if (!item) {
        if (error) *error = "背包中没有该武器实例";
        return false;
    }
    __try {
        DWORD oldProtect = 0;
        if (!VirtualProtect(
                &item->quantity, sizeof(item->quantity),
                PAGE_READWRITE, &oldProtect)) {
            if (error) *error = "无法写入武器库存";
            return false;
        }
        item->quantity = count;
        DWORD ignored = 0;
        VirtualProtect(&item->quantity, sizeof(item->quantity),
            oldProtect, &ignored);
        actual = static_cast<int>(item->quantity);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (error) *error = "写入武器数量时发生异常";
        return false;
    }
    if (actual != count) {
        if (error) *error = "武器数量写入后回读不一致";
        return false;
    }
    return true;
}

bool WriteWeaponCountNowEx(std::uint32_t weaponHash, int count, int& actual,
    std::uint32_t* definitionHash, std::uint32_t* nameHash,
    const char** error, std::uint32_t extraCandidate = 0) {
    InventoryApi api;
    if (!BuildInventoryApi(api, error)) return false;
    actual = 0;
    __try {
        void* inventory = api.getLocalPlayerInventory();
        if (!inventory) {
            if (error) *error = "本地玩家库存尚未就绪";
            return false;
        }
        InventoryItem* item = FindWeaponItem(
            api, inventory, weaponHash, definitionHash, error, nameHash,
            extraCandidate);
        if (!item) {
            if (error) *error = "背包中没有该武器实例";
            return false;
        }
        return WriteWeaponCountToItem(item, count, actual, error);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (error) *error = "写入武器数量时发生异常";
        return false;
    }
}

// 事务提交后物品可能挂在“父物品”定义下，而不是预设 hash 自己的定义。
// 直接把整张定义表扫一遍，用规格/预设 hash 精确匹配实例名。找到后把定义
// 写进缓存，后续弹药读写就走快路径。
struct WeaponInstanceHit {
    InventoryItem* item = nullptr;
    const void* definition = nullptr;
    std::uint32_t definitionHash = 0;
    std::uint32_t nameHash = 0;
};

bool FindWeaponInstanceEverywhere(InventoryApi& api, void* inventory,
    std::uint32_t weaponHash, std::uint32_t itemHash, WeaponInstanceHit& hit) {
    if (!inventory) return false;
    std::vector<ItemDefinitionEntry> entries;
    if (EnumerateItemDefinitions(Detail::VI::ImageBase(), entries) == 0) {
        return false;
    }
    const std::uint32_t targets[2] = {itemHash, weaponHash};
    for (const ItemDefinitionEntry& entry : entries) {
        for (const std::uint32_t target : targets) {
            if (!target) continue;
            InventoryItem* item = nullptr;
            std::uint32_t name = 0;
            if (!ScanDefinitionForWeapon(api, inventory, entry.definition,
                    target, &item, &name, false)) {
                continue;
            }
            hit.item = item;
            hit.definition = entry.definition;
            hit.definitionHash = entry.hash;
            hit.nameHash = name;
            return true;
        }
    }
    return false;
}

void CacheWeaponDefinition(std::uint32_t weaponHash,
    const WeaponInstanceHit& hit) {
    std::scoped_lock lock(g_weaponDefinition.mutex);
    g_weaponDefinition.weaponKey = weaponHash;
    g_weaponDefinition.definition = hit.definition;
    g_weaponDefinition.definitionHash = hit.definitionHash;
    g_weaponDefinition.nameHash = hit.nameHash;
}

bool WriteWeaponCountNow(const Entity& ped, std::uint32_t weaponHash,
    int count, int& actual, const char** error) {
    (void)ped;
    return WriteWeaponCountNowEx(
        weaponHash, count, actual, nullptr, nullptr, error);
}

struct ActionOutcome {
    std::atomic<bool> done{false};
    bool ok = false;
    int actual = 0;
    bool missingItem = false;
    std::string error;
};

bool WaitForOutcome(const std::shared_ptr<ActionOutcome>& outcome,
    const char* timeoutMessage) {
    if (!Detail::VI::FlushActions(3000)) {
        SetActionError(timeoutMessage);
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() +
        std::chrono::seconds(4);
    while (!outcome->done.load(std::memory_order_acquire) &&
        std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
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

struct PendingWeaponGive {
    std::mutex mutex;
    bool active = false;
    std::uint32_t weaponHash = 0;
    std::uint32_t itemHash = 0;
    std::uint32_t containerHash = 0;
    // 同一把枪可能有多个目录键，逐个提交并验证，避免在错误的键上
    // 空等到超时。
    std::vector<std::uint32_t> candidates;
    std::size_t candidateIndex = 0;
    bool submitted = false;
    ULONGLONG lastSubmitAt = 0;
    // GIVE_WEAPON_TO_PED 是延迟生效的，必须记录发放前的武器句柄数才能判断
    // 这次调用到底有没有把武器加进武器管理器。
    int nativeAttempts = 0;
    int nativeWeapons = -1;
    ULONGLONG nativeLastAttempt = 0;
    int quantity = 0;
    ULONGLONG deadline = 0;
    ULONGLONG nextAttempt = 0;
    std::shared_ptr<ActionOutcome> outcome;
    std::string lastError;
};

PendingWeaponGive g_pendingWeaponGive;

bool PendingWeaponGiveActive() {
    std::lock_guard lock(g_pendingWeaponGive.mutex);
    return g_pendingWeaponGive.active;
}

void TickPendingWeaponGiveOnGameThread();

void QueueWeaponGiveRetry(std::uint32_t weaponHash, int quantity,
    std::uint32_t itemHash, std::uint32_t containerHash,
    const std::vector<std::uint32_t>& candidates, bool submitted,
    const std::shared_ptr<ActionOutcome>& outcome, const char* error) {
    {
        std::lock_guard lock(g_pendingWeaponGive.mutex);
        g_pendingWeaponGive.active = true;
        g_pendingWeaponGive.weaponHash = weaponHash;
        g_pendingWeaponGive.itemHash = itemHash;
        g_pendingWeaponGive.containerHash = containerHash;
        g_pendingWeaponGive.candidates = candidates;
        g_pendingWeaponGive.candidateIndex = 0;
        g_pendingWeaponGive.submitted = submitted;
        g_pendingWeaponGive.lastSubmitAt = 0;
        g_pendingWeaponGive.nativeAttempts = 0;
        g_pendingWeaponGive.nativeWeapons = -1;
        g_pendingWeaponGive.nativeLastAttempt = 0;
        g_pendingWeaponGive.quantity = quantity;
        g_pendingWeaponGive.deadline = GetTickCount64() + 4000;
        g_pendingWeaponGive.nextAttempt = GetTickCount64() + 80;
        g_pendingWeaponGive.outcome = outcome;
        g_pendingWeaponGive.lastError =
            error ? error : "库存尚未生成该武器";
    }
    // 菜单线程会阻塞在等待结果上，不能依赖 Refresh() 驱动重试；
    // 由游戏线程自己排下一次检查。
    Detail::VI::Queue([] { TickPendingWeaponGiveOnGameThread(); });
}

bool ApplyInvincible(const Entity& entity, bool enabled) {
    if (!entity.IsValid()) return false;
    Detail::VI::Invoke<void>(kSetEntityInvincible, entity, enabled);
    return true;
}

void FinishTeleportOnGameThread(TeleportPhase phase) {
    {
        std::lock_guard lock(g_teleportMutex);
        g_teleport.active = false;
        g_teleport.phase = phase;
    }
    g_teleportBusy.store(false, std::memory_order_release);
    Detail::VI::Invoke<void>(kClearFocus);
}

void StartTeleportOnGameThread(const Entity& ped, const Entity& entity,
    const Vector3& target, float heading, bool ground, bool useVehicle,
    bool vehicleOnly) {
    const std::uint64_t now = XBase::Platform::MonotonicMilliseconds();
    Detail::VI::Invoke<void>(kSetFocus, target, Vector3{});
    Detail::VI::Invoke<void>(kRequestCollisionAtCoord, target);
    {
        std::lock_guard lock(g_teleportMutex);
        g_teleport.active = true;
        g_teleport.useVehicle = useVehicle;
        g_teleport.vehicleOnly = vehicleOnly;
        g_teleport.ground = ground;
        g_teleport.moved = false;
        g_teleport.ped = ped;
        g_teleport.entity = entity;
        g_teleport.target = target;
        g_teleport.heading = heading;
        g_teleport.startedAtMs = now;
        g_teleport.placedAtMs = 0;
        g_teleport.readySamples = 0;
        g_teleport.phase = TeleportPhase::Loading;
    }
    g_teleportBusy.store(true, std::memory_order_release);
}

void TickTeleportOnGameThread() {
    TeleportWork work;
    {
        std::lock_guard lock(g_teleportMutex);
        work = g_teleport;
    }
    if (!work.active) return;

    const std::uint64_t now = XBase::Platform::MonotonicMilliseconds();
    const Entity ped = GetPlayerPed();
    if (!ped.IsValid() || ped != work.ped) {
        FinishTeleportOnGameThread(TeleportPhase::Cancelled);
        return;
    }
    const Entity vehicle = Detail::VI::Invoke<Entity>(
        kGetVehiclePedIsIn, ped, false);
    const Entity expected = work.vehicleOnly
        ? vehicle
        : (work.useVehicle && vehicle.IsValid() ? vehicle : ped);
    if (!expected.IsValid() || expected != work.entity ||
        !EntityExists(work.entity)) {
        FinishTeleportOnGameThread(TeleportPhase::Cancelled);
        return;
    }
    if (now - work.startedAtMs > kTeleportTimeoutMs) {
        FinishTeleportOnGameThread(TeleportPhase::Timeout);
        return;
    }
    if (work.moved) {
        if (now - work.placedAtMs < kTeleportVerifyDelayMs) return;
        const Vector3 after = Detail::VI::Invoke<Vector3>(
            kGetEntityCoords, work.entity, true);
        const float dx = after.x - work.target.x;
        const float dy = after.y - work.target.y;
        const float dz = after.z - work.target.z;
        const bool verified = std::isfinite(dx) && std::isfinite(dy) &&
            std::isfinite(dz) &&
            std::sqrt(dx * dx + dy * dy + dz * dz) < kTeleportVerifyDistance;
        FinishTeleportOnGameThread(
            verified ? TeleportPhase::Placed : TeleportPhase::Failed);
        return;
    }

    Detail::VI::Invoke<void>(kRequestCollisionAtCoord, work.target);
    if (work.ground) {
        Vector3 probe = work.target;
        probe.z = std::max(probe.z, 1000.0f);
        float ground = 0.0f;
        Vector3 normal;
        if (!Detail::VI::Invoke<bool>(
                kGetGroundZForCoord, probe, &ground, &normal) ||
            !std::isfinite(ground)) {
            return;
        }
        work.target.z = ground +
            (work.entity == work.ped ? 0.5f : 1.0f);
    }
    if (!Detail::VI::Invoke<bool>(
            kHasCollisionLoadedAtCoord, work.target)) {
        work.readySamples = 0;
        std::lock_guard lock(g_teleportMutex);
        g_teleport.readySamples = 0;
        return;
    }
    if (++work.readySamples < 3 || now - work.startedAtMs < 200) {
        std::lock_guard lock(g_teleportMutex);
        g_teleport.readySamples = work.readySamples;
        g_teleport.target = work.target;
        return;
    }

    Detail::VI::Invoke<void>(kSetEntityCoordsAndHeading, work.entity,
        work.target, work.heading, false, std::int32_t{0}, 0.0f);
    work.moved = true;
    work.placedAtMs = now;
    work.phase = TeleportPhase::Verifying;
    {
        std::lock_guard lock(g_teleportMutex);
        g_teleport = work;
    }
}

std::filesystem::path LocationPath() {
    const DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (size == 0 || size > 32768) return {};
    std::wstring directory(size, L'\0');
    const DWORD length = GetEnvironmentVariableW(
        L"LOCALAPPDATA", directory.data(), size);
    if (length == 0 || length >= size) return {};
    directory.resize(length);
    return std::filesystem::path(directory) / L"XBase" / L"XMenuVI" /
        L"locations.txt";
}

bool ValidLocationName(const std::string& name) {
    return !name.empty() && name.size() < 128 &&
        name.find_first_not_of(" \t") != std::string::npos &&
        name.find_first_of("\r\n\0", 0, 3) == std::string::npos;
}

bool ReadLocationFile(const std::filesystem::path& path,
    std::vector<LocationRecord>& locations) {
    std::error_code error;
    const bool exists = std::filesystem::exists(path, error);
    if (error) return false;
    if (!exists) {
        locations.clear();
        return true;
    }
    std::ifstream stream(path, std::ios::binary);
    stream.imbue(std::locale::classic());
    std::string header;
    if (!std::getline(stream, header) || header != "XMENU_VI_LOCATIONS 1") {
        return false;
    }
    std::vector<LocationRecord> loaded;
    while (stream >> std::ws && stream.peek() != std::char_traits<char>::eof()) {
        LocationRecord record;
        if (!(stream >> std::quoted(record.name) >> record.position.x >>
                record.position.y >> record.position.z >> record.heading) ||
            !ValidLocationName(record.name) ||
            !std::isfinite(record.position.x) ||
            !std::isfinite(record.position.y) ||
            !std::isfinite(record.position.z) ||
            !std::isfinite(record.heading) ||
            std::any_of(loaded.begin(), loaded.end(),
                [&](const LocationRecord& existing) {
                    return existing.name == record.name;
                })) {
            return false;
        }
        loaded.push_back(std::move(record));
    }
    if (stream.bad()) return false;
    locations = std::move(loaded);
    return true;
}

bool WriteLocationFile(const std::filesystem::path& path,
    const std::vector<LocationRecord>& locations) {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return false;
    auto temporary = path;
    temporary += L".tmp." + std::to_wstring(GetCurrentProcessId());
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        stream.imbue(std::locale::classic());
        stream << "XMENU_VI_LOCATIONS 1\n" <<
            std::setprecision(std::numeric_limits<float>::max_digits10);
        for (const LocationRecord& record : locations) {
            stream << std::quoted(record.name) << ' ' << record.position.x
                << ' ' << record.position.y << ' ' << record.position.z
                << ' ' << record.heading << '\n';
        }
        stream.flush();
        if (!stream) return false;
    }
    if (MoveFileExW(temporary.c_str(), path.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    std::filesystem::remove(temporary, error);
    return false;
}

bool EnsureLocationsLoadedLocked() {
    if (g_locationsLoaded) return true;
    const std::filesystem::path path = LocationPath();
    if (path.empty()) return false;
    if (!ReadLocationFile(path, g_locations)) return false;
    g_locationsLoaded = true;
    return true;
}

bool SaveLocationRecord(const LocationRecord& record) {
    if (!ValidLocationName(record.name)) return false;
    std::lock_guard lock(g_locationMutex);
    if (!EnsureLocationsLoadedLocked()) return false;
    std::vector<LocationRecord> updated = g_locations;
    const auto existing = std::find_if(updated.begin(), updated.end(),
        [&](const LocationRecord& item) { return item.name == record.name; });
    if (existing == updated.end()) updated.push_back(record);
    else *existing = record;
    if (!WriteLocationFile(LocationPath(), updated)) return false;
    g_locations = std::move(updated);
    g_locationsLoaded = true;
    return true;
}

std::uintptr_t RelationshipObject() {
    const std::uintptr_t base = Detail::VI::ImageBase();
    std::uintptr_t object = 0;
    if (!base || !SafeRead(base + kRelationshipObjectRva, object)) return 0;
    return object;
}

bool SubmitRelationship(int points, std::uintptr_t object) noexcept {
    int high = 0;
    int low = 0;
    std::uint8_t blocked = 0;
    if (!object || !SafeRead(object + 0x188, high) ||
        !SafeRead(object + 0x18C, low) ||
        !SafeRead(object + 0x191, blocked)) {
        return false;
    }
    __try {
        __try {
            *reinterpret_cast<int*>(object + 0x188) = std::max(high, points);
            *reinterpret_cast<int*>(object + 0x18C) = std::min(low, points);
            *reinterpret_cast<std::uint8_t*>(object + 0x191) = 0;
            Detail::VI::Invoke<void>(
                kSetRelationship, points, std::uint32_t{0});
        } __finally {
            *reinterpret_cast<int*>(object + 0x188) = high;
            *reinterpret_cast<int*>(object + 0x18C) = low;
            *reinterpret_cast<std::uint8_t*>(object + 0x191) = blocked;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SubmitRelationshipGrade(int grade, std::uintptr_t object) noexcept {
    std::uint8_t blocked = 0;
    if (!object || !SafeRead(object + 0x191, blocked)) return false;
    __try {
        __try {
            *reinterpret_cast<std::uint8_t*>(object + 0x191) = 0;
            Detail::VI::Invoke<void>(kSetRelationshipGrade, grade);
        } __finally {
            *reinterpret_cast<std::uint8_t*>(object + 0x191) = blocked;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct CashReward {
    std::uint32_t hash;
    float amount;
    std::uint32_t flags;
};

struct RewardRequest {
    std::uintptr_t vtable;
    std::uint64_t context;
    std::uint32_t type;
    std::uint32_t flags;
    std::uint32_t reason;
    std::uint32_t reserved;
    std::uint32_t capacity;
    std::uint32_t count;
    CashReward* rewards;
    std::uint32_t extraCapacity;
    std::uint32_t extraCount;
    void* extra;
};

static_assert(sizeof(CashReward) == 12);
static_assert(sizeof(RewardRequest) == 0x40);
static_assert(offsetof(RewardRequest, rewards) == 0x28);

bool ReadCashBalanceNow(void* owner, std::int64_t& amount) noexcept {
    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base || !owner ||
        !IsExecutableAddress(base + kCashBalanceRva, base)) {
        return false;
    }
    __try {
        const auto readBalance = reinterpret_cast<std::int64_t (*)(
            void*, std::uint32_t, std::uint32_t)>(base + kCashBalanceRva);
        amount = readBalance(owner, kCurrencyCashHash, kCashItemHash);
        return amount >= 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool GrantCashNow(void* owner, std::int64_t amount,
    std::uint32_t& transaction) noexcept {
    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base || !owner ||
        !IsExecutableAddress(base + kCashGrantRva, base)) {
        return false;
    }
    CashReward reward{kCashRewardHash, static_cast<float>(amount), 0};
    RewardRequest request{base + kCashRewardVtableRva, 0, 0xBC9403C8u, 0,
        0xE9458527u, 0, 1, 1, &reward, 0, 0, nullptr};
    __try {
        const auto grant = reinterpret_cast<void (*)(
            void*, std::uint32_t*, const RewardRequest*, std::uint8_t)>(
            base + kCashGrantRva);
        grant(owner, &transaction, &request, 2);
        std::uint32_t invalid = 0;
        return SafeRead(base + kCashInvalidTransactionRva, invalid) &&
            transaction != invalid;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SubmitCashBatch(CashTransactionWork& work) {
    std::int64_t before = 0;
    if (!ReadCashBalanceNow(work.owner, before)) return false;
    const std::int64_t amount = std::min<std::int64_t>(
        work.remaining, kCashBatch);
    if (amount <= 0 || before > std::numeric_limits<std::int64_t>::max() -
            amount) {
        return false;
    }
    work.expected = before + amount;
    if (!GrantCashNow(work.owner, amount, work.transaction)) return false;
    work.remaining -= amount;
    work.submittedAtMs = XBase::Platform::MonotonicMilliseconds();
    return true;
}

void TickProgressOnGameThread() {
    int points = -1;
    std::uintptr_t owner = 0;
    {
        std::lock_guard lock(g_progressMutex);
        if (g_pendingRelation >= 0 &&
            XBase::Platform::MonotonicMilliseconds() >= g_relationDueAtMs) {
            points = g_pendingRelation;
            owner = g_relationOwner;
            g_pendingRelation = -1;
        }
    }
    if (points >= 0) {
        const int grade = points < 21 ? 0 : points < 61 ? 1 :
            points < 86 ? 2 : 3;
        bool applied = false;
        if (RelationshipObject() == owner &&
            SubmitRelationshipGrade(grade, owner)) {
            const float actual =
                Detail::VI::Invoke<float>(kGetRelationship);
            applied = std::isfinite(actual) &&
                std::abs(actual - points) < 0.5f;
        }
        std::lock_guard lock(g_progressMutex);
        g_progressPhase = applied ? ProgressPhase::Applied
                                  : ProgressPhase::Failed;
    }

    for (int character = 0; character < 2; ++character) {
        CriminalWork record;
        {
            std::lock_guard lock(g_progressMutex);
            record = g_criminal[character];
        }
        if (!record.active) continue;
        const std::uint64_t now = XBase::Platform::MonotonicMilliseconds();
        if (now < record.dueAtMs) continue;
        const int actual = Detail::VI::Invoke<int>(
            kGetCriminalLevel, kCharacterHashes[character]);
        const int mapped = actual == 2 ? 0 : actual == 4 ? 1 :
            actual == 5 ? 2 : actual == 7 ? 3 : -1;
        if (mapped == record.target) {
            std::lock_guard lock(g_progressMutex);
            g_criminal[character].active = false;
            g_progressPhase = ProgressPhase::Applied;
        } else if (mapped < 0 || record.fallback ||
            now - record.startedAtMs > 20000) {
            std::lock_guard lock(g_progressMutex);
            g_criminal[character].active = false;
            g_progressPhase = ProgressPhase::Failed;
        } else if (record.steps >= 6) {
            Detail::VI::Invoke<void>(kSetCriminalScore,
                kCharacterHashes[character],
                kCriminalFallbackScores[record.target]);
            std::lock_guard lock(g_progressMutex);
            g_criminal[character].fallback = true;
            g_criminal[character].dueAtMs = now + kProgressStepMs;
        } else {
            if (Detail::VI::Invoke<int>(kGetCriminalState,
                    kCharacterHashes[character]) == 3) {
                Detail::VI::Invoke<void>(kResetCriminalRecord,
                    kCharacterHashes[character], 0);
            }
            const std::uint32_t action = mapped < record.target
                ? kCriminalActionUp
                : (actual == 4 ? kCriminalActionFromFour
                               : kCriminalActionDefault);
            Detail::VI::Invoke<void>(kTransitionCriminalRecord,
                kCharacterHashes[character], action, NativeVector3{});
            std::lock_guard lock(g_progressMutex);
            ++g_criminal[character].steps;
            g_criminal[character].dueAtMs = now + kProgressStepMs;
        }
    }

    CashTransactionWork cash;
    {
        std::lock_guard lock(g_progressMutex);
        cash = g_cashTransaction;
    }
    if (!cash.active) return;
    if (!(GetPlayerPed() == cash.ped)) {
        std::lock_guard lock(g_progressMutex);
        g_cashTransaction = {};
        g_progressPhase = ProgressPhase::CashFailed;
        return;
    }
    InventoryApi api;
    if (!BuildInventoryApi(api, nullptr) ||
        api.getLocalPlayerInventory() != cash.owner) {
        std::lock_guard lock(g_progressMutex);
        g_cashTransaction = {};
        g_progressPhase = ProgressPhase::CashFailed;
        return;
    }
    std::int64_t balance = 0;
    if (!ReadCashBalanceNow(cash.owner, balance)) {
        std::lock_guard lock(g_progressMutex);
        g_cashTransaction = {};
        g_progressPhase = ProgressPhase::CashFailed;
        return;
    }
    const std::uint64_t now = XBase::Platform::MonotonicMilliseconds();
    if (balance == cash.expected) {
        if (cash.remaining == 0) {
            std::lock_guard lock(g_progressMutex);
            g_cashTransaction = {};
            g_progressPhase = ProgressPhase::CashComplete;
            return;
        }
        if (!SubmitCashBatch(cash)) {
            std::lock_guard lock(g_progressMutex);
            g_cashTransaction = {};
            g_progressPhase = ProgressPhase::CashFailed;
            return;
        }
        std::lock_guard lock(g_progressMutex);
        g_cashTransaction = cash;
        g_progressPhase = ProgressPhase::CashPending;
        return;
    }
    if (now - cash.submittedAtMs > kCashTransactionTimeoutMs) {
        std::lock_guard lock(g_progressMutex);
        g_cashTransaction = {};
        g_progressPhase = ProgressPhase::CashFailed;
    }
}

bool NitroHandlersAvailable() {
    return Detail::VI::Ready() && HavePlayer() &&
        Detail::VI::Find(kGetVehiclePedIsIn) &&
        Detail::VI::Find(kAddVehicleRecipe) &&
        Detail::VI::Find(kRemoveVehicleRecipe) &&
        Detail::VI::Find(kNitroFill) &&
        ExecutableRva(kResolveEntityRva) &&
        ExecutableRva(kVehiclePartComponentRva) &&
        ExecutableRva(kGetVehiclePartRva);
}

void RestoreNitroOnGameThread() {
    NitroState state;
    {
        std::lock_guard lock(g_nitroMutex);
        state = g_nitro;
        if (state.phase == NitroPhase::Idle) {
            g_nitroDesired.store(false, std::memory_order_release);
            return;
        }
        if (state.phase == NitroPhase::Restoring) return;
        g_nitro.phase = NitroPhase::Restoring;
        g_nitro.submittedAtMs = XBase::Platform::MonotonicMilliseconds();
    }
    g_nitroDesired.store(false, std::memory_order_release);
    if (!EntityExists(state.vehicle) ||
        state.original == kNitroPart) {
        std::lock_guard lock(g_nitroMutex);
        g_nitro = {};
        return;
    }
    Detail::VI::Invoke<void>(kRemoveVehicleRecipe,
        state.vehicle, kNitroPart);
    if (state.original) {
        Detail::VI::Invoke<void>(kAddVehicleRecipe,
            state.vehicle, state.original);
    }
}

void TickNitroOnGameThread(const Entity& vehicle) {
    const bool desired = g_nitroDesired.load(std::memory_order_acquire);
    NitroState state;
    {
        std::lock_guard lock(g_nitroMutex);
        state = g_nitro;
    }
    const std::uint64_t now = XBase::Platform::MonotonicMilliseconds();

    if (state.phase == NitroPhase::Restoring) {
        std::uint32_t actual = 0;
        if (!EntityExists(state.vehicle) ||
            (now - state.submittedAtMs >= 100 &&
                ReadVehiclePart(state.vehicle, kNitroCategory, actual) &&
                actual == state.original)) {
            std::lock_guard lock(g_nitroMutex);
            g_nitro = {};
        } else if (now - state.submittedAtMs > 5000) {
            XBase::Log::Warn(
                "VI: 氮气部件恢复未确认，已停止自动安装");
            std::lock_guard lock(g_nitroMutex);
            g_nitro = {};
            g_nitroDesired.store(false, std::memory_order_release);
        }
        return;
    }

    if (!desired || !vehicle.IsValid() ||
        (state.phase != NitroPhase::Idle && state.vehicle != vehicle)) {
        if (state.phase != NitroPhase::Idle) {
            RestoreNitroOnGameThread();
        }
        return;
    }
    if (!EntityExists(vehicle)) return;

    if (state.phase == NitroPhase::Idle) {
        std::uint32_t original = 0;
        if (!ReadVehiclePart(vehicle, kNitroCategory, original)) return;
        {
            std::lock_guard lock(g_nitroMutex);
            g_nitro = {vehicle, original, NitroPhase::Installing, now};
        }
        if (original != kNitroPart) {
            if (original) {
                Detail::VI::Invoke<void>(kRemoveVehicleRecipe,
                    vehicle, original);
            }
            Detail::VI::Invoke<void>(kAddVehicleRecipe,
                vehicle, kNitroPart);
        }
        XBase::Log::Info("VI: 已提交氮气部件安装");
        return;
    }

    std::uint32_t actual = 0;
    if (ReadVehiclePart(vehicle, kNitroCategory, actual) &&
        actual == kNitroPart) {
        if (state.phase == NitroPhase::Installing) {
            std::lock_guard lock(g_nitroMutex);
            g_nitro.phase = NitroPhase::Active;
            XBase::Log::Info("VI: 氮气部件已确认");
        }
        Detail::VI::Invoke<void>(kNitroFill, vehicle, 1.0f);
        return;
    }
    if (state.phase == NitroPhase::Active ||
        now - state.submittedAtMs > 5000) {
        XBase::Log::Warn("VI: 氮气部件安装未确认，已回滚");
        g_nitroDesired.store(false, std::memory_order_release);
        RestoreNitroOnGameThread();
    }
}

void TickPendingWeaponGiveOnGameThread();

bool TransientNeeded() {
    if (PendingWeaponGiveActive()) return true;
    if (g_teleportBusy.load(std::memory_order_acquire)) return true;
    {
        std::lock_guard lock(g_protectionMutex);
        for (std::size_t index = 0; index < kProtectionCount; ++index) {
            if (g_protectionDesired[index].load(std::memory_order_acquire) ||
                g_protectionApplied[index].active) {
                return true;
            }
        }
    }
    if (g_nitroDesired.load(std::memory_order_acquire)) return true;
    {
        std::lock_guard lock(g_nitroMutex);
        if (g_nitro.phase != NitroPhase::Idle) return true;
    }
    {
        std::lock_guard lock(g_progressMutex);
        if (g_pendingRelation >= 0 || g_cashTransaction.active ||
            g_criminal[0].active || g_criminal[1].active) {
            return true;
        }
    }
    return false;
}

void TickTransientOnGameThread() {
    const Entity ped = GetPlayerPed();
    const Entity vehicle = ped.IsValid()
        ? Detail::VI::Invoke<Entity>(kGetVehiclePedIsIn, ped, false)
        : Entity{};
    TickTeleportOnGameThread();
    TickProtections(ped, vehicle);
    TickNitroOnGameThread(vehicle);
    TickProgressOnGameThread();
    TickPendingWeaponGiveOnGameThread();
}

void RestorePersistentStateNow() {
    std::lock_guard lock(g_godMutex);
    if (g_lastGodPed.IsValid()) ApplyInvincible(g_lastGodPed, false);
    if (g_lastGodVehicle.IsValid()) ApplyInvincible(g_lastGodVehicle, false);
    g_lastGodPed = {};
    g_lastGodVehicle = {};
}

void RestoreAmmoStateNow() {
    std::lock_guard lock(g_modifierMutex);
    if (g_ammoPed.IsValid()) {
        if (g_ammoOriginal.valid) {
            Detail::VI::Invoke<void>(
                kSetPlayerInfiniteAmmo, g_ammoPed, g_ammoOriginal.inventory);
            if (g_ammoOriginal.weaponValid) {
                RestoreAmmoFlag(g_ammoPed, g_ammoOriginal.weapon);
            }
        } else {
            Detail::VI::Invoke<void>(kSetPlayerInfiniteAmmo, g_ammoPed, false);
        }
    }
    g_ammoPed = {};
    g_ammoOriginal = {};
}

void RestoreStaminaStateNow() {
    std::lock_guard lock(g_modifierMutex);
    if (g_stamina.ped.IsValid() && g_stamina.haveOriginal) {
        if (Detail::VI::Find(kSetStaminaDepletion)) {
            Detail::VI::Invoke<void>(
                kSetStaminaDepletion, g_stamina.ped, g_stamina.originalDepletion);
        }
        if (Detail::VI::Find(kSetStaminaRecharge)) {
            Detail::VI::Invoke<void>(
                kSetStaminaRecharge, g_stamina.ped, g_stamina.originalRecharge);
        }
    }
    g_stamina = {};
}

void RestoreTimeScaleNow() {
    float original = 1.0f;
    {
        std::lock_guard lock(g_modifierMutex);
        if (!g_timeScaleOwned) return;
        original = g_originalTimeScale;
        g_timeScaleOwned = false;
    }
    Detail::VI::Invoke<void>(kSetTimeScale, original);
}

void RestoreWeatherNow() {
    WeatherState original;
    {
        std::lock_guard lock(g_modifierMutex);
        if (!g_weatherOwned) return;
        original = g_originalWeather;
        g_weatherOwned = false;
    }
    Detail::VI::Invoke<void>(kSetWeather, original.previous, original.next,
        original.blend, original.frozen);
}

bool VehicleSpawnHandlersAvailable() {
    constexpr std::uint64_t hashes[] = {
        kGetPlayerPed, kGetVehiclePedIsIn, kGetEntityCoords, kGetEntityHeading,
        kGetEntityModel, kDoesEntityExist, kIsModelValid, kIsModelAVehicle,
        kRequestModel, kHasModelLoaded, kSetModelAsNoLongerNeeded,
        kRequestCollisionAtCoord,
    };
    for (const std::uint64_t hash : hashes) {
        if (!Detail::VI::Find(hash)) return false;
    }
    return true;
}

bool ReadVehiclePool(VehiclePool& result) {
    const std::uintptr_t base = Detail::VI::ImageBase();
    if (!base) return false;
    std::uintptr_t address = 0;
    if (!SafeRead(base + kVehiclePoolRva, address) || !address) return false;
    if (!SafeRead(address, result)) return false;
    return result.storage && result.slots && result.stride == 0x100 &&
        result.capacity > 0 && result.capacity <= 16384 &&
        result.mask == 0x1FFFF;
}

bool ReadVehicleSlots(
    const VehiclePool& pool, std::vector<std::uint32_t>& result) {
    if (!pool.slots || pool.capacity == 0) return false;
    result.resize(pool.capacity);
    __try {
        std::memcpy(result.data(), reinterpret_cast<const void*>(pool.slots),
            result.size() * sizeof(result[0]));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        result.clear();
        return false;
    }
}

std::uint32_t SubmitVehicleRequest(
    VehicleSpawnRequest* request, int& status) {
    const std::uintptr_t base = Detail::VI::ImageBase();
    status = -1;
    if (!base) return std::numeric_limits<std::uint32_t>::max();
    alignas(16) std::array<std::uintptr_t, 12> callbacks{};
    __try {
        const auto submit = reinterpret_cast<std::uint32_t (*)(
            VehicleSpawnRequest*, const void*, int*)>(
            base + kVehicleSpawnRequestRva);
        return submit(request, callbacks.data(), &status);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        status = -1;
        return std::numeric_limits<std::uint32_t>::max();
    }
}

Entity EntityToGuid(std::uintptr_t entity) {
    const std::uintptr_t base = Detail::VI::ImageBase();
    Entity result;
    if (!base || !entity) return result;
    __try {
        const auto convert = reinterpret_cast<void (*)(void*, Entity*, int)>(
            base + kEntityGuidRva);
        convert(reinterpret_cast<void*>(entity), &result, 2);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        result = {};
    }
    return result;
}

void FinishVehicleSpawn(SpawnPhase phase, const Entity& detected = {}) {
    if (g_vehicleSpawn.model && Detail::VI::Find(kSetModelAsNoLongerNeeded)) {
        Detail::VI::Invoke<void>(kSetModelAsNoLongerNeeded, g_vehicleSpawn.model);
    }
    g_vehicleSpawn = {};
    g_vehicleSpawn.phase = phase;
    PublishVehicleSpawnStatus(g_vehicleSpawn, detected);
}

int FindSpawnedVehicle(Entity& result) {
    VehiclePool current;
    if (!ReadVehiclePool(current) ||
        current.storage != g_vehicleSpawn.pool.storage ||
        current.slots != g_vehicleSpawn.pool.slots ||
        current.capacity != g_vehicleSpawn.pool.capacity) {
        return -1;
    }
    std::vector<std::uint32_t> after;
    if (!ReadVehicleSlots(current, after)) return -1;
    int found = 0;
    for (std::size_t index = 0; index < after.size(); ++index) {
        if (after[index] == g_vehicleSpawn.before[index] ||
            (after[index] & current.mask) != current.mask) {
            continue;
        }
        const std::uintptr_t entity = current.storage + index * current.stride;
        std::uintptr_t archetype = 0;
        std::uint64_t model = 0;
        std::uint8_t entityType = 0;
        if (!SafeRead(entity + 0x30, entityType) || entityType != 2 ||
            !SafeRead(entity + 0x20, archetype) || !archetype ||
            !SafeRead(archetype + 0x60, model) ||
            model != g_vehicleSpawn.model) {
            continue;
        }
        const Entity candidate = EntityToGuid(entity);
        if (!candidate.IsValid() ||
            !Detail::VI::Invoke<bool>(kDoesEntityExist, candidate)) {
            continue;
        }
        const Vector3 position = Detail::VI::Invoke<Vector3>(
            kGetEntityCoords, candidate, true);
        if (!std::isfinite(position.x) || !std::isfinite(position.y) ||
            !std::isfinite(position.z) ||
            std::hypot(std::hypot(position.x - g_vehicleSpawn.target.x,
                          position.y - g_vehicleSpawn.target.y),
                position.z - g_vehicleSpawn.target.z) > 20.0f) {
            continue;
        }
        std::uint32_t stable = 0;
        if (!SafeRead(current.slots + index * sizeof(stable), stable) ||
            stable != after[index]) {
            continue;
        }
        result = candidate;
        if (++found > 1) return 2;
    }
    return found;
}

void BeginVehicleSpawn(std::uint64_t model, float distance) {
    if (g_vehicleSpawn.active) {
        SetActionError("已有载具生成请求正在进行");
        return;
    }
    const Entity ped = GetPlayerPed();
    if (!ped.IsValid() ||
        !Detail::VI::Invoke<bool>(kDoesEntityExist, ped)) {
        SetActionError("本地 Ped 尚未就绪");
        return;
    }
    if (model == 0) {
        const Entity vehicle = Detail::VI::Invoke<Entity>(
            kGetVehiclePedIsIn, ped, false);
        if (!vehicle.IsValid()) {
            SetActionError("当前未乘坐载具，无法复制车型");
            return;
        }
        model = Detail::VI::Invoke<std::uint64_t>(kGetEntityModel, vehicle);
    }
    if (model == 0 ||
        !Detail::VI::Invoke<bool>(kIsModelValid, model) ||
        !Detail::VI::Invoke<bool>(kIsModelAVehicle, model)) {
        g_vehicleSpawn = {};
        g_vehicleSpawn.phase = SpawnPhase::InvalidModel;
        PublishVehicleSpawnStatus(g_vehicleSpawn);
        SetActionError("载具模型无效或不是载具");
        return;
    }
    const Vector3 position =
        Detail::VI::Invoke<Vector3>(kGetEntityCoords, ped, true);
    const float heading = Detail::VI::Invoke<float>(kGetEntityHeading, ped);
    if (!std::isfinite(position.x) || !std::isfinite(position.y) ||
        !std::isfinite(position.z) || !std::isfinite(heading)) {
        SetActionError("无法读取玩家坐标或朝向");
        return;
    }
    g_vehicleSpawn = {};
    g_vehicleSpawn.active = true;
    g_vehicleSpawn.ped = ped;
    g_vehicleSpawn.model = model;
    g_vehicleSpawn.heading = heading;
    g_vehicleSpawn.target = {
        position.x - std::sin(heading) * distance,
        position.y + std::cos(heading) * distance,
        position.z + 1.0f,
    };
    g_vehicleSpawn.startedAtMs = XBase::Platform::MonotonicMilliseconds();
    g_vehicleSpawn.phase = SpawnPhase::Loading;
    if (!Detail::VI::InvokeChecked(kRequestModel, model)) {
        FinishVehicleSpawn(SpawnPhase::Rejected);
        SetActionError("载具模型请求失败");
        return;
    }
    PublishVehicleSpawnStatus(g_vehicleSpawn);
}

void TickVehicleSpawn() {
    if (!g_vehicleSpawn.active) return;
    const std::uint64_t now = XBase::Platform::MonotonicMilliseconds();
    if (!Detail::VI::Invoke<bool>(kDoesEntityExist, g_vehicleSpawn.ped) ||
        GetPlayerPed() != g_vehicleSpawn.ped) {
        FinishVehicleSpawn(g_vehicleSpawn.submitted
            ? SpawnPhase::Stopped : SpawnPhase::Cancelled);
        return;
    }
    if (now - g_vehicleSpawn.startedAtMs > kVehicleSpawnTimeoutMs) {
        FinishVehicleSpawn(g_vehicleSpawn.submitted
            ? SpawnPhase::Timeout : SpawnPhase::Rejected);
        return;
    }
    if (now < g_vehicleSpawn.nextPollMs) return;
    g_vehicleSpawn.nextPollMs = now + kVehicleSpawnPollMs;
    Detail::VI::Invoke<void>(
        kRequestCollisionAtCoord, g_vehicleSpawn.target);
    if (!g_vehicleSpawn.submitted) {
        if (!Detail::VI::Invoke<bool>(
                kHasModelLoaded, g_vehicleSpawn.model)) {
            return;
        }
        VehiclePool pool;
        std::vector<std::uint32_t> before;
        if (!ReadVehiclePool(pool) || !ReadVehicleSlots(pool, before)) {
            FinishVehicleSpawn(SpawnPhase::PoolUnavailable);
            return;
        }
        VehicleSpawnRequest request;
        request.model = g_vehicleSpawn.model;
        request.position = {
            g_vehicleSpawn.target.x, g_vehicleSpawn.target.y,
            g_vehicleSpawn.target.z, 0.0f};
        request.heading = g_vehicleSpawn.heading;
        request.mods = request.inlineMods;
        request.flags[0x3A - 0x38] = 1;
        request.flags[0x45 - 0x38] = 1;
        int status = 0;
        const std::uint32_t requestId = SubmitVehicleRequest(&request, status);
        if (status == 1 &&
            requestId == std::numeric_limits<std::uint32_t>::max()) {
            g_vehicleSpawn.nextPollMs = now + 250;
            return;
        }
        if (status != 5 ||
            requestId == std::numeric_limits<std::uint32_t>::max()) {
            FinishVehicleSpawn(SpawnPhase::Rejected);
            return;
        }
        g_vehicleSpawn.pool = pool;
        g_vehicleSpawn.before = std::move(before);
        g_vehicleSpawn.requestId = requestId;
        g_vehicleSpawn.submitted = true;
        g_vehicleSpawn.submittedAtMs = now;
        g_vehicleSpawn.phase = SpawnPhase::Submitted;
        PublishVehicleSpawnStatus(g_vehicleSpawn);
        return;
    }
    Entity detected;
    const int match = FindSpawnedVehicle(detected);
    if (match < 0) {
        FinishVehicleSpawn(SpawnPhase::Stopped);
    } else if (match > 1) {
        FinishVehicleSpawn(SpawnPhase::Ambiguous);
    } else if (match == 1) {
        FinishVehicleSpawn(SpawnPhase::Detected, detected);
    }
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
    {
        std::lock_guard lock(g_modifierMutex);
        if (g_ammoPed != ped) {
            if (g_ammoPed.IsValid()) {
                if (g_ammoOriginal.valid) {
                    Detail::VI::Invoke<void>(
                        kSetPlayerInfiniteAmmo, g_ammoPed,
                        g_ammoOriginal.inventory);
                    if (g_ammoOriginal.weaponValid) {
                        RestoreAmmoFlag(g_ammoPed, g_ammoOriginal.weapon);
                    }
                } else {
                    Detail::VI::Invoke<void>(
                        kSetPlayerInfiniteAmmo, g_ammoPed, false);
                }
            }
            g_ammoPed = ped;
            g_ammoOriginal = {};
            ReadAmmoFlags(ped, g_ammoOriginal);
        }
    }
    Detail::VI::Invoke<void>(kSetPlayerInfiniteAmmo, ped, true);
    g_infiniteAmmoApplied.store(true, std::memory_order_release);
}

void ApplyPendingStaminaState(const Entity& ped) {
    if (!ped.IsValid()) return;
    std::lock_guard lock(g_modifierMutex);
    if (!g_stamina.active) return;
    if (g_stamina.ped != ped) {
        if (g_stamina.ped.IsValid() && g_stamina.haveOriginal) {
            if (Detail::VI::Find(kSetStaminaDepletion)) {
                Detail::VI::Invoke<void>(kSetStaminaDepletion, g_stamina.ped,
                    g_stamina.originalDepletion);
            }
            if (Detail::VI::Find(kSetStaminaRecharge)) {
                Detail::VI::Invoke<void>(kSetStaminaRecharge, g_stamina.ped,
                    g_stamina.originalRecharge);
            }
        }
        g_stamina.ped = ped;
        g_stamina.haveOriginal = false;
    }
    if (!g_stamina.haveOriginal) {
        const float depletion =
            Detail::VI::Invoke<float>(kGetStaminaDepletion, ped);
        const float recharge =
            Detail::VI::Invoke<float>(kGetStaminaRecharge, ped);
        if (!std::isfinite(depletion) || !std::isfinite(recharge) ||
            depletion < 0.0f || recharge < 0.0f) {
            return;
        }
        g_stamina.originalDepletion = depletion;
        g_stamina.originalRecharge = recharge;
        g_stamina.haveOriginal = true;
    }
    Detail::VI::Invoke<void>(kSetStaminaDepletion, ped, g_stamina.depletion);
    Detail::VI::Invoke<void>(kSetStaminaRecharge, ped, g_stamina.recharge);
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

void TickPendingWeaponGiveOnGameThread() {
    const auto reschedule = [] {
        if (!Detail::VI::Queue([] { TickPendingWeaponGiveOnGameThread(); })) {
            XBase::Log::Warn("VI: 武器发放重试无法排入游戏线程");
        }
    };
    const bool canGiveWeapon = Detail::VI::Find(kGiveWeaponToPed) != nullptr;
    const auto equipIfPossible = [](std::uint32_t hash) {
        if (!Detail::VI::Find(kGiveWeaponToPed)) return;
        const Entity target = GetPlayerPed();
        if (!target.IsValid()) return;
        Detail::VI::Invoke<void>(kGiveWeaponToPed, target, true, hash);
    };

    std::uint32_t weaponHash = 0;
    std::uint32_t itemHash = 0;
    std::uint32_t containerHash = 0;
    std::vector<std::uint32_t> candidates;
    std::size_t candidateIndex = 0;
    bool submitted = false;
    ULONGLONG lastSubmitAt = 0;
    int nativeAttempts = 0;
    int nativeWeapons = -1;
    ULONGLONG nativeLastAttempt = 0;
    int quantity = 0;
    ULONGLONG deadline = 0;
    ULONGLONG nextAttempt = 0;
    std::shared_ptr<ActionOutcome> outcome;
    {
        std::lock_guard lock(g_pendingWeaponGive.mutex);
        if (!g_pendingWeaponGive.active) return;
        weaponHash = g_pendingWeaponGive.weaponHash;
        itemHash = g_pendingWeaponGive.itemHash;
        containerHash = g_pendingWeaponGive.containerHash;
        candidates = g_pendingWeaponGive.candidates;
        candidateIndex = g_pendingWeaponGive.candidateIndex;
        submitted = g_pendingWeaponGive.submitted;
        lastSubmitAt = g_pendingWeaponGive.lastSubmitAt;
        nativeAttempts = g_pendingWeaponGive.nativeAttempts;
        nativeWeapons = g_pendingWeaponGive.nativeWeapons;
        nativeLastAttempt = g_pendingWeaponGive.nativeLastAttempt;
        quantity = g_pendingWeaponGive.quantity;
        deadline = g_pendingWeaponGive.deadline;
        nextAttempt = g_pendingWeaponGive.nextAttempt;
        outcome = g_pendingWeaponGive.outcome;
    }

    const ULONGLONG now = GetTickCount64();
    // 库存登记通常在下一帧完成；逐帧全表扫描会拖慢游戏线程，这里按
    // 80ms 起步、失败后 150ms 一次的节奏重试。必须在这里自己续排，
    // 否则菜单线程阻塞在等待结果上时，重试链会断掉并最终超时。
    if (now < nextAttempt) {
        reschedule();
        return;
    }

    int actual = 0;
    std::uint32_t itemDefinition = 0;
    std::uint32_t itemName = 0;
    const char* error = nullptr;
    const bool written = WriteWeaponCountNowEx(
        weaponHash, quantity, actual, &itemDefinition, &itemName, &error,
        itemHash);
    if (written) {
        equipIfPossible(weaponHash);
        {
            std::lock_guard lock(g_pendingWeaponGive.mutex);
            if (!g_pendingWeaponGive.active ||
                g_pendingWeaponGive.outcome != outcome) {
                return;
            }
            g_pendingWeaponGive.active = false;
            g_pendingWeaponGive.outcome.reset();
            g_pendingWeaponGive.lastError.clear();
        }
        StoreWeaponSnapshot(
            weaponHash, quantity, actual, false, true, true);
        outcome->actual = actual;
        outcome->ok = true;
        char message[160]{};
        std::snprintf(message, sizeof(message),
            "VI: 武器 0x%08X 延迟登记成功，定义=0x%08X，实例名=0x%08X，回读=%d",
            weaponHash, itemDefinition, itemName, actual);
        XBase::Log::Info(message);
        outcome->done.store(true, std::memory_order_release);
        return;
    }

    InventoryApi api;
    const char* apiError = nullptr;
    const bool canInventory = BuildInventoryApi(api, &apiError);
    void* inventory = nullptr;
    Entity ped = GetPlayerPed();
    if (canInventory && ped.IsValid()) {
        inventory = LocalPlayerInventoryNow(api);
    }

    // 当前候选键 1.2 秒内没有落地就换下一个。目录里同一把枪可能同时
    // 存在规格、预设和武器容器三种键，只有引擎能解析的那个才会真正入包。
    if (submitted && inventory && itemHash && lastSubmitAt &&
        now - lastSubmitAt >= 1200 && candidateIndex + 1 < candidates.size()) {
        const std::uint32_t previousKey = itemHash;
        std::uint32_t nextKey = 0;
        {
            std::lock_guard lock(g_pendingWeaponGive.mutex);
            if (!g_pendingWeaponGive.active ||
                g_pendingWeaponGive.outcome != outcome) {
                return;
            }
            if (g_pendingWeaponGive.candidateIndex + 1 <
                g_pendingWeaponGive.candidates.size()) {
                ++g_pendingWeaponGive.candidateIndex;
                nextKey = g_pendingWeaponGive.candidates[
                    g_pendingWeaponGive.candidateIndex];
                g_pendingWeaponGive.itemHash = nextKey;
                g_pendingWeaponGive.submitted = false;
                g_pendingWeaponGive.lastSubmitAt = 0;
                g_pendingWeaponGive.nextAttempt = now + 60;
            }
        }
        if (!nextKey) {
            reschedule();
            return;
        }
        itemHash = nextKey;
        submitted = false;
        char message[176]{};
        std::snprintf(message, sizeof(message),
            "VI: 目录键 0x%08X 未落地，改用 0x%08X 重试", previousKey,
            nextKey);
        XBase::Log::Info(message);
        reschedule();
        return;
    }

    // 快速路径失败时，全表扫描实例。引擎事务生成的实例可能挂在父物品
    // 定义下，实例名仍然是预设或规格 hash。
    static ULONGLONG lastFullScan = 0;
    if ((submitted || nativeAttempts > 0) && inventory && ped.IsValid() &&
        now - lastFullScan >= 500) {
        lastFullScan = now;
        WeaponInstanceHit hit;
        if (FindWeaponInstanceEverywhere(
                api, inventory, weaponHash, itemHash, hit)) {
            int scannedActual = 0;
            const char* scanError = nullptr;
            if (WriteWeaponCountToItem(
                    hit.item, quantity, scannedActual, &scanError)) {
                CacheWeaponDefinition(weaponHash, hit);
                equipIfPossible(weaponHash);
                {
                    std::lock_guard lock(g_pendingWeaponGive.mutex);
                    if (!g_pendingWeaponGive.active ||
                        g_pendingWeaponGive.outcome != outcome) {
                        return;
                    }
                    g_pendingWeaponGive.active = false;
                    g_pendingWeaponGive.outcome.reset();
                    g_pendingWeaponGive.lastError.clear();
                }
                StoreWeaponSnapshot(
                    weaponHash, quantity, scannedActual, false, true, true);
                outcome->actual = scannedActual;
                outcome->ok = true;
                char message[192]{};
                std::snprintf(message, sizeof(message),
                    "VI: 武器 0x%08X 已生成实例，定义=0x%08X，实例名=0x%08X，"
                    "回读=%d",
                    weaponHash, hit.definitionHash, hit.nameHash,
                    scannedActual);
                XBase::Log::Info(message);
                outcome->done.store(true, std::memory_order_release);
                return;
            }
            if (scanError) error = scanError;
        }
    }

    // 第一次失败：用引擎自己的加物品事务登记。它内部走
    // inventory+0x190 的物品哈希表，不经过 GIVE_ITEM 的在线库存服务。
    std::int64_t existingMapped = 0;
    const bool alreadyInMap = inventory && itemHash &&
        InventoryItemCountNow(api, inventory, itemHash, existingMapped) &&
        existingMapped > 0;
    bool justSubmitted = false;
    if (!submitted && !alreadyInMap && inventory && itemHash) {
        const char* addError = nullptr;
        const bool queued = AddInventoryItemNow(
            api, inventory, ped, itemHash, quantity, &addError);
        char message[176]{};
        std::snprintf(message, sizeof(message),
            "VI: 引擎事务登记 武器 0x%08X → 物品 0x%08X，数量=%d（%s）",
            weaponHash, itemHash, quantity,
            queued ? "已提交" : (addError ? addError : "提交失败"));
        XBase::Log::Info(message);
        std::lock_guard lock(g_pendingWeaponGive.mutex);
        if (!g_pendingWeaponGive.active ||
            g_pendingWeaponGive.outcome != outcome) {
            return;
        }
        g_pendingWeaponGive.submitted = true;
        submitted = true;
        justSubmitted = true;
        g_pendingWeaponGive.lastSubmitAt = now;
        if (!queued && addError) g_pendingWeaponGive.lastError = addError;
        g_pendingWeaponGive.nextAttempt = now + 150;
    }
    if (justSubmitted) {
        reschedule();
        return;
    }

    // 库存事务负责真正登记物品；1.8 秒后仍没看到实例时补一次原生，
    // 让游戏刷新武器轮盘/装备状态（原生本身不负责新增库存物品）。
    if (canGiveWeapon && submitted && nativeAttempts == 0 && ped.IsValid() &&
        now + 2500 >= deadline) {
        Detail::VI::Invoke<void>(kGiveWeaponToPed, ped, true, weaponHash);
        {
            std::lock_guard lock(g_pendingWeaponGive.mutex);
            if (!g_pendingWeaponGive.active ||
                g_pendingWeaponGive.outcome != outcome) {
                return;
            }
            ++g_pendingWeaponGive.nativeAttempts;
        }
        char message[160]{};
        std::snprintf(message, sizeof(message),
            "VI: 已调用 GIVE_WEAPON_TO_PED 辅助装备武器 0x%08X", weaponHash);
        XBase::Log::Info(message);
    }

    // 事务可能写入的是定义表 key（父物品）而不是预设 hash，两把钥匙都试。
    if (inventory && itemHash) {
        std::int64_t mapped = 0;
        if (InventoryItemCountNow(api, inventory, itemHash, mapped) &&
            mapped > 0) {
            const char* mapError = nullptr;
            int mapActual = 0;
            if (WriteWeaponCountViaMap(api, inventory, ped, itemHash, quantity,
                    mapActual, &mapError)) {
                equipIfPossible(weaponHash);
                {
                    std::lock_guard lock(g_pendingWeaponGive.mutex);
                    if (!g_pendingWeaponGive.active ||
                        g_pendingWeaponGive.outcome != outcome) {
                        return;
                    }
                    g_pendingWeaponGive.active = false;
                    g_pendingWeaponGive.outcome.reset();
                    g_pendingWeaponGive.lastError.clear();
                }
                StoreWeaponSnapshot(
                    weaponHash, quantity, mapActual, false, true, true);
                outcome->actual = mapActual;
                outcome->ok = true;
                char message[176]{};
                std::snprintf(message, sizeof(message),
                    "VI: 武器 0x%08X 已登记到库存哈希 0x%08X，回读=%d",
                    weaponHash, itemHash, mapActual);
                XBase::Log::Info(message);
                outcome->done.store(true, std::memory_order_release);
                return;
            }
            if (mapError) error = mapError;
        }
    }

    bool waitMore = false;
    {
        std::lock_guard lock(g_pendingWeaponGive.mutex);
        if (!g_pendingWeaponGive.active ||
            g_pendingWeaponGive.outcome != outcome) {
            return;
        }
        if (error) g_pendingWeaponGive.lastError = error;
        if (now < deadline) {
            g_pendingWeaponGive.nextAttempt = now + 150;
            waitMore = true;
        } else {
            // 超时前把每个候选键的真实计数写进日志，下次定位映射不用再猜。
            char candidateLine[384]{};
            int candidateUsed = std::snprintf(
                candidateLine, sizeof(candidateLine), "VI: 候选键");
            for (std::size_t index = 0;
                 index < candidates.size() && index < 6; ++index) {
                std::int64_t value = 0;
                if (inventory) {
                    InventoryItemCountNow(api, inventory,
                        candidates[index], value);
                }
                if (candidateUsed < 0 ||
                    static_cast<std::size_t>(candidateUsed) >=
                        sizeof(candidateLine)) {
                    break;
                }
                const int written = std::snprintf(candidateLine + candidateUsed,
                    sizeof(candidateLine) -
                        static_cast<std::size_t>(candidateUsed),
                    " 0x%08X=%lld", candidates[index],
                    static_cast<long long>(value));
                if (written < 0) break;
                candidateUsed += written;
            }
            if (candidateUsed > 0) XBase::Log::Warn(candidateLine);

            std::int64_t itemCount = 0;
            std::int64_t containerCount = 0;
            std::int64_t specCount = 0;
            if (inventory) {
                InventoryItemCountNow(api, inventory, itemHash, itemCount);
                InventoryItemCountNow(api, inventory, containerHash, containerCount);
                InventoryItemCountNow(api, inventory, weaponHash, specCount);
            }
            char counts[256]{};
            std::snprintf(counts, sizeof(counts),
                "库存计数 键 0x%08X=%lld，规格 0x%08X=%lld，父物品 "
                "0x%08X=%lld",
                itemHash, static_cast<long long>(itemCount),
                weaponHash, static_cast<long long>(specCount),
                containerHash, static_cast<long long>(containerCount));
            XBase::Log::Warn(counts);
            if (!canGiveWeapon) LogInventoryDiagnostics();
            const PedWeaponOwnerSnapshot owner = SnapshotPedWeapons(ped);
            char ownerInfo[160]{};
            std::snprintf(ownerInfo, sizeof(ownerInfo),
                "原生辅助 %d 次，武器句柄 %d→%d",
                g_pendingWeaponGive.nativeAttempts,
                g_pendingWeaponGive.nativeWeapons,
                owner.valid ? owner.weapons : -1);
            XBase::Log::Warn(ownerInfo);
            LogWeaponOwnerBlock(owner.owner);
            if (candidates.size() <= 2) {
                LogWeaponCatalogueSample(
                    WeaponItemHash(weaponHash), weaponHash, 8);
            }
            g_pendingWeaponGive.active = false;
            g_pendingWeaponGive.outcome.reset();
            const bool inCatalogue = ItemCatalogueContains(
                Detail::VI::ImageBase(), itemHash);
            const std::string reason =
                g_pendingWeaponGive.lastError.empty()
                ? "库存事务未生成该武器（目录键无效或游戏拒绝登记）"
                : g_pendingWeaponGive.lastError;
            char suffix[448]{};
            std::snprintf(suffix, sizeof(suffix),
                "（武器 0x%08X，物品 0x%08X（目录%s）%s；已试 %zu 个键；"
                "%s；%s）", weaponHash,
                itemHash, inCatalogue ? "命中" : "未收录",
                canInventory ? "" : "，库存接口不可用", candidates.size(),
                ownerInfo, counts);
            outcome->error = reason + suffix;
            g_pendingWeaponGive.lastError.clear();
        }
    }
    if (waitMore) {
        reschedule();
        return;
    }
    StoreWeaponSnapshot(
        weaponHash, quantity, 0, false, false, false);
    outcome->done.store(true, std::memory_order_release);
}

void ApplyPendingWantedState(const Entity& ped) {
    if (!g_wantedFrozen.load(std::memory_order_acquire) || !ped.IsValid()) return;
    if (!Detail::VI::Find(kSetPlayerWantedLevel)) return;
    if (Detail::VI::Find(kSetMaxWantedLevel)) {
        Detail::VI::Invoke<void>(kSetMaxWantedLevel,
            g_maxWantedLevel.load(std::memory_order_acquire));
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

    bool hadModifierState = false;
    {
        std::lock_guard lock(g_modifierMutex);
        hadModifierState = g_stamina.active || g_timeScaleOwned || g_weatherOwned ||
            g_ammoOriginal.valid;
    }
    bool hadTransientState =
        g_teleportBusy.load(std::memory_order_acquire) ||
        g_nitroDesired.load(std::memory_order_acquire);
    {
        std::lock_guard lock(g_protectionMutex);
        for (std::size_t index = 0; index < kProtectionCount; ++index) {
            hadTransientState = hadTransientState ||
                g_protectionDesired[index].load(std::memory_order_acquire) ||
                g_protectionApplied[index].active;
        }
    }
    {
        std::lock_guard lock(g_nitroMutex);
        hadTransientState = hadTransientState ||
            g_nitro.phase != NitroPhase::Idle;
    }
    {
        std::lock_guard lock(g_progressMutex);
        hadTransientState = hadTransientState || g_pendingRelation >= 0 ||
            g_cashTransaction.active || g_criminal[0].active ||
            g_criminal[1].active;
    }
    const bool hadVehicleSpawn = GetVehicleSpawnStatus().busy;
    bool hadPendingWeaponGive = false;
    {
        std::lock_guard lock(g_pendingWeaponGive.mutex);
        hadPendingWeaponGive = g_pendingWeaponGive.active;
        if (g_pendingWeaponGive.active && g_pendingWeaponGive.outcome) {
            g_pendingWeaponGive.outcome->error = "VI 运行时正在关闭";
            g_pendingWeaponGive.outcome->done.store(
                true, std::memory_order_release);
        }
        g_pendingWeaponGive.active = false;
        g_pendingWeaponGive.outcome.reset();
        g_pendingWeaponGive.lastError.clear();
    }
    bool hasTrackedState =
        hadPlayerGod || hadVehicleGod || hadInfiniteAmmo || hadClockPause ||
        hadModifierState || hadVehicleSpawn || hadTransientState ||
        hadPendingWeaponGive;
    {
        std::lock_guard lock(g_godMutex);
        hasTrackedState = hasTrackedState ||
            g_lastGodPed.IsValid() || g_lastGodVehicle.IsValid();
    }
    if (hasTrackedState && Detail::VI::Ready()) {
        const bool queued = Detail::VI::Queue([hadClockPause, previousClockPaused] {
            if (g_vehicleSpawn.active) {
                FinishVehicleSpawn(SpawnPhase::Cancelled);
            }
            FinishTeleportOnGameThread(TeleportPhase::Cancelled);
            RestorePersistentStateNow();
            RestoreAllProtections();
            RestoreNitroOnGameThread();
            {
                std::lock_guard lock(g_progressMutex);
                g_pendingRelation = -1;
                g_relationOwner = 0;
                g_criminal[0] = {};
                g_criminal[1] = {};
                g_cashTransaction = {};
                g_progressPhase = ProgressPhase::Idle;
            }
            RestoreAmmoStateNow();
            RestoreStaminaStateNow();
            RestoreTimeScaleNow();
            RestoreWeatherNow();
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
                "VI: 关闭前未能确认恢复无敌/无限弹药/世界状态，效果可能保留到下次读档");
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
    g_maxWantedLevel.store(kMaxWantedLevel, std::memory_order_release);
    g_nitroDesired.store(false, std::memory_order_release);
    g_transientQueued.store(false, std::memory_order_release);
    g_lastTransientMs.store(0, std::memory_order_release);
    {
        std::lock_guard lock(g_protectionMutex);
        for (std::size_t index = 0; index < kProtectionCount; ++index) {
            g_protectionDesired[index].store(false, std::memory_order_release);
            g_protectionApplied[index] = {};
        }
    }
    {
        std::lock_guard lock(g_nitroMutex);
        g_nitro = {};
    }
    {
        std::lock_guard lock(g_teleportMutex);
        g_teleport = {};
    }
    g_teleportBusy.store(false, std::memory_order_release);
    {
        std::lock_guard lock(g_progressMutex);
        g_pendingRelation = -1;
        g_relationOwner = 0;
        g_criminal[0] = {};
        g_criminal[1] = {};
        g_cashTransaction = {};
        g_progressPhase = ProgressPhase::Idle;
    }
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

bool GameImageReady() {
    return Detail::VI::GameImageReady();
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
    if (!Detail::VI::Ready()) return false;
    const std::uint64_t now = XBase::Platform::MonotonicMilliseconds();
    if (TransientNeeded() && now -
            g_lastTransientMs.load(std::memory_order_acquire) >=
                kTransientIntervalMs &&
        !g_transientQueued.exchange(true, std::memory_order_acq_rel)) {
        g_lastTransientMs.store(now, std::memory_order_release);
        if (!Detail::VI::Queue([] {
            struct TransientQueueGuard {
                ~TransientQueueGuard() {
                    g_transientQueued.store(false, std::memory_order_release);
                }
            } guard;
            TickTransientOnGameThread();
        })) {
            g_transientQueued.store(false, std::memory_order_release);
        }
    }
    if (g_refreshQueued.exchange(true, std::memory_order_acq_rel)) {
        return false;
    }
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
        int health = 0;
        int maxHealth = 0;
        float stamina = 0.0f;
        float maxStamina = 0.0f;
        bool upsideDown = false;
        int hour = 0;
        int minute = 0;
        int second = 0;
        bool clockPaused = false;
        bool clockValid = false;
        float timeScale = 1.0f;
        std::uint32_t weather = 0;
        std::uint32_t weatherNext = 0;
        float weatherBlend = 0.0f;
        bool weatherFrozen = false;
        bool weatherValid = false;
        std::int64_t cashAmount = 0;
        bool cashValid = false;
        if (ped.IsValid()) {
            position = Detail::VI::Invoke<Vector3>(kGetEntityCoords, ped, true);
            vehicle = Detail::VI::Invoke<Entity>(kGetVehiclePedIsIn, ped, false);
            if (Detail::VI::Find(kGetEntityHealth)) {
                health = Detail::VI::Invoke<int>(kGetEntityHealth, ped);
            }
            if (Detail::VI::Find(kGetPedMaxHealth)) {
                maxHealth = Detail::VI::Invoke<int>(kGetPedMaxHealth, ped);
            }
            if (Detail::VI::Find(kGetStamina)) {
                stamina = Detail::VI::Invoke<float>(kGetStamina, ped);
            }
            if (Detail::VI::Find(kGetMaxStamina)) {
                maxStamina = Detail::VI::Invoke<float>(kGetMaxStamina, ped);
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
        ReadTimeScale(timeScale);
        if (Detail::VI::Find(kGetWeather)) {
            WeatherState state;
            const bool read = Detail::VI::InvokeChecked(kGetWeather, &weather,
                &weatherNext, &weatherBlend);
            if (read && std::isfinite(weatherBlend) && ReadWeatherState(state)) {
                weatherFrozen = state.frozen;
                weatherValid = true;
            }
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
            g_player.health = health;
            g_player.maxHealth = maxHealth;
            g_player.stamina = stamina;
            g_player.maxStamina = maxStamina;
            g_player.armourAvailable = Detail::VI::Find(kGetPedArmourMax) != nullptr
                && Detail::VI::Find(kSetPedArmour) != nullptr;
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
            g_world.timeScale = timeScale;
            g_world.weather = weather;
            g_world.weatherNext = weatherNext;
            g_world.weatherBlend = weatherBlend;
            g_world.weatherFrozen = weatherFrozen;
            g_world.weatherValid = weatherValid;
            g_world.valid = clockValid;
            g_world.updatedAtMs = g_player.updatedAtMs;

            g_cash.amount = cashAmount;
            g_cash.valid = cashValid;
            g_cash.available = cashAvailable;
            g_cash.updatedAtMs = g_player.updatedAtMs;
        }
        ApplyPendingPersistentState(ped, vehicle);
        ApplyPendingAmmoState(ped);
        ApplyPendingStaminaState(ped);
        ApplyPendingWantedState(ped);
        TickVehicleSpawn();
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

int GetVehicleCatalogCount() {
    return static_cast<int>(std::size(kVehiclePresets));
}

const VehicleCatalogEntry* GetVehicleCatalogEntry(int index) {
    if (index < 0 || index >= GetVehicleCatalogCount()) return nullptr;
    const VehiclePreset& preset = kVehiclePresets[index];
    static thread_local VehicleCatalogEntry entry;
    entry.model = preset.model;
    entry.internalName = preset.internalName;
    entry.displayName = preset.displayName;
    entry.category = static_cast<int>(preset.category);
    return &entry;
}

const char* GetVehicleCategoryName(int category) {
    if (category < 0 ||
        category >= static_cast<int>(std::size(kVehicleCategoriesZh))) {
        return kVehicleCategoriesZh[std::size(kVehicleCategoriesZh) - 1];
    }
    return kVehicleCategoriesZh[category];
}

const char* GetVehicleCategoryNameEn(int category) {
    if (category < 0 ||
        category >= static_cast<int>(std::size(kVehicleCategoriesEn))) {
        return kVehicleCategoriesEn[std::size(kVehicleCategoriesEn) - 1];
    }
    return kVehicleCategoriesEn[category];
}

bool VehicleSpawnAvailable() {
    const std::uintptr_t base = Detail::VI::ImageBase();
    return Detail::VI::Ready() && VerifiedScarlettProfile() &&
        VehicleSpawnHandlersAvailable() && base &&
        IsExecutableAddress(base + kVehicleSpawnRequestRva, base) &&
        IsExecutableAddress(base + kEntityGuidRva, base);
}

bool SpawnVehicle(std::uint64_t model, float distance) {
    if (Stopping()) return false;
    if (!VehicleSpawnAvailable()) {
        SetActionError("载具生成不可用：当前版本缺少所需函数或 Native");
        return false;
    }
    if (GetVehicleSpawnStatus().busy) {
        SetActionError("已有载具生成请求正在进行");
        return false;
    }
    if (!std::isfinite(distance)) {
        SetActionError("生成距离无效");
        return false;
    }
    distance = std::clamp(distance, 5.0f, 30.0f);
    if (!Detail::VI::Queue([model, distance] {
        BeginVehicleSpawn(model, distance);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool SpawnCurrentVehicle(float distance) {
    return SpawnVehicle(0, distance);
}

void CancelVehicleSpawn() {
    if (!Detail::VI::Ready()) return;
    Detail::VI::Queue([] {
        if (!g_vehicleSpawn.active) return;
        FinishVehicleSpawn(g_vehicleSpawn.submitted
            ? SpawnPhase::Stopped : SpawnPhase::Cancelled);
    });
}

VehicleSpawnStatus GetVehicleSpawnStatus() {
    std::lock_guard lock(g_vehicleSpawnStatusMutex);
    return g_vehicleSpawnStatus;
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

bool AddCash(std::int64_t delta, bool* queued) {
    if (queued) *queued = false;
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
        bool missingItem = false;
        if (!ReadCashNow(current, &error, &missingItem)) {
            outcome->missingItem = missingItem;
            outcome->error = error ? error : "读取现金失败";
            outcome->done.store(true, std::memory_order_release);
            return;
        }
        const std::int64_t target = std::clamp<std::int64_t>(
            current + delta, 0, kMaxCash);
        if (!WriteCashNow(target, previous, actual, &error, &missingItem)) {
            outcome->missingItem = missingItem;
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
    if (!WaitForOutcome(outcome, "现金动作等待游戏线程超时")) {
        // 存档还没有现金条目时直接写库存必然失败；改走游戏内奖励交易，
        // 由引擎创建现金条目，避免用户必须先手动获得一笔现金。
        if (outcome->missingItem && delta > 0 && CashTransactionAvailable() &&
            AddCashByTransaction(delta)) {
            if (queued) *queued = true;
            ClearActionError();
            XBase::Log::Warn("VI: 存档没有现金条目，已改用交易式加现金");
            return true;
        }
        return false;
    }
    return true;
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

StaminaModifiersSnapshot GetStaminaModifiers() {
    StaminaModifiersSnapshot result;
    result.available = Detail::VI::Ready() &&
        Detail::VI::Find(kGetStaminaDepletion) != nullptr &&
        Detail::VI::Find(kGetStaminaRecharge) != nullptr &&
        Detail::VI::Find(kSetStaminaDepletion) != nullptr &&
        Detail::VI::Find(kSetStaminaRecharge) != nullptr;
    std::lock_guard lock(g_modifierMutex);
    result.active = g_stamina.active;
    result.depletion = g_stamina.depletion;
    result.recharge = g_stamina.recharge;
    result.originalDepletion = g_stamina.originalDepletion;
    result.originalRecharge = g_stamina.originalRecharge;
    return result;
}

bool SetStaminaModifiers(float depletion, float recharge) {
    if (Stopping()) return false;
    if (!std::isfinite(depletion) || !std::isfinite(recharge) ||
        depletion < 0.0f || recharge < 0.0f) {
        SetActionError("体力倍率无效");
        return false;
    }
    if (!RequireHandlers({kGetPlayerPed, kGetStaminaDepletion,
            kGetStaminaRecharge, kSetStaminaDepletion, kSetStaminaRecharge})) {
        return false;
    }
    {
        std::lock_guard lock(g_modifierMutex);
        g_stamina.active = true;
        g_stamina.depletion = depletion;
        g_stamina.recharge = recharge;
    }
    if (!Detail::VI::Queue([] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        ApplyPendingStaminaState(ped);
        XBase::Log::Info("VI: 已应用体力倍率");
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool ResetStaminaModifiers() {
    if (Stopping()) return false;
    {
        std::lock_guard lock(g_modifierMutex);
        g_stamina.active = false;
    }
    if (!Detail::VI::Ready()) return true;
    if (!Detail::VI::Queue([] {
        RestoreStaminaStateNow();
        XBase::Log::Info("VI: 已恢复原始体力倍率");
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool ProtectionAvailable(std::size_t index) {
    if (!Detail::VI::Ready() || !HavePlayer()) return false;
    switch (static_cast<Protection>(index)) {
    case Protection::NoRagdoll:
        return Detail::VI::Find(kSetPedCanRagdoll) &&
            ExecutableRva(kNoRagdollComponentRva) &&
            ExecutableRva(kSetRagdollStateRva);
    case Protection::Invisible:
        return Detail::VI::Find(kSetEntityVisible) &&
            Detail::VI::Find(kIsEntityVisible);
    case Protection::LongBreath:
        return Detail::VI::Find(kSetPedLongBreath) &&
            ExecutableRva(kBreathComponentRva) &&
            ExecutableRva(kBreathFallbackRva);
    case Protection::BulletproofTyres:
        return Detail::VI::Find(kSetVehicleTyresCanBurst) &&
            Detail::VI::Find(kGetVehiclePedIsIn) &&
            ExecutableRva(kTyresComponentRva);
    case Protection::Noclip:
        return Detail::VI::Find(kFreezeEntity) &&
            Detail::VI::Find(kIsEntityFrozen) &&
            Detail::VI::Find(kSetEntityCollision) &&
            Detail::VI::Find(kIsEntityCollisionDisabled) &&
            Detail::VI::Find(kSetEntityVelocity) &&
            Detail::VI::Find(kGetEntityCoords) &&
            Detail::VI::Find(kGetEntityHeading) &&
            Detail::VI::Find(kSetEntityCoordsAndHeading) &&
            Detail::VI::Find(kGetCameraRotation);
    default:
        return false;
    }
}

ProtectionState GetProtectionState() {
    ProtectionState result;
    result.noRagdollAvailable = ProtectionAvailable(0);
    result.invisibleAvailable = ProtectionAvailable(1);
    result.longBreathAvailable = ProtectionAvailable(2);
    result.bulletproofTyresAvailable = ProtectionAvailable(3);
    result.noclipAvailable = ProtectionAvailable(4);
    result.noRagdoll =
        g_protectionDesired[0].load(std::memory_order_acquire);
    result.invisible =
        g_protectionDesired[1].load(std::memory_order_acquire);
    result.longBreath =
        g_protectionDesired[2].load(std::memory_order_acquire);
    result.bulletproofTyres =
        g_protectionDesired[3].load(std::memory_order_acquire);
    result.noclip =
        g_protectionDesired[4].load(std::memory_order_acquire);
    result.noclipSpeed = g_noclipSpeed.load(std::memory_order_acquire);
    return result;
}

bool SetProtection(Protection feature, bool enabled) {
    if (Stopping()) return false;
    const std::size_t index = ProtectionIndex(feature);
    if (index >= kProtectionCount) {
        SetActionError("未知的防护类型");
        return false;
    }
    if (!ProtectionAvailable(index)) {
        SetActionError("当前游戏版本不支持该防护功能");
        return false;
    }
    g_protectionDesired[index].store(enabled, std::memory_order_release);
    if (!Detail::VI::Queue([enabled, index] {
        const Entity ped = GetPlayerPed();
        const Entity vehicle = ped.IsValid()
            ? Detail::VI::Invoke<Entity>(kGetVehiclePedIsIn, ped, false)
            : Entity{};
        TickProtections(ped, vehicle);
        char message[96]{};
        std::snprintf(message, sizeof(message),
            "VI: 防护 %zu 已%s", index, enabled ? "开启" : "关闭");
        XBase::Log::Info(message);
    })) {
        g_protectionDesired[index].store(false, std::memory_order_release);
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool SetNoclipSpeed(float speed) {
    if (!std::isfinite(speed)) {
        SetActionError("穿墙速度无效");
        return false;
    }
    g_noclipSpeed.store(std::clamp(speed, 1.0f, 100.0f),
        std::memory_order_release);
    ClearActionError();
    return true;
}

bool RefillPlayerArmour() {
    if (Stopping()) return false;
    if (!RequireHandlers({kGetPlayerPed, kGetPedArmourMax, kSetPedArmour})) {
        return false;
    }
    if (!Detail::VI::Queue([] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            PublishArmourParts(0);
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        // 先读齐上限再统一写入：上限异常说明 handler 与当前版本不匹配，
        // 继续写入会把垃圾数值灌进护甲组件。
        float maxima[kMaxArmourParts]{};
        for (int part = 0; part < kMaxArmourParts; ++part) {
            const float maximum =
                Detail::VI::Invoke<float>(kGetPedArmourMax, ped, part);
            if (!std::isfinite(maximum) || maximum <= 0.0f
                || maximum > kMaxArmourValue) {
                char detail[128]{};
                std::snprintf(detail, sizeof(detail),
                    "VI: 护甲部位 %d 上限异常（%.3f），已跳过", part,
                    static_cast<double>(maximum));
                XBase::Log::Warn(detail);
                continue;
            }
            maxima[part] = maximum;
        }
        int parts = 0;
        for (int part = 0; part < kMaxArmourParts; ++part) {
            if (maxima[part] <= 0.0f) continue;
            if (!Detail::VI::InvokeChecked(
                    kSetPedArmour, ped, maxima[part], part)) {
                continue;
            }
            ++parts;
        }
        PublishArmourParts(parts);
        if (parts == 0) {
            SetActionError("当前版本没有可补满的护甲部位");
            return;
        }
        char message[96]{};
        std::snprintf(message, sizeof(message),
            "VI: 已补满 %d 个护甲部位", parts);
        XBase::Log::Info(message);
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
    const int maximum = std::clamp(
        g_maxWantedLevel.load(std::memory_order_acquire), 0, kMaxWantedLevel);
    level = std::clamp(level, 0, maximum);
    if (g_wantedFrozen.load(std::memory_order_acquire)) {
        g_frozenWantedLevel.store(level, std::memory_order_release);
    }
    if (!Detail::VI::Queue([level, maximum] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        Detail::VI::Invoke<void>(kSetMaxWantedLevel, maximum);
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

bool SetMaxWantedLevel(int level) {
    if (Stopping()) return false;
    level = std::clamp(level, 0, kMaxWantedLevel);
    if (!RequireHandlers({kSetMaxWantedLevel, kGetPlayerPed,
            kSetPlayerWantedLevel})) {
        return false;
    }
    g_maxWantedLevel.store(level, std::memory_order_release);
    if (g_wantedFrozen.load(std::memory_order_acquire) &&
        g_frozenWantedLevel.load(std::memory_order_acquire) > level) {
        g_frozenWantedLevel.store(level, std::memory_order_release);
    }
    if (!Detail::VI::Queue([level] {
        Detail::VI::Invoke<void>(kSetMaxWantedLevel, level);
        if (g_wantedFrozen.load(std::memory_order_acquire)) {
            const Entity ped = GetPlayerPed();
            if (ped.IsValid()) {
                Detail::VI::Invoke<void>(kSetPlayerWantedLevel, ped,
                    g_frozenWantedLevel.load(std::memory_order_acquire));
            }
        }
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

int GetMaxWantedLevel() {
    return g_maxWantedLevel.load(std::memory_order_acquire);
}

bool SetPlayerHealth(float health) {
    if (Stopping()) return false;
    if (!std::isfinite(health)) {
        SetActionError("生命值无效");
        return false;
    }
    const int target = std::clamp(static_cast<int>(std::lround(health)), 1, 100000);
    if (!RequireHandlers({kGetPlayerPed, kGetEntityHealth, kSetEntityHealth})) {
        return false;
    }
    if (!Detail::VI::Queue([target] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        int desired = target;
        if (Detail::VI::Find(kGetPedMaxHealth)) {
            const int maximum = Detail::VI::Invoke<int>(kGetPedMaxHealth, ped);
            if (maximum > 0) desired = std::min(desired, maximum);
        }
        if (!Detail::VI::InvokeChecked(kSetEntityHealth, ped, desired,
                Entity{}, false, std::int32_t{0})) {
            SetActionError("设置生命值失败：Native 调用未完成");
            return;
        }
        const int actual = Detail::VI::Invoke<int>(kGetEntityHealth, ped);
        {
            std::lock_guard lock(g_snapshotMutex);
            g_player.health = actual;
        }
        if (actual <= 0) {
            SetActionError("生命值写入后回读失败");
            return;
        }
        char message[96]{};
        std::snprintf(message, sizeof(message),
            "VI: 生命值 %d -> %d（回读确认）", target, actual);
        XBase::Log::Info(message);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool RefillPlayerHealth() {
    if (Stopping()) return false;
    if (!RequireHandlers({kGetPlayerPed, kGetEntityHealth, kGetPedMaxHealth,
            kSetEntityHealth})) {
        return false;
    }
    if (!Detail::VI::Queue([] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        int maxHealth = Detail::VI::Invoke<int>(kGetPedMaxHealth, ped);
        if (maxHealth <= 0) maxHealth = 200;
        if (!Detail::VI::InvokeChecked(kSetEntityHealth, ped, maxHealth,
                Entity{}, false, std::int32_t{0})) {
            SetActionError("回复生命值失败：Native 调用未完成");
            return;
        }
        const int actual = Detail::VI::Invoke<int>(kGetEntityHealth, ped);
        {
            std::lock_guard lock(g_snapshotMutex);
            g_player.health = actual;
            g_player.maxHealth = maxHealth;
        }
        if (actual < maxHealth) {
            SetActionError("生命值回复后回读未达到上限");
        }
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool FreezeWantedLevel(bool enabled, int level) {
    level = std::clamp(level, 0, std::clamp(
        g_maxWantedLevel.load(std::memory_order_acquire), 0, kMaxWantedLevel));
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
    if (!RequireHandlers({kGetPlayerPed, kSetPlayerInfiniteAmmo})) return false;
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
            {
                std::lock_guard lock(g_modifierMutex);
                if (g_ammoPed != ped) {
                    if (g_ammoPed.IsValid()) {
                        if (g_ammoOriginal.valid) {
                            Detail::VI::Invoke<void>(kSetPlayerInfiniteAmmo,
                                g_ammoPed, g_ammoOriginal.inventory);
                            if (g_ammoOriginal.weaponValid) {
                                RestoreAmmoFlag(
                                    g_ammoPed, g_ammoOriginal.weapon);
                            }
                        } else {
                            Detail::VI::Invoke<void>(
                                kSetPlayerInfiniteAmmo, g_ammoPed, false);
                        }
                    }
                    g_ammoPed = ped;
                    g_ammoOriginal = {};
                    ReadAmmoFlags(ped, g_ammoOriginal);
                }
            }
            ok = Detail::VI::InvokeChecked(kSetPlayerInfiniteAmmo, ped, true);
            g_infiniteAmmoApplied.store(ok, std::memory_order_release);
        } else {
            std::lock_guard lock(g_modifierMutex);
            const Entity target = g_ammoPed.IsValid() ? g_ammoPed : ped;
            if (g_ammoOriginal.valid) {
                Detail::VI::Invoke<void>(kSetPlayerInfiniteAmmo, target,
                    g_ammoOriginal.inventory);
                if (g_ammoOriginal.weaponValid) {
                    RestoreAmmoFlag(target, g_ammoOriginal.weapon);
                }
                ok = true;
            } else {
                ok = Detail::VI::InvokeChecked(
                    kSetPlayerInfiniteAmmo, target, false);
            }
            g_ammoPed = {};
            g_ammoOriginal = {};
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
    result.giveWeapon = Detail::VI::Find(kGiveWeaponToPed) != nullptr;
    result.setCount = Detail::VI::Find(kSetInventoryItemCount) != nullptr;
    InventoryApi api;
    result.inventory = BuildInventoryApi(api, nullptr);
    result.infiniteAmmo = Detail::VI::Find(kSetPlayerInfiniteAmmo) != nullptr;
    result.currentWeaponAmmoRefill =
        Detail::VI::Find(kRefillAmmoInCurrentPedWeapon) != nullptr;
    return result;
}

std::uint32_t WeaponItemHash(std::uint32_t weaponSpecHash) {
    return WeaponItemHashForSpec(weaponSpecHash);
}

bool GiveWeapon(std::uint32_t weaponHash, int quantity) {
    if (Stopping()) return false;
    if (PendingWeaponGiveActive()) {
        SetActionError("上一条武器发放仍在等待库存登记");
        return false;
    }
    if (weaponHash == 0 || quantity <= 0) {
        SetActionError("武器或数量无效");
        return false;
    }
    quantity = std::clamp(quantity, 1, 1000);
    if (!RequireHandlers({kGetPlayerPed})) return false;
    InventoryApi inventoryApi;
    const char* inventoryReason = nullptr;
    const bool canInventory = BuildInventoryApi(inventoryApi, &inventoryReason);
    if (!canInventory) {
        SetActionError(inventoryReason
            ? inventoryReason : "当前版本缺少库存写入能力");
        return false;
    }
    StoreWeaponSnapshot(weaponHash, quantity, 0, false, false, false);
    const std::uint32_t presetHash = WeaponItemHash(weaponHash);

    // 32 字节库存定义表里，预设/配方通常是父物品的子项。父物品 key 只写进
    // 日志用于诊断，不拿它扫描实例、也不写它的数量，避免把整类武器的
    // 计数器当成弹药，或把弹药写到同系列的别的枪上。
    std::uint32_t containerHash = 0;
    std::size_t definitionCount = 0;
    {
        std::vector<ItemDefinitionEntry> entries;
        definitionCount = EnumerateItemDefinitions(
            Detail::VI::ImageBase(), entries);
        if (definitionCount > 0) {
            if (presetHash) {
                containerHash =
                    FindDefinitionContaining(entries, presetHash, nullptr);
            }
            if (!containerHash && weaponHash != presetHash) {
                containerHash = FindDefinitionContaining(
                    entries, weaponHash, nullptr);
            }
        }
    }

    // 只有能通过 0x3339ED0 解析出容器定义的目录键才会被加物品事务接受，
    // 其余键会被静默丢弃，所以先排序过滤再提交。
    std::vector<WeaponItemCandidate> candidates;
    CollectWeaponItemCandidates(presetHash, weaponHash, candidates);
    std::vector<std::uint32_t> itemKeys =
        RankWeaponItemCandidates(candidates);
    std::string catalogueError;
    if (itemKeys.empty()) {
        // 目录里没有可解析的键时不提前失败：武器可能已经拥有，先让游戏线程
        // 走一遍实例扫描与装备，再按真实结果返回。
        LogWeaponCatalogueSample(presetHash, weaponHash, 8);
        char message[320]{};
        std::snprintf(message, sizeof(message),
            "当前版本没有可解析的武器目录键（武器 0x%08X，预设 0x%08X，"
            "候选 %zu 个，父物品 0x%08X）", weaponHash, presetHash,
            candidates.size(), containerHash);
        catalogueError = message;
        itemKeys.push_back(weaponHash);
    }
    const std::uint32_t itemHash = itemKeys.front();
    {
        bool catalogKnown = false;
        const bool inCatalog = ItemGiveTableContains(itemHash, catalogKnown);
        const std::uintptr_t base = Detail::VI::ImageBase();
        const bool itemCatalogue = ItemCatalogueContains(base, itemHash);
        const bool specCatalogue = ItemCatalogueContains(base, weaponHash);
        char message[512]{};
        std::snprintf(message, sizeof(message),
            "VI: 武器 0x%08X 规格目录%s，预设 0x%08X，首选物品键 0x%08X"
            "（目录%s，GIVE_ITEM 表%s），父物品 0x%08X（定义表 %zu 项，"
            "候选 %zu 个）",
            weaponHash, specCatalogue ? "命中" : "未收录",
            presetHash, itemHash,
            itemCatalogue ? "命中" : "未收录",
            catalogKnown ? (inCatalog ? "命中" : "未收录") : "未知",
            containerHash, definitionCount, itemKeys.size());
        XBase::Log::Info(message);
        char line[512]{};
        int used = std::snprintf(line, sizeof(line), "VI: 候选键");
        for (std::size_t index = 0;
             index < candidates.size() && index < 6; ++index) {
            if (used < 0 ||
                static_cast<std::size_t>(used) >= sizeof(line)) {
                break;
            }
            const WeaponItemCandidate& candidate = candidates[index];
            const int written = std::snprintf(line + used,
                sizeof(line) - static_cast<std::size_t>(used),
                " 0x%08X%s%s", candidate.key,
                candidate.resolvable ? "" : "(不可解析)",
                candidate.containerMatches ? "(容器命中)" : "");
            if (written < 0) break;
            used += written;
        }
        if (used > 0) XBase::Log::Info(line);
    }
    auto outcome = std::make_shared<ActionOutcome>();
    if (!Detail::VI::Queue([weaponHash, itemHash, containerHash, quantity,
            itemKeys, outcome, catalogueError] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            outcome->error = "本地 Ped 尚未就绪";
            outcome->done.store(true, std::memory_order_release);
            return;
        }

        // 统一交给跨帧重试：先扫描已有实例，没有就提交引擎加物品事务，
        // 随后全表扫描确认实例是否真的生成。
        QueueWeaponGiveRetry(weaponHash, quantity, itemHash, containerHash,
            itemKeys, false, outcome,
            catalogueError.empty() ? "背包中没有该武器实例"
                                   : catalogueError.c_str());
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
            // 实例扫描找不到时按库存哈希表兜底。武器弹药在库存表里通常
            // 以“规格 hash”为键，预设 hash 只作为备选；写入后回读校验。
            if (!ok) {
                const std::uint32_t mappedHash = WeaponItemHash(weaponHash);
                InventoryApi api;
                if (BuildInventoryApi(api, nullptr)) {
                    void* inventory = LocalPlayerInventoryNow(api);
                    const std::uint32_t candidates[2] = {
                        weaponHash, mappedHash};
                    for (const std::uint32_t key : candidates) {
                        if (ok || !key) continue;
                        const char* mapError = nullptr;
                        int mapActual = 0;
                        if (WriteWeaponCountViaMap(api, inventory, ped, key,
                                count, mapActual, &mapError)) {
                            ok = true;
                            actual = mapActual;
                            writeError = nullptr;
                        } else if (mapError) {
                            writeError = mapError;
                        }
                    }
                    // 定义表里没有预设 hash 时，按规格/预设全表扫描实例。
                    if (!ok && inventory) {
                        WeaponInstanceHit hit;
                        if (FindWeaponInstanceEverywhere(api, inventory,
                                weaponHash, mappedHash, hit)) {
                            const char* scanError = nullptr;
                            int scanActual = 0;
                            if (WriteWeaponCountToItem(hit.item, count,
                                    scanActual, &scanError)) {
                                CacheWeaponDefinition(weaponHash, hit);
                                ok = true;
                                actual = scanActual;
                                writeError = nullptr;
                            } else if (scanError) {
                                writeError = scanError;
                            }
                        }
                    }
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

bool RefillCurrentWeaponAmmo() {
    if (Stopping()) return false;
    if (!RequireHandlers({kGetPlayerPed, kRefillAmmoInCurrentPedWeapon})) {
        return false;
    }
    if (!Detail::VI::Queue([] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        if (!Detail::VI::Invoke<bool>(kRefillAmmoInCurrentPedWeapon, ped)) {
            SetActionError("补弹失败：当前没有可补弹的武器");
            return;
        }
        XBase::Log::Info("VI: 当前武器已补满弹药");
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
            kGetVehiclePedIsIn, kGetEntityHeading,
            kSetEntityCoordsAndHeading, kSetFocus, kClearFocus,
            kRequestCollisionAtCoord, kHasCollisionLoadedAtCoord,
            kGetGroundZForCoord, kDoesEntityExist})) {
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
        const float heading = Detail::VI::Invoke<float>(
            kGetEntityHeading, entity);
        StartTeleportOnGameThread(
            ped, entity, target, heading, true, includeVehicle, false);
        XBase::Log::Info("VI: 已提交地图标点传送，等待碰撞加载");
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
    if (!RequireHandlers({kGetPlayerPed, kGetVehiclePedIsIn,
            kGetEntityHeading, kSetEntityCoordsAndHeading, kSetFocus,
            kClearFocus, kRequestCollisionAtCoord,
            kHasCollisionLoadedAtCoord, kGetGroundZForCoord,
            kDoesEntityExist})) {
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
        const float heading = Detail::VI::Invoke<float>(
            kGetEntityHeading, entity);
        StartTeleportOnGameThread(
            ped, entity, target, heading, false, includeVehicle, false);
        XBase::Log::Info("VI: 已提交坐标传送，等待碰撞加载");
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
            kGetWaypointCoords, kGetEntityHeading,
            kSetEntityCoordsAndHeading, kSetFocus, kClearFocus,
            kRequestCollisionAtCoord, kHasCollisionLoadedAtCoord,
            kGetGroundZForCoord, kDoesEntityExist})) {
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
        const float heading = Detail::VI::Invoke<float>(
            kGetEntityHeading, vehicle);
        StartTeleportOnGameThread(
            ped, vehicle, target, heading, true, true, true);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

TeleportStatus GetTeleportStatus() {
    TeleportStatus status;
    std::lock_guard lock(g_teleportMutex);
    status.busy = g_teleport.active;
    status.placed = g_teleport.phase == TeleportPhase::Placed;
    status.target = g_teleport.target;
    status.state = TeleportPhaseName(g_teleport.phase);
    status.startedAtMs = g_teleport.startedAtMs;
    return status;
}

void CancelTeleport() {
    if (!Detail::VI::Ready() ||
        !g_teleportBusy.load(std::memory_order_acquire)) {
        return;
    }
    Detail::VI::Queue([] {
        if (g_teleportBusy.load(std::memory_order_acquire)) {
            FinishTeleportOnGameThread(TeleportPhase::Cancelled);
        }
    });
}

int GetSavedLocationCount() {
    std::lock_guard lock(g_locationMutex);
    if (!EnsureLocationsLoadedLocked()) return 0;
    return static_cast<int>(g_locations.size());
}

const SavedLocation* GetSavedLocation(int index) {
    static thread_local std::string name;
    static thread_local SavedLocation entry;
    std::lock_guard lock(g_locationMutex);
    if (!EnsureLocationsLoadedLocked() || index < 0 ||
        index >= static_cast<int>(g_locations.size())) {
        return nullptr;
    }
    const LocationRecord& record = g_locations[static_cast<std::size_t>(index)];
    name = record.name;
    entry.name = name.c_str();
    entry.position = record.position;
    entry.heading = record.heading;
    return &entry;
}

bool SaveCurrentLocation(const char* name) {
    if (Stopping()) return false;
    if (!name || !ValidLocationName(name)) {
        SetActionError("地点名称无效");
        return false;
    }
    const std::string copy(name);
    if (!RequireHandlers({kGetPlayerPed, kGetVehiclePedIsIn,
            kGetEntityCoords, kGetEntityHeading})) {
        return false;
    }
    if (!Detail::VI::Queue([copy] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        Entity entity = ped;
        const Entity vehicle = Detail::VI::Invoke<Entity>(
            kGetVehiclePedIsIn, ped, false);
        if (vehicle.IsValid()) entity = vehicle;
        const Vector3 position = Detail::VI::Invoke<Vector3>(
            kGetEntityCoords, entity, true);
        const float heading = Detail::VI::Invoke<float>(
            kGetEntityHeading, entity);
        if (!std::isfinite(position.x) || !std::isfinite(position.y) ||
            !std::isfinite(position.z) || !std::isfinite(heading)) {
            SetActionError("读取当前位置失败");
            return;
        }
        if (!SaveLocationRecord({copy, position, heading})) {
            SetActionError("保存地点失败，无法写入地点文件");
            return;
        }
        ClearActionError();
        XBase::Log::Info("VI: 已保存地点 " + copy);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool TeleportToSavedLocation(int index) {
    if (Stopping()) return false;
    LocationRecord record;
    {
        std::lock_guard lock(g_locationMutex);
        if (!EnsureLocationsLoadedLocked() || index < 0 ||
            index >= static_cast<int>(g_locations.size())) {
            SetActionError("收藏地点索引无效");
            return false;
        }
        record = g_locations[static_cast<std::size_t>(index)];
    }
    if (!RequireHandlers({kGetPlayerPed, kGetVehiclePedIsIn,
            kGetEntityHeading, kSetEntityCoordsAndHeading, kSetFocus,
            kClearFocus, kRequestCollisionAtCoord,
            kHasCollisionLoadedAtCoord, kGetGroundZForCoord,
            kDoesEntityExist})) {
        return false;
    }
    if (!Detail::VI::Queue([record] {
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        const Entity vehicle = Detail::VI::Invoke<Entity>(
            kGetVehiclePedIsIn, ped, false);
        const Entity entity = vehicle.IsValid() ? vehicle : ped;
        StartTeleportOnGameThread(ped, entity, record.position,
            record.heading, false, vehicle.IsValid(), vehicle.IsValid());
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool DeleteSavedLocation(int index) {
    std::lock_guard lock(g_locationMutex);
    if (!EnsureLocationsLoadedLocked() || index < 0 ||
        index >= static_cast<int>(g_locations.size())) {
        SetActionError("收藏地点索引无效");
        return false;
    }
    std::vector<LocationRecord> updated = g_locations;
    updated.erase(updated.begin() + index);
    const std::filesystem::path path = LocationPath();
    if (path.empty() || !WriteLocationFile(path, updated)) {
        SetActionError("删除地点失败，无法写入地点文件");
        return false;
    }
    g_locations = std::move(updated);
    g_locationsLoaded = true;
    ClearActionError();
    return true;
}

void ReloadSavedLocations() {
    std::lock_guard lock(g_locationMutex);
    g_locations.clear();
    g_locationsLoaded = false;
    EnsureLocationsLoadedLocked();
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

bool RefillVehicleFuel() {
    return QueueVehicleAction({kSetVehicleFuel}, [](const Entity& vehicle) {
        Detail::VI::Invoke<void>(kSetVehicleFuel, vehicle, 1.0f);
    });
}

bool VehicleNitroAvailable() {
    return NitroHandlersAvailable();
}

bool SetVehicleNitro(bool enabled) {
    if (Stopping()) return false;
    if (!NitroHandlersAvailable()) {
        SetActionError("当前游戏版本不支持氮气部件");
        return false;
    }
    g_nitroDesired.store(enabled, std::memory_order_release);
    if (!Detail::VI::Queue([enabled] {
        if (!enabled) {
            RestoreNitroOnGameThread();
            return;
        }
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            return;
        }
        const Entity vehicle = Detail::VI::Invoke<Entity>(
            kGetVehiclePedIsIn, ped, false);
        TickNitroOnGameThread(vehicle);
    })) {
        g_nitroDesired.store(false, std::memory_order_release);
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool VehicleNitroEnabled() {
    return g_nitroDesired.load(std::memory_order_acquire);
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

bool TimeScaleAvailable() {
    return Detail::VI::Find(kSetTimeScale) != nullptr;
}

float GetTimeScale() {
    float value = 0.0f;
    if (ReadTimeScale(value)) return value;
    std::lock_guard lock(g_snapshotMutex);
    return g_world.timeScale;
}

bool SetTimeScale(float scale) {
    if (Stopping()) return false;
    if (!std::isfinite(scale) || scale < 0.1f || scale > 1.0f) {
        SetActionError("时间倍率必须在 0.1 到 1.0 之间");
        return false;
    }
    if (!RequireHandlers({kSetTimeScale})) return false;
    float original = 0.0f;
    if (!ReadTimeScale(original)) {
        SetActionError("当前版本无法读取时间倍率，已拒绝修改");
        return false;
    }
    {
        std::lock_guard lock(g_modifierMutex);
        if (!g_timeScaleOwned) {
            g_originalTimeScale = original;
            g_timeScaleOwned = true;
        }
    }
    if (!Detail::VI::Queue([scale] {
        if (!Detail::VI::InvokeChecked(kSetTimeScale, scale)) {
            SetActionError("设置时间倍率失败：Native 调用未完成");
            return;
        }
        {
            std::lock_guard lock(g_snapshotMutex);
            g_world.timeScale = scale;
        }
        char message[80]{};
        std::snprintf(message, sizeof(message),
            "VI: 时间倍率已设为 %.2f", scale);
        XBase::Log::Info(message);
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool RestoreTimeScale() {
    if (Stopping()) return false;
    if (!RequireHandlers({kSetTimeScale})) return false;
    float original = 1.0f;
    {
        std::lock_guard lock(g_modifierMutex);
        if (!g_timeScaleOwned) {
            ClearActionError();
            return true;
        }
        original = g_originalTimeScale;
    }
    if (!Detail::VI::Queue([original] {
        if (!Detail::VI::InvokeChecked(kSetTimeScale, original)) {
            SetActionError("恢复时间倍率失败：Native 调用未完成");
            return;
        }
        {
            std::lock_guard lock(g_modifierMutex);
            g_timeScaleOwned = false;
        }
        {
            std::lock_guard lock(g_snapshotMutex);
            g_world.timeScale = original;
        }
        XBase::Log::Info("VI: 已恢复原始时间倍率");
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool WeatherAvailable() {
    return Detail::VI::Find(kGetWeather) != nullptr &&
        Detail::VI::Find(kSetWeather) != nullptr;
}

int GetWeatherTypes(std::uint32_t* hashes, int capacity) {
    if (!hashes || capacity <= 0) return 0;
    const std::vector<std::uint32_t> loaded = LoadedWeatherTypes();
    const int count = static_cast<int>(
        std::min<std::size_t>(loaded.size(), static_cast<std::size_t>(capacity)));
    std::copy_n(loaded.begin(), count, hashes);
    return count;
}

bool SetWeather(std::uint32_t weatherHash) {
    if (Stopping()) return false;
    if (!RequireHandlers({kGetWeather, kSetWeather})) return false;
    const std::vector<std::uint32_t> loaded = LoadedWeatherTypes();
    if (std::find(loaded.begin(), loaded.end(), weatherHash) == loaded.end()) {
        SetActionError("该天气未在当前会话加载，已拒绝设置");
        return false;
    }
    if (!Detail::VI::Queue([weatherHash] {
        {
            std::lock_guard lock(g_modifierMutex);
            if (!g_weatherOwned) {
                WeatherState original;
                if (!Detail::VI::InvokeChecked(kGetWeather,
                        &original.previous, &original.next, &original.blend) ||
                    !std::isfinite(original.blend) ||
                    !ReadWeatherState(original)) {
                    SetActionError("无法读取当前天气，已拒绝修改");
                    return;
                }
                g_originalWeather = original;
                g_weatherOwned = true;
            }
        }
        if (!Detail::VI::InvokeChecked(
                kSetWeather, weatherHash, weatherHash, 0.0f, true)) {
            SetActionError("设置天气失败：Native 调用未完成");
            return;
        }
        {
            std::lock_guard lock(g_snapshotMutex);
            g_world.weather = weatherHash;
            g_world.weatherNext = weatherHash;
            g_world.weatherBlend = 0.0f;
            g_world.weatherFrozen = true;
            g_world.weatherValid = true;
        }
        XBase::Log::Info("VI: 天气已切换");
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool RestoreWeather() {
    if (Stopping()) return false;
    if (!RequireHandlers({kSetWeather})) return false;
    WeatherState original;
    {
        std::lock_guard lock(g_modifierMutex);
        if (!g_weatherOwned) {
            ClearActionError();
            return true;
        }
        original = g_originalWeather;
    }
    if (!Detail::VI::Queue([original] {
        if (!Detail::VI::InvokeChecked(kSetWeather, original.previous,
                original.next, original.blend, original.frozen)) {
            SetActionError("恢复天气失败：Native 调用未完成");
            return;
        }
        {
            std::lock_guard lock(g_modifierMutex);
            g_weatherOwned = false;
        }
        XBase::Log::Info("VI: 已恢复原始天气");
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

ProgressState GetProgressState() {
    ProgressState result;
    result.attributesAvailable = Detail::VI::Ready() &&
        Detail::VI::Find(kSetRank) && Detail::VI::Find(kSetStat);
    result.relationshipAvailable = Detail::VI::Ready() &&
        Detail::VI::Find(kSetRelationship) &&
        Detail::VI::Find(kSetRelationshipGrade) &&
        Detail::VI::Find(kGetRelationship);
    result.criminalAvailable = Detail::VI::Ready() &&
        Detail::VI::Find(kSetCriminalScore) &&
        Detail::VI::Find(kGetCriminalLevel) &&
        Detail::VI::Find(kGetCriminalState) &&
        Detail::VI::Find(kResetCriminalRecord) &&
        Detail::VI::Find(kTransitionCriminalRecord);
    result.cashTransactionAvailable = CashTransactionAvailable();
    std::lock_guard lock(g_progressMutex);
    result.cashTransactionActive = g_cashTransaction.active;
    result.relationshipPending = g_pendingRelation >= 0;
    result.criminalPending[0] = g_criminal[0].active;
    result.criminalPending[1] = g_criminal[1].active;
    const ProgressPhase phase = g_cashTransaction.active
        ? ProgressPhase::CashPending : g_progressPhase;
    result.state = ProgressPhaseName(phase);
    return result;
}

bool SetCharacterAttributes(
    int character, int health, int stamina, int melee, int focus) {
    if (Stopping()) return false;
    if (character < 0 || character > 1) {
        SetActionError("角色索引无效");
        return false;
    }
    const std::array<int, 4> values{
        std::clamp(health, 0, kMaxAttributeRank),
        std::clamp(stamina, 0, kMaxAttributeRank),
        std::clamp(melee, 0, kMaxAttributeRank),
        std::clamp(focus, 0, kMaxAttributeRank),
    };
    if (!RequireHandlers({kSetRank, kSetStat})) return false;
    {
        std::lock_guard lock(g_progressMutex);
        g_progressPhase = ProgressPhase::Pending;
    }
    if (!Detail::VI::Queue([character, values] {
        for (int attribute = 0; attribute < 4; ++attribute) {
            Detail::VI::Invoke<void>(kSetRank,
                kCharacterHashes[character], attribute, values[attribute]);
            Detail::VI::Invoke<void>(kSetRank,
                kCharacterHashes[character],
                attribute + kAttributeRankOffset,
                values[attribute]);
            struct StatId {
                std::uint32_t kind;
                std::uint32_t item;
                std::uint32_t scope;
                std::int32_t index;
            };
            for (const std::uint32_t kind :
                    {kStatKindPrimary, kStatKindSecondary}) {
                StatId id{kind, kAttributeItems[attribute],
                    kCharacterScopes[character], -1};
                if (!Detail::VI::Invoke<bool>(
                        kSetStat, &id, values[attribute])) {
                    SetActionError("写入角色属性失败");
                    std::lock_guard lock(g_progressMutex);
                    g_progressPhase = ProgressPhase::Failed;
                    return;
                }
            }
        }
        std::lock_guard lock(g_progressMutex);
        g_progressPhase = ProgressPhase::Applied;
        XBase::Log::Info("VI: 角色属性已提交");
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool SetRelationshipPoints(int points) {
    if (Stopping()) return false;
    points = std::clamp(points, 0, kMaxRelationshipPoints);
    if (!RequireHandlers({kSetRelationship, kSetRelationshipGrade,
            kGetRelationship})) {
        return false;
    }
    if (!Detail::VI::Queue([points] {
        const std::uintptr_t object = RelationshipObject();
        if (!object || !SubmitRelationship(points, object)) {
            SetActionError("提交伴侣关系点数失败");
            std::lock_guard lock(g_progressMutex);
            g_progressPhase = ProgressPhase::Failed;
            return;
        }
        std::lock_guard lock(g_progressMutex);
        g_pendingRelation = points;
        g_relationDueAtMs = XBase::Platform::MonotonicMilliseconds() +
            kRelationshipGradeDelayMs;
        g_relationOwner = object;
        g_progressPhase = ProgressPhase::Pending;
        XBase::Log::Info("VI: 已提交伴侣关系点数，等待等级同步");
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool SetCriminalRecord(int character, int level) {
    if (Stopping()) return false;
    if (character < 0 || character > 1 ||
        level < 0 || level > kMaxCriminalLevel) {
        SetActionError("犯罪档案参数无效");
        return false;
    }
    if (!RequireHandlers({kSetCriminalScore, kGetCriminalLevel,
            kGetCriminalState, kResetCriminalRecord,
            kTransitionCriminalRecord})) {
        return false;
    }
    if (!Detail::VI::Queue([character, level] {
        std::lock_guard lock(g_progressMutex);
        if (g_criminal[character].active) return;
        const std::uint64_t now = XBase::Platform::MonotonicMilliseconds();
        g_criminal[character] = {true, level, 0, false, now, now};
        g_progressPhase = ProgressPhase::Pending;
        XBase::Log::Info("VI: 已提交犯罪档案变更，等待分步转换");
    })) {
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

bool CashTransactionAvailable() {
    if (!Detail::VI::Ready() || !VerifiedScarlettProfile() ||
        !HavePlayer()) {
        return false;
    }
    if (!ExecutableRva(kGetLocalPlayerInventory) ||
        !ExecutableRva(kCashBalanceRva) ||
        !ExecutableRva(kCashGrantRva)) {
        return false;
    }
    return Detail::VI::Find(kGetPlayerPed) != nullptr;
}

bool AddCashByTransaction(std::int64_t amount) {
    if (Stopping()) return false;
    if (amount <= 0 || amount > kMaxTransactionCash) {
        SetActionError("交易式加现金范围是 1 到 10000000");
        return false;
    }
    if (!CashTransactionAvailable()) {
        SetActionError("当前版本不支持交易式加现金");
        return false;
    }
    {
        std::lock_guard lock(g_progressMutex);
        if (g_cashTransaction.active) {
            SetActionError("已有现金交易正在进行");
            return false;
        }
        g_progressPhase = ProgressPhase::CashPending;
    }
    if (!Detail::VI::Queue([amount] {
        {
            std::lock_guard lock(g_progressMutex);
            if (g_cashTransaction.active) return;
        }
        const Entity ped = GetPlayerPed();
        if (!ped.IsValid()) {
            SetActionError("本地 Ped 尚未就绪");
            std::lock_guard lock(g_progressMutex);
            g_progressPhase = ProgressPhase::CashFailed;
            return;
        }
        InventoryApi api;
        const char* error = nullptr;
        if (!BuildInventoryApi(api, &error)) {
            SetActionError(error ? error : "现金库存不可用");
            std::lock_guard lock(g_progressMutex);
            g_progressPhase = ProgressPhase::CashFailed;
            return;
        }
        void* owner = api.getLocalPlayerInventory();
        if (!owner) {
            SetActionError("本地玩家库存尚未就绪");
            std::lock_guard lock(g_progressMutex);
            g_progressPhase = ProgressPhase::CashFailed;
            return;
        }
        CashTransactionWork work;
        work.active = true;
        work.ped = ped;
        work.owner = owner;
        work.remaining = amount;
        work.submittedAtMs = XBase::Platform::MonotonicMilliseconds();
        if (!SubmitCashBatch(work)) {
            SetActionError("提交现金奖励交易失败");
            std::lock_guard lock(g_progressMutex);
            g_progressPhase = ProgressPhase::CashFailed;
            return;
        }
        {
            std::lock_guard lock(g_progressMutex);
            g_cashTransaction = work;
            g_progressPhase = ProgressPhase::CashPending;
        }
        char message[128]{};
        std::snprintf(message, sizeof(message),
            "VI: 现金奖励交易 %u 已提交，等待余额确认",
            work.transaction);
        XBase::Log::Info(message);
    })) {
        std::lock_guard lock(g_progressMutex);
        g_progressPhase = ProgressPhase::CashFailed;
        SetActionError("动作无法排入游戏线程");
        return false;
    }
    ClearActionError();
    return true;
}

} // namespace XBase::VI
