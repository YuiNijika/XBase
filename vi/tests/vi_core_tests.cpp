#include "vi/Pattern.h"
#include "vi/Profile.h"
#include "vi/NativeInvoker.h"

#include <XBase/Json.h>
#include <XBase/VI.h>

#include <cstdio>
#include <cstring>
#include <string>

namespace {

int g_failures = 0;
int g_checks = 0;

void Check(bool condition, const char* name) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::printf("[FAIL] %s\n", name);
    }
}

void TestPattern() {
    const auto parsed = XBase::Detail::VI::ParsePattern("48 8B ?? 89");
    Check(parsed.has_value(), "pattern parses");
    if (!parsed) return;
    Check(parsed->bytes.size() == 4, "pattern byte count");
    Check(parsed->masks[2] == 0, "wildcard mask");

    const unsigned char buffer[] = {
        0x00, 0x48, 0x8B, 0x11, 0x89, 0x00,
        0x48, 0x8B, 0x22, 0x89, 0x00,
    };
    const auto match = XBase::Detail::VI::ScanPattern(
        buffer, sizeof(buffer), *parsed);
    Check(match.count == 2, "pattern finds two matches");
    Check(match.address == reinterpret_cast<std::uintptr_t>(buffer + 1),
        "pattern first address");

    const auto invalid = XBase::Detail::VI::ParsePattern("48 8B ? 89");
    Check(!invalid.has_value(), "invalid pattern rejected");
}

void TestProfile() {
    IMAGE_NT_HEADERS64 headers{};
    headers.Signature = IMAGE_NT_SIGNATURE;
    headers.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    headers.FileHeader.TimeDateStamp = 0x6AF783D4;
    headers.OptionalHeader.SizeOfImage = 0x0B06D000;
    const auto* profile = XBase::Detail::VI::MatchProfile(headers);
    Check(profile != nullptr, "known profile matches");
    Check(profile && profile->validated, "known profile validated");

    headers.FileHeader.TimeDateStamp = 1;
    Check(XBase::Detail::VI::MatchProfile(headers) == nullptr,
        "unknown timestamp rejected");
}

void TestJson() {
    const std::string text =
        R"({"general":{"language":"zh","theme":1},"player":{"godMode":true}})";
    const auto value = XBase::Json::Value::Parse(text);
    Check(value.IsObject(), "json object");
    Check(value["general"]["language"].AsString() == "zh", "json string");
    Check(value["general"]["theme"].AsInt() == 1, "json integer");
    Check(value["player"]["godMode"].AsBool(), "json bool");
    const std::string serialized = value.Serialize(false);
    const auto reparsed = XBase::Json::Value::Parse(serialized);
    Check(reparsed["general"]["language"].AsString() == "zh", "json roundtrip");
}

void TestNativeQueueGuards() {
    Check(!XBase::Detail::VI::Queue([] {}), "queue rejected before init");
    Check(!XBase::Detail::VI::FlushActions(1), "flush rejected before init");
    Check(!XBase::VI::GameImageReady(),
        "game image not reported ready in test host");
}

void TestWeaponGuards() {
    const XBase::VI::WeaponSnapshot empty = XBase::VI::GetWeaponSnapshot();
    Check(empty.hash == 0 && empty.quantity == 0, "weapon snapshot empty before init");
    Check(!empty.dispatched, "weapon snapshot not dispatched before init");
    Check(empty.actualQuantity == 0 && !empty.verified,
        "weapon snapshot has no verified count before init");

    const XBase::VI::WeaponDiagnostics diagnostics =
        XBase::VI::GetWeaponDiagnostics();
    Check(!diagnostics.giveItem && !diagnostics.setCount && !diagnostics.inventory,
        "weapon handlers unavailable before init");

    Check(!XBase::VI::GiveWeapon(0, 1), "give weapon rejects zero hash");
    Check(!XBase::VI::GiveWeapon(0x63701876, 0), "give weapon rejects zero quantity");
    Check(!XBase::VI::SetWeaponAmmo(0, 100), "set ammo rejects zero hash");
    Check(!XBase::VI::SetPlayerInfiniteAmmo(true, 0),
        "infinite ammo rejected before runtime init");

    // 规格 hash 必须在发放前转换成玩家向的 WEAPONPRESET 物品 hash；
    // NPC 的 AMBIENT 配方只由 loadout 直接挂在 NPC 身上，不进玩家库存。
    Check(XBase::VI::WeaponItemHash(0) == 0,
        "weapon item hash rejects zero spec");
    Check(XBase::VI::WeaponItemHash(0xF238661C) == 0x097F53AD,
        "weapon item hash maps Moreland 850 to standard preset");
    Check(XBase::VI::WeaponItemHash(0x63701876) == 0x6AD6A697,
        "weapon item hash maps Duke 1922 to standard preset");
    Check(XBase::VI::WeaponItemHash(0x5DD5E66D) == 0xBA1880BA,
        "weapon item hash maps Kozlov KZ-59 to standard preset");
    Check(XBase::VI::WeaponItemHash(0x29E48687) == 0xFE3A3574,
        "weapon item hash maps bat to preset");
    Check(XBase::VI::WeaponItemHash(0x12345678) == 0,
        "weapon item hash unknown spec returns zero");
}

void TestPlayerSnapshotDefaults() {
    const XBase::VI::PlayerSnapshot player = XBase::VI::GetPlayerSnapshot();
    Check(!player.valid, "player snapshot invalid before runtime init");
    Check(player.health == 0 && player.maxHealth == 0,
        "player health empty before runtime init");
    Check(player.stamina == 0.0f && player.maxStamina == 0.0f,
        "player stamina empty before runtime init");
    Check(!player.armourAvailable && player.armourParts == 0,
        "player armour empty before runtime init");
}

void TestCashGuards() {
    const XBase::VI::CashSnapshot cash = XBase::VI::GetCashSnapshot();
    Check(cash.amount == 0 && !cash.valid && !cash.available,
        "cash snapshot empty before init");
    Check(!XBase::VI::SetCash(-1), "set cash rejects negative amount");
    Check(!XBase::VI::SetCash(100), "set cash rejected before runtime init");
    Check(!XBase::VI::AddCash(0), "add cash rejects zero delta");
    Check(!XBase::VI::AddCash(100), "add cash rejected before runtime init");
}

void TestClockGuards() {
    Check(!XBase::Detail::VI::WorldClockReady(),
        "world clock unavailable before runtime init");
    Check(XBase::Detail::VI::WorldClockObject() == nullptr,
        "world clock object unavailable before runtime init");
    Check(!XBase::Detail::VI::SetWorldClockPaused(true),
        "direct clock pause rejected before runtime init");
    Check(!XBase::VI::PauseClock(true), "pause clock rejected before init");
    Check(!XBase::VI::PauseClock(false), "resume clock rejected before init");
    Check(!XBase::VI::SetClockTime(12, 0, 0),
        "set clock rejected before runtime init");
    Check(!XBase::VI::AddClockTime(1, 0, 0),
        "add clock rejected before runtime init");
}

void TestProtectionGuards() {
    const XBase::VI::ProtectionState protection =
        XBase::VI::GetProtectionState();
    Check(!protection.noRagdoll && !protection.invisible &&
            !protection.longBreath && !protection.bulletproofTyres &&
            !protection.noclip,
        "protections disabled before runtime init");
    Check(!protection.noRagdollAvailable && !protection.noclipAvailable,
        "protections unavailable before runtime init");
    Check(protection.noclipSpeed > 0.0f, "noclip speed has default");
    Check(!XBase::VI::SetProtection(
            XBase::VI::Protection::Noclip, true),
        "noclip rejected before runtime init");
    Check(XBase::VI::SetNoclipSpeed(25.0f),
        "noclip speed can be configured without runtime");
    Check(!XBase::VI::RefillPlayerArmour(),
        "armour refill rejected before runtime init");
    Check(XBase::VI::GetMaxWantedLevel() == 6,
        "max wanted level defaults to six");
    Check(!XBase::VI::SetMaxWantedLevel(3),
        "max wanted level rejected before runtime init");
    Check(XBase::VI::GetMaxWantedLevel() == 6,
        "failed max wanted change keeps previous value");
}

void TestTeleportGuards() {
    const XBase::VI::TeleportStatus status = XBase::VI::GetTeleportStatus();
    Check(!status.busy && !status.placed, "teleport idle before runtime init");
    Check(!XBase::VI::TeleportToWaypoint(false),
        "waypoint teleport rejected before runtime init");
    Check(!XBase::VI::TeleportTo(1.0f, 2.0f, 3.0f, false),
        "coordinate teleport rejected before runtime init");
    Check(!XBase::VI::TeleportVehicleToWaypoint(),
        "vehicle teleport rejected before runtime init");

    Check(!XBase::VI::SaveCurrentLocation("测试地点"),
        "location save rejected before runtime init");
    Check(!XBase::VI::SaveCurrentLocation(""),
        "location save rejects empty name");
    Check(XBase::VI::GetSavedLocation(-1) == nullptr,
        "negative location index rejected");
    Check(!XBase::VI::DeleteSavedLocation(-1),
        "location delete rejects invalid index");
    Check(!XBase::VI::TeleportToSavedLocation(0),
        "saved location teleport rejects invalid index");
}

void TestVehicleExtras() {
    Check(!XBase::VI::RefillVehicleFuel(),
        "fuel refill rejected before runtime init");
    Check(!XBase::VI::VehicleNitroAvailable(),
        "nitro unavailable before runtime init");
    Check(!XBase::VI::SetVehicleNitro(true),
        "nitro rejected before runtime init");
    Check(!XBase::VI::VehicleNitroEnabled(),
        "nitro disabled before runtime init");
}

void TestProgressGuards() {
    const XBase::VI::ProgressState progress = XBase::VI::GetProgressState();
    Check(!progress.attributesAvailable && !progress.relationshipAvailable &&
            !progress.criminalAvailable && !progress.cashTransactionAvailable,
        "progress unavailable before runtime init");
    Check(!progress.cashTransactionActive && !progress.relationshipPending,
        "progress actions idle before runtime init");
    Check(!XBase::VI::SetCharacterAttributes(0, 10, 20, 30, 40),
        "attributes rejected before runtime init");
    Check(!XBase::VI::SetRelationshipPoints(50),
        "relationship rejected before runtime init");
    Check(!XBase::VI::SetCriminalRecord(0, 3),
        "criminal record rejected before runtime init");
    Check(!XBase::VI::AddCashByTransaction(1000),
        "cash transaction rejected before runtime init");
}

void TestVehicleCatalog() {
    const int count = XBase::VI::GetVehicleCatalogCount();
    Check(count >= 300, "vehicle catalog has entries");
    const XBase::VI::VehicleCatalogEntry* first =
        XBase::VI::GetVehicleCatalogEntry(0);
    Check(first && first->model != 0 && first->displayName[0] != '\0',
        "vehicle catalog entry has model and name");
    Check(XBase::VI::GetVehicleCatalogEntry(-1) == nullptr,
        "negative vehicle catalog index rejected");
    Check(XBase::VI::GetVehicleCatalogEntry(count) == nullptr,
        "out-of-range vehicle catalog index rejected");
    Check(XBase::VI::GetVehicleCategoryName(0)[0] != '\0' &&
            XBase::VI::GetVehicleCategoryNameEn(0)[0] != '\0',
        "vehicle category names available");
    Check(!XBase::VI::VehicleSpawnAvailable(),
        "vehicle spawn unavailable before runtime init");
    Check(!XBase::VI::SpawnVehicle(1, 10.0f),
        "vehicle spawn rejected before runtime init");
    Check(!XBase::VI::GetVehicleSpawnStatus().busy,
        "vehicle spawn idle before runtime init");
}

void FillReturnValue(XBase::Detail::VI::CallContext* context) {
    auto* args = context->Arguments();
    auto* result = static_cast<std::uint64_t*>(context->ReturnValue());
    result[0] = args[0] + 1;
    result[1] = static_cast<std::uint64_t>(context->Count());
}

void CrashOnPurpose(XBase::Detail::VI::CallContext*) {
    *reinterpret_cast<volatile int*>(static_cast<std::uintptr_t>(0x10)) = 1;
}

void TestNativeContextLayout() {
    XBase::Detail::VI::CallContext context;
    context.Push(std::int32_t{7});
    context.Push(1.5f);

    const auto* raw = reinterpret_cast<const std::uint8_t*>(&context);
    Check(*reinterpret_cast<void* const*>(raw + 0x00) == context.Arguments(),
        "context args pointer at +0x00");
    Check(*reinterpret_cast<void* const*>(raw + 0x08) == context.ReturnValue(),
        "context return pointer at +0x08");
    Check(*reinterpret_cast<const std::int32_t*>(raw + 0x10) == 2,
        "context arg count at +0x10");

    const std::uint64_t* args = context.Arguments();
    Check(args[0] == 7, "int arg packed in first slot");
    float value = 0.0f;
    std::memcpy(&value, &args[1], sizeof(value));
    Check(value == 1.5f, "float arg packed in second slot");

    Check(XBase::Detail::VI::CallHandler(
              0x1122334455667788ull, &FillReturnValue, &context),
        "handler called through guarded path");
    Check(context.Result<std::uint64_t>() == 8, "handler return value");

    Check(!XBase::Detail::VI::CallHandler(
              0xDEADBEEFDEADBEEFull, &CrashOnPurpose, &context),
        "handler access violation is contained");
}

} // namespace

int main() {
    TestPattern();
    TestProfile();
    TestJson();
    TestNativeQueueGuards();
    TestWeaponGuards();
    TestPlayerSnapshotDefaults();
    TestCashGuards();
    TestClockGuards();
    TestProtectionGuards();
    TestTeleportGuards();
    TestVehicleExtras();
    TestProgressGuards();
    TestVehicleCatalog();
    TestNativeContextLayout();
    std::printf("XBaseVI tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
