#include <XBase/VIWebBridge.h>

#include <XBase/Log.h>
#include <XBase/Platform.h>
#include <XBase/VI.h>
#include <XBase/VIWebView.h>
#include <XBase/Version.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <exception>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

constexpr int kProtocolVersion = 1;
// 单次网页调用超过该时长说明游戏线程或 Native 已异常，写入日志便于定位。
constexpr std::uint64_t kSlowRequestMs = 1500;

std::unordered_map<std::string, XBase::VIWebBridge::MethodHandler> g_methods;
bool g_installed = false;

// 页面脚本注入：网页侧用 window.xbase.call 拿 Promise，用 on 订阅原生事件。
const char* const kClientScript = R"JS(
(function () {
    if (!window.chrome || !window.chrome.webview || window.xbase) {
        return;
    }

    var pending = new Map();
    var listeners = new Map();
    var nextId = 1;
    var timeoutMs = 8000;

    window.chrome.webview.addEventListener('message', function (event) {
        var data = event.data;
        if (!data) {
            return;
        }
        if (typeof data.id === 'number' && pending.has(data.id)) {
            var entry = pending.get(data.id);
            pending.delete(data.id);
            if (entry.timer) {
                clearTimeout(entry.timer);
            }
            if (data.ok) {
                entry.resolve(data.result);
            } else {
                entry.reject(new Error(data.error || 'xbase call failed'));
            }
            return;
        }
        if (typeof data.event === 'string' && listeners.has(data.event)) {
            listeners.get(data.event).forEach(function (fn) {
                fn(data.payload);
            });
        }
    });

    window.xbase = {
        call: function (method, params) {
            return new Promise(function (resolve, reject) {
                var id = nextId++;
                var entry = { resolve: resolve, reject: reject, timer: 0 };
                // 页面在控制器就绪前发出的请求可能被宿主丢弃；没有超时会让
                // Promise 永久挂起，表现为“武器目录一直读取不到”。
                entry.timer = setTimeout(function () {
                    if (pending.get(id) !== entry) {
                        return;
                    }
                    pending.delete(id);
                    reject(new Error('xbase call timeout: ' + method));
                }, timeoutMs);
                pending.set(id, entry);
                try {
                    window.chrome.webview.postMessage({
                        id: id,
                        method: method,
                        params: params || {}
                    });
                } catch (error) {
                    pending.delete(id);
                    clearTimeout(entry.timer);
                    reject(error);
                }
            });
        },
        on: function (event, fn) {
            if (!listeners.has(event)) {
                listeners.set(event, []);
            }
            listeners.get(event).push(fn);
        },
        capabilities: function () {
            return window.xbase.call('bridge.capabilities');
        }
    };
})();
)JS";

const char* LevelName(XBase::Log::Level level) {
    switch (level) {
    case XBase::Log::Level::Debug: return "debug";
    case XBase::Log::Level::Info: return "info";
    case XBase::Log::Level::Warn: return "warn";
    case XBase::Log::Level::Error:
    default: return "error";
    }
}

const char* RuntimeStateName(XBase::VI::RuntimeState state) {
    switch (state) {
    case XBase::VI::RuntimeState::Uninitialized: return "uninitialized";
    case XBase::VI::RuntimeState::Probing: return "probing";
    case XBase::VI::RuntimeState::Ready: return "ready";
    case XBase::VI::RuntimeState::ProfileMismatch: return "profileMismatch";
    case XBase::VI::RuntimeState::PatternMismatch: return "patternMismatch";
    case XBase::VI::RuntimeState::HookFailed: return "hookFailed";
    case XBase::VI::RuntimeState::Shutdown: return "shutdown";
    default: return "unknown";
    }
}

std::string FormatEntity(const XBase::VI::Entity& entity) {
    if (!entity.IsValid()) return "";
    char buffer[64]{};
    std::snprintf(buffer, sizeof(buffer), "%016llX:%016llX",
        static_cast<unsigned long long>(entity.high),
        static_cast<unsigned long long>(entity.low));
    return buffer;
}

std::string FormatAddress(std::uintptr_t value) {
    char buffer[32]{};
    std::snprintf(buffer, sizeof(buffer), "0x%llX",
        static_cast<unsigned long long>(value));
    return buffer;
}

XBase::Json::Value VectorJson(const XBase::VI::Vector3& value) {
    XBase::Json::Value result;
    result.Set("x", static_cast<double>(value.x));
    result.Set("y", static_cast<double>(value.y));
    result.Set("z", static_cast<double>(value.z));
    return result;
}

XBase::Json::Value RuntimeJson() {
    const XBase::VI::RuntimeInfo info = XBase::VI::GetRuntimeInfo();
    XBase::Json::Value result;
    result.Set("state", RuntimeStateName(info.state));
    result.Set("ready", info.ready);
    result.Set("hookInstalled", info.hookInstalled);
    result.Set("profileValidated", info.profileValidated);
    result.Set("profile", info.profile ? info.profile : "unknown");
    result.Set("status", info.status ? info.status : "");
    result.Set("handlerCount", static_cast<int>(info.handlerCount));
    result.Set("imageTimestamp", static_cast<int>(info.imageTimestamp));
    result.Set("imageSize", static_cast<int>(info.imageSize));
    result.Set("imageBase", FormatAddress(info.imageBase));
    return result;
}

XBase::Json::Value PlayerJson() {
    const XBase::VI::PlayerSnapshot player = XBase::VI::GetPlayerSnapshot();
    XBase::Json::Value result;
    result.Set("valid", player.valid);
    result.Set("ped", FormatEntity(player.ped));
    result.Set("position", VectorJson(player.position));
    result.Set("health", player.health);
    result.Set("maxHealth", static_cast<double>(player.maxHealth));
    result.Set("stamina", static_cast<double>(player.stamina));
    result.Set("maxStamina", static_cast<double>(player.maxStamina));
    result.Set("armourAvailable", player.armourAvailable);
    result.Set("armourParts", player.armourParts);
    result.Set("god", XBase::VI::PlayerInvincible());
    result.Set("maxWanted", XBase::VI::GetMaxWantedLevel());
    result.Set("updatedAtMs", static_cast<double>(player.updatedAtMs));
    return result;
}

XBase::Json::Value WeaponJson() {
    const XBase::VI::WeaponSnapshot weapon = XBase::VI::GetWeaponSnapshot();
    const XBase::VI::WeaponDiagnostics diagnostics =
        XBase::VI::GetWeaponDiagnostics();
    XBase::Json::Value result;
    result.Set("hash", static_cast<double>(weapon.hash));
    result.Set("quantity", weapon.quantity);
    result.Set("actualQuantity", weapon.actualQuantity);
    result.Set("dispatched", weapon.dispatched);
    result.Set("verified", weapon.verified);
    result.Set("infiniteAmmo", weapon.infiniteAmmo);
    result.Set("updatedAtMs", static_cast<double>(weapon.updatedAtMs));
    XBase::Json::Value handlers;
    handlers.Set("giveItem", diagnostics.giveItem);
    handlers.Set("giveWeapon", diagnostics.giveWeapon);
    handlers.Set("setCount", diagnostics.setCount);
    handlers.Set("inventory", diagnostics.inventory);
    handlers.Set("infiniteAmmo", diagnostics.infiniteAmmo);
    handlers.Set("refillAmmo", diagnostics.currentWeaponAmmoRefill);
    result.Set("handlers", handlers);
    return result;
}

XBase::Json::Value CashJson() {
    const XBase::VI::CashSnapshot cash = XBase::VI::GetCashSnapshot();
    XBase::Json::Value result;
    result.Set("amount", static_cast<double>(cash.amount));
    result.Set("valid", cash.valid);
    result.Set("available", cash.available);
    result.Set("updatedAtMs", static_cast<double>(cash.updatedAtMs));
    return result;
}

XBase::Json::Value VehicleJson() {
    const XBase::VI::VehicleSnapshot vehicle = XBase::VI::GetVehicleSnapshot();
    XBase::Json::Value result;
    result.Set("valid", vehicle.valid);
    result.Set("vehicle", FormatEntity(vehicle.vehicle));
    result.Set("position", VectorJson(vehicle.position));
    result.Set("rotation", VectorJson(vehicle.rotation));
    result.Set("upsideDown", vehicle.upsideDown);
    result.Set("god", XBase::VI::VehicleInvincible());
    result.Set("updatedAtMs", static_cast<double>(vehicle.updatedAtMs));
    return result;
}

XBase::Json::Value WorldJson() {
    const XBase::VI::WorldSnapshot world = XBase::VI::GetWorldSnapshot();
    XBase::Json::Value result;
    result.Set("valid", world.valid);
    result.Set("hour", world.hour);
    result.Set("minute", world.minute);
    result.Set("second", world.second);
    result.Set("clockPaused", world.clockPaused);
    result.Set("timeScale", static_cast<double>(world.timeScale));
    result.Set("weather", static_cast<double>(world.weather));
    result.Set("weatherNext", static_cast<double>(world.weatherNext));
    result.Set("weatherBlend", static_cast<double>(world.weatherBlend));
    result.Set("weatherFrozen", world.weatherFrozen);
    result.Set("weatherValid", world.weatherValid);
    result.Set("updatedAtMs", static_cast<double>(world.updatedAtMs));
    return result;
}

XBase::Json::Value ProtectionJson() {
    const XBase::VI::ProtectionState state = XBase::VI::GetProtectionState();
    XBase::Json::Value result;
    result.Set("noRagdollAvailable", state.noRagdollAvailable);
    result.Set("invisibleAvailable", state.invisibleAvailable);
    result.Set("longBreathAvailable", state.longBreathAvailable);
    result.Set("bulletproofTyresAvailable", state.bulletproofTyresAvailable);
    result.Set("noclipAvailable", state.noclipAvailable);
    result.Set("noRagdoll", state.noRagdoll);
    result.Set("invisible", state.invisible);
    result.Set("longBreath", state.longBreath);
    result.Set("bulletproofTyres", state.bulletproofTyres);
    result.Set("noclip", state.noclip);
    result.Set("noclipSpeed", static_cast<double>(state.noclipSpeed));
    return result;
}

XBase::Json::Value TeleportJson() {
    const XBase::VI::TeleportStatus status = XBase::VI::GetTeleportStatus();
    XBase::Json::Value result;
    result.Set("busy", status.busy);
    result.Set("placed", status.placed);
    result.Set("state", std::string(status.state ? status.state : "idle"));
    result.Set("target", VectorJson(status.target));
    result.Set("startedAtMs", static_cast<double>(status.startedAtMs));
    return result;
}

XBase::Json::Value LocationsJson() {
    XBase::Json::Value items;
    const int count = XBase::VI::GetSavedLocationCount();
    for (int index = 0; index < count; ++index) {
        const XBase::VI::SavedLocation* location =
            XBase::VI::GetSavedLocation(index);
        if (!location) continue;
        XBase::Json::Value item;
        item.Set("index", index);
        item.Set("name", std::string(location->name ? location->name : ""));
        item.Set("x", static_cast<double>(location->position.x));
        item.Set("y", static_cast<double>(location->position.y));
        item.Set("z", static_cast<double>(location->position.z));
        item.Set("heading", static_cast<double>(location->heading));
        items.Push(item);
    }
    XBase::Json::Value result;
    result.Set("items", items);
    return result;
}

XBase::Json::Value ProgressJson() {
    const XBase::VI::ProgressState state = XBase::VI::GetProgressState();
    XBase::Json::Value criminal;
    criminal.Push(state.criminalPending[0]);
    criminal.Push(state.criminalPending[1]);
    XBase::Json::Value result;
    result.Set("attributesAvailable", state.attributesAvailable);
    result.Set("relationshipAvailable", state.relationshipAvailable);
    result.Set("criminalAvailable", state.criminalAvailable);
    result.Set("cashTransactionAvailable", state.cashTransactionAvailable);
    result.Set("cashTransactionActive", state.cashTransactionActive);
    result.Set("relationshipPending", state.relationshipPending);
    result.Set("criminalPending", criminal);
    result.Set("state", std::string(state.state ? state.state : "idle"));
    result.Set("maxWanted", XBase::VI::GetMaxWantedLevel());
    return result;
}

XBase::Json::Value SnapshotJson() {
    XBase::Json::Value result;
    result.Set("runtime", RuntimeJson());
    result.Set("player", PlayerJson());
    result.Set("weapon", WeaponJson());
    result.Set("vehicle", VehicleJson());
    result.Set("world", WorldJson());
    result.Set("cash", CashJson());
    result.Set("protections", ProtectionJson());
    result.Set("teleport", TeleportJson());
    result.Set("progress", ProgressJson());
    return result;
}

struct WeaponEntry {
    const char* zh;
    const char* en;
    std::uint32_t hash;
};

constexpr WeaponEntry kWeapons[] = {
    {"手枪 · 杜克 1922", "Pistol · Duke 1922", 0x63701876},
    {"手枪 · 克洛泽 K17", "Pistol · Klose K17", 0x5875B5DC},
    {"手枪 · 费尔维尤 卡林加 .50", "Pistol · Fairview Kalinga .50", 0x29EB8AE0},
    {"冲锋枪 · 沃瑟姆 W-10", "SMG · Wortham W-10", 0x241C85A2},
    {"冲锋枪 · 施拉姆 DW-9", "SMG · Schlamm DW-9", 0x42A2194A},
    {"冲锋枪 · AdB PD-90", "SMG · AdB PD-90", 0x78F78BAD},
    {"霰弹枪 · 莫兰 850", "Shotgun · Moreland 850", 0xF238661C},
    {"霰弹枪 · 吉拉尔迪 超级400", "Shotgun · Girardi Super400", 0xA4C51AAE},
    {"步枪 · 科兹洛夫 KZ-59", "Rifle · Kozlov KZ-59", 0x5DD5E66D},
    {"步枪 · 杜克 556", "Rifle · Duke 556", 0x298D4E30},
    {"步枪 · AdB FRA", "Rifle · AdB FRA", 0xD20C3144},
    {"狙击枪 · 费尔维尤 FF-SR", "Sniper · Fairview FF-SR", 0x2F824957},
    {"狙击枪 · 费尔维尤 FF-50", "Sniper · Fairview FF-50", 0xF6F083A9},
    {"机枪 · AdB M350", "LMG · AdB M350", 0xD1882243},
    {"火箭筒 · 豪纳斯 H-AT", "RPG · Hauners H-AT", 0x1FEF3CBD},
    {"榴弹发射器 · 希林格 轰炸者", "GL · Hillinger Boomer", 0x9A605B86},
    {"手雷发射器 · 迪弗科技 GLR40", "GL · Deever Tech GLR40", 0x7115D13A},
    {"近战 · 棒球棍", "Melee · Baseball Bat", 0x29E48687},
    {"近战 · 砍刀", "Melee · Machete", 0xED6E6008},
    {"近战 · 猎刀", "Melee · Hunting Knife", 0x6B992EEE},
};

struct PresetEntry {
    const char* zh;
    const char* en;
    std::int32_t hash;
};

constexpr PresetEntry kVehiclePresets[] = {
    {"塞莱丽卡 Caddy", "Cellerica Caddy", 0x002EB6CD},
    {"黄金轮 FCR 1000", "Booty FCR 1000", 0x018CB956},
    {"裸背 Cypher", "Bareback Cypher", 0x01CBDEF4},
    {"火箭 Slamvan", "Rocket Slamvan", 0x0302BD72},
    {"樱桃炸弹 Boxville", "Cherry Popper Boxville", 0x03149F19},
    {"派对女孩 Penumbra", "Party Girl Penumbra", 0x03DDEEF4},
    {"粉色日落 Baller", "Pink Sunset Baller", 0x0420945D},
    {"日落 Sanchez", "Sunset Sanchez", 0x04364DF2},
    {"独立日 Boomazoom", "Independence Boomazoom", 0x044A4C13},
    {"爱虫 Outlaw", "Love Buggy Outlaw", 0x03FE242C},
};

XBase::Json::Value WeaponCatalogJson() {
    XBase::Json::Value items;
    for (const WeaponEntry& entry : kWeapons) {
        const std::uint32_t itemHash =
            XBase::VI::WeaponItemHash(entry.hash);
        XBase::Json::Value item;
        item.Set("name", std::string(entry.zh));
        item.Set("nameEn", std::string(entry.en));
        item.Set("hash", static_cast<double>(entry.hash));
        item.Set("itemHash", static_cast<double>(itemHash));
        item.Set("itemSupported", itemHash != 0);
        char hex[16]{};
        std::snprintf(hex, sizeof(hex), "0x%08X", entry.hash);
        item.Set("hashHex", std::string(hex));
        char itemHex[16]{};
        if (itemHash) {
            std::snprintf(itemHex, sizeof(itemHex), "0x%08X", itemHash);
            item.Set("itemHashHex", std::string(itemHex));
        }
        items.Push(item);
    }
    return items;
}

XBase::Json::Value VehiclePresetJson() {
    XBase::Json::Value items;
    for (const PresetEntry& entry : kVehiclePresets) {
        XBase::Json::Value item;
        item.Set("name", std::string(entry.zh));
        item.Set("nameEn", std::string(entry.en));
        item.Set("hash", static_cast<int>(entry.hash));
        char hex[16]{};
        std::snprintf(hex, sizeof(hex), "0x%08X",
            static_cast<unsigned int>(entry.hash));
        item.Set("hashHex", std::string(hex));
        items.Push(item);
    }
    return items;
}

std::string FormatModel(std::uint64_t model) {
    char buffer[24]{};
    std::snprintf(buffer, sizeof(buffer), "0x%016llX",
        static_cast<unsigned long long>(model));
    return buffer;
}

bool ParseModel(const XBase::Json::Value& value, std::uint64_t& model) {
    if (value.IsString()) {
        const std::string text = value.AsString();
        if (text.empty()) return false;
        char* end = nullptr;
        const unsigned long long parsed =
            std::strtoull(text.c_str(), &end, 0);
        if (!end || *end != '\0') return false;
        model = static_cast<std::uint64_t>(parsed);
        return true;
    }
    const double number = value.AsNumber(-1.0);
    if (number < 0.0 || number > 9007199254740991.0) return false;
    model = static_cast<std::uint64_t>(number);
    return true;
}

std::uint32_t Joaat(const char* name) {
    std::uint32_t hash = 0;
    for (; *name; ++name) {
        hash += static_cast<unsigned char>(*name);
        hash += hash << 10;
        hash ^= hash >> 6;
    }
    hash += hash << 3;
    hash ^= hash >> 11;
    hash += hash << 15;
    return hash;
}

const char* WeatherName(std::uint32_t hash) {
    if (hash == Joaat("sunny") || hash == Joaat("clear") ||
        hash == Joaat("extrasunny")) return "晴天";
    if (hash == Joaat("clouds") || hash == Joaat("cloudy")) return "多云";
    if (hash == Joaat("overcast")) return "阴天";
    if (hash == Joaat("rain") || hash == Joaat("drizzle")) return "雨天";
    if (hash == Joaat("thunder") || hash == Joaat("thunderstorm")) return "雷暴";
    if (hash == Joaat("fog") || hash == Joaat("foggy") ||
        hash == Joaat("misty")) return "雾天";
    if (hash == Joaat("snow") || hash == Joaat("snowlight") ||
        hash == Joaat("blizzard") || hash == Joaat("xmas")) return "雪天";
    if (hash == Joaat("hurricane")) return "飓风";
    return "其他天气";
}

const char* WeatherNameEn(std::uint32_t hash) {
    if (hash == Joaat("sunny") || hash == Joaat("clear") ||
        hash == Joaat("extrasunny")) return "Clear";
    if (hash == Joaat("clouds") || hash == Joaat("cloudy")) return "Cloudy";
    if (hash == Joaat("overcast")) return "Overcast";
    if (hash == Joaat("rain") || hash == Joaat("drizzle")) return "Rain";
    if (hash == Joaat("thunder") || hash == Joaat("thunderstorm")) return "Thunder";
    if (hash == Joaat("fog") || hash == Joaat("foggy") ||
        hash == Joaat("misty")) return "Fog";
    if (hash == Joaat("snow") || hash == Joaat("snowlight") ||
        hash == Joaat("blizzard") || hash == Joaat("xmas")) return "Snow";
    if (hash == Joaat("hurricane")) return "Hurricane";
    return "Other";
}

XBase::Json::Value VehicleCatalogJson() {
    XBase::Json::Value items;
    const int count = XBase::VI::GetVehicleCatalogCount();
    for (int index = 0; index < count; ++index) {
        const XBase::VI::VehicleCatalogEntry* entry =
            XBase::VI::GetVehicleCatalogEntry(index);
        if (!entry) continue;
        XBase::Json::Value item;
        item.Set("model", FormatModel(entry->model));
        item.Set("name", std::string(entry->displayName));
        item.Set("nameEn", std::string(entry->displayName));
        item.Set("internalName", std::string(entry->internalName));
        item.Set("category", entry->category);
        item.Set("categoryName", std::string(
            XBase::VI::GetVehicleCategoryName(entry->category)));
        item.Set("categoryNameEn", std::string(
            XBase::VI::GetVehicleCategoryNameEn(entry->category)));
        items.Push(item);
    }
    XBase::Json::Value result;
    result.Set("items", items);
    result.Set("spawnAvailable", XBase::VI::VehicleSpawnAvailable());
    return result;
}

XBase::Json::Value VehicleSpawnJson() {
    const XBase::VI::VehicleSpawnStatus status =
        XBase::VI::GetVehicleSpawnStatus();
    XBase::Json::Value result;
    result.Set("busy", status.busy);
    result.Set("submitted", status.submitted);
    result.Set("detected", status.detected);
    result.Set("model", FormatModel(status.model));
    result.Set("vehicle", FormatEntity(status.vehicle));
    result.Set("state", std::string(status.state ? status.state : "idle"));
    result.Set("startedAtMs", static_cast<double>(status.startedAtMs));
    return result;
}

XBase::Json::Value StaminaModifiersJson() {
    const XBase::VI::StaminaModifiersSnapshot modifiers =
        XBase::VI::GetStaminaModifiers();
    XBase::Json::Value result;
    result.Set("available", modifiers.available);
    result.Set("active", modifiers.active);
    result.Set("depletion", static_cast<double>(modifiers.depletion));
    result.Set("recharge", static_cast<double>(modifiers.recharge));
    result.Set("originalDepletion",
        static_cast<double>(modifiers.originalDepletion));
    result.Set("originalRecharge",
        static_cast<double>(modifiers.originalRecharge));
    return result;
}

XBase::Json::Value WeatherJson() {
    const XBase::VI::WorldSnapshot world = XBase::VI::GetWorldSnapshot();
    XBase::Json::Value items;
    std::uint32_t hashes[512]{};
    const int count = XBase::VI::GetWeatherTypes(hashes, 512);
    for (int index = 0; index < count; ++index) {
        XBase::Json::Value item;
        item.Set("hash", static_cast<double>(hashes[index]));
        item.Set("name", std::string(WeatherName(hashes[index])));
        item.Set("nameEn", std::string(WeatherNameEn(hashes[index])));
        items.Push(item);
    }
    XBase::Json::Value result;
    result.Set("available", XBase::VI::WeatherAvailable());
    result.Set("current", static_cast<double>(world.weather));
    result.Set("currentName", std::string(WeatherName(world.weather)));
    result.Set("currentNameEn", std::string(WeatherNameEn(world.weather)));
    result.Set("frozen", world.weatherFrozen);
    result.Set("types", items);
    return result;
}

void Reply(const XBase::Json::Value& id, const XBase::Json::Value& result) {
    XBase::Json::Value response;
    response.Set("id", id);
    response.Set("ok", true);
    response.Set("result", result);
    if (!XBase::VIWebView::PostJson(response.Serialize(false))) {
        XBase::Log::Warn("VIWebBridge: 应答回传失败");
    }
}

void Fail(const XBase::Json::Value& id, const std::string& error) {
    XBase::Json::Value response;
    response.Set("id", id);
    response.Set("ok", false);
    response.Set("error", error);
    XBase::VIWebView::PostJson(response.Serialize(false));
}

void FailLastError(const XBase::Json::Value& id, const char* fallback) {
    const char* error = XBase::VI::LastError();
    Fail(id, error && error[0] ? error : fallback);
}

bool Action(const XBase::Json::Value& id, bool result, const char* fallback) {
    if (!result) {
        FailLastError(id, fallback);
        return false;
    }
    Reply(id, XBase::Json::Value(true));
    return true;
}

std::uint32_t HashParam(const XBase::Json::Value& params, const char* key) {
    return static_cast<std::uint32_t>(params[key].AsNumber(0.0));
}

int ClampInt(int value, int minimum, int maximum) {
    return std::clamp(value, minimum, maximum);
}

bool ParseProtection(const std::string& name, XBase::VI::Protection& feature) {
    if (name == "noRagdoll") {
        feature = XBase::VI::Protection::NoRagdoll;
        return true;
    }
    if (name == "invisible") {
        feature = XBase::VI::Protection::Invisible;
        return true;
    }
    if (name == "longBreath") {
        feature = XBase::VI::Protection::LongBreath;
        return true;
    }
    if (name == "bulletproofTyres") {
        feature = XBase::VI::Protection::BulletproofTyres;
        return true;
    }
    if (name == "noclip") {
        feature = XBase::VI::Protection::Noclip;
        return true;
    }
    return false;
}

XBase::Json::Value CapabilitiesJson() {
    struct Entry {
        const char* method;
        const char* state;
    };
    static const Entry entries[] = {
        {"menu.info", "supported"},
        {"menu.panelRect", "supported"},
        {"menu.setPanelSize", "supported"},
        {"menu.setPanelPos", "supported"},
        {"menu.setPage", "supported"},
        {"menu.hide", "supported"},
        {"menu.close", "supported"},
        {"settings.windowModeGet", "supported"},
        {"settings.windowMode", "supported"},
        {"settings.appearance", "supported"},
        {"settings.setLanguage", "supported"},
        {"settings.state", "supported"},
        {"settings.save", "supported"},
        {"settings.setHotkey", "supported"},
        {"settings.setStackTrace", "supported"},
        {"log.recent", "supported"},
        {"log.copy", "supported"},
        {"update.status", "supported"},
        {"update.check", "supported"},
        {"update.open", "supported"},
        {"update.skip", "supported"},
        {"update.later", "supported"},
        {"vi.snapshot", "supported"},
        {"vi.runtime.snapshot", "supported"},
        {"vi.runtime.reinitialize", "supported"},
        {"vi.player.snapshot", "supported"},
        {"vi.player.godMode", "supported"},
        {"vi.player.setHealth", "supported"},
        {"vi.player.refillHealth", "supported"},
        {"vi.player.stamina", "supported"},
        {"vi.player.staminaModifiers", "supported"},
        {"vi.player.wanted", "supported"},
        {"vi.player.clearWanted", "supported"},
        {"vi.player.freezeWanted", "supported"},
        {"vi.player.teleportWaypoint", "supported"},
        {"vi.player.teleportCoords", "supported"},
        {"vi.player.copyPosition", "supported"},
        {"vi.player.cash", "supported"},
        {"vi.player.setCash", "supported"},
        {"vi.player.addCash", "supported"},
        {"vi.player.protections", "partial"},
        {"vi.player.refillArmour", "partial"},
        {"vi.player.maxWanted", "supported"},
        {"vi.player.addCashTransaction", "partial"},
        {"vi.player.teleportStatus", "supported"},
        {"vi.player.cancelTeleport", "supported"},
        {"vi.weapon.catalog", "supported"},
        {"vi.weapon.give", "supported"},
        {"vi.weapon.infiniteAmmo", "supported"},
        {"vi.weapon.ammo", "supported"},
        {"vi.weapon.refillAmmo", "supported"},
        {"vi.weapon.snapshot", "supported"},
        {"vi.vehicle.snapshot", "supported"},
        {"vi.vehicle.godMode", "supported"},
        {"vi.vehicle.repair", "supported"},
        {"vi.vehicle.engine", "supported"},
        {"vi.vehicle.flip", "supported"},
        {"vi.vehicle.presets", "supported"},
        {"vi.vehicle.preset", "supported"},
        {"vi.vehicle.recipe", "supported"},
        {"vi.vehicle.extra", "supported"},
        {"vi.vehicle.dirt", "supported"},
        {"vi.vehicle.teleportWaypoint", "supported"},
        {"vi.vehicle.refillFuel", "partial"},
        {"vi.vehicle.nitro", "partial"},
        {"vi.vehicle.catalog", "supported"},
        {"vi.vehicle.spawn", "supported"},
        {"vi.vehicle.spawnStatus", "supported"},
        {"vi.vehicle.cancelSpawn", "supported"},
        {"vi.world.snapshot", "supported"},
        {"vi.world.setTime", "supported"},
        {"vi.world.addHour", "supported"},
        {"vi.world.pauseClock", "supported"},
        {"vi.world.timeScale", "supported"},
        {"vi.world.weather", "supported"},
        {"vi.map.locations", "supported"},
        {"vi.map.save", "supported"},
        {"vi.map.delete", "supported"},
        {"vi.map.teleport", "supported"},
        {"vi.map.reload", "supported"},
        {"vi.progress.snapshot", "supported"},
        {"vi.progress.attributes", "partial"},
        {"vi.progress.relationship", "partial"},
        {"vi.progress.criminal", "partial"},
    };

    XBase::Json::Value methods;
    for (const Entry& entry : entries) {
        methods.Set(entry.method, std::string(entry.state));
    }

    XBase::Json::Value result;
    result.Set("protocol", kProtocolVersion);
    result.Set("game", std::string("vi"));
    result.Set("gameName", std::string("GTA VI"));
    result.Set("methods", methods);
    return result;
}

bool HandleViMethod(
    const std::string& method,
    const XBase::Json::Value& id,
    const XBase::Json::Value& params) {
    if (method == "vi.snapshot") {
        Reply(id, SnapshotJson());
        return true;
    }
    if (method == "vi.runtime.snapshot") {
        Reply(id, RuntimeJson());
        return true;
    }

    if (method == "vi.player.snapshot") {
        Reply(id, PlayerJson());
        return true;
    }
    if (method == "vi.player.cash") {
        Reply(id, CashJson());
        return true;
    }
    if (method == "vi.player.setCash") {
        const double amount = params["amount"].AsNumber(-1.0);
        if (!(amount >= 0.0) || amount > 1000000000000.0) {
            Fail(id, "现金数量超出允许范围");
            return true;
        }
        if (!XBase::VI::SetCash(static_cast<std::int64_t>(amount))) {
            FailLastError(id, "设置现金失败");
            return true;
        }
        XBase::Json::Value result = CashJson();
        result.Set("queued", false);
        Reply(id, result);
        return true;
    }
    if (method == "vi.player.addCash") {
        const double delta = params["delta"].AsNumber(0.0);
        if (delta == 0.0 || delta < -1000000000000.0 ||
            delta > 1000000000000.0) {
            Fail(id, "现金增量超出允许范围");
            return true;
        }
        bool queued = false;
        if (!XBase::VI::AddCash(static_cast<std::int64_t>(delta), &queued)) {
            FailLastError(id, "增加现金失败");
            return true;
        }
        XBase::Json::Value result = CashJson();
        result.Set("queued", queued);
        Reply(id, result);
        return true;
    }
    if (method == "vi.player.addCashTransaction") {
        const double amount = params["amount"].AsNumber(0.0);
        if (amount < 1.0 || amount > 10000000.0) {
            Fail(id, "交易式加现金范围是 1 到 10000000");
            return true;
        }
        if (!XBase::VI::AddCashByTransaction(
                static_cast<std::int64_t>(amount))) {
            FailLastError(id, "交易式加现金失败");
            return true;
        }
        XBase::Json::Value result = CashJson();
        result.Set("queued", true);
        Reply(id, result);
        return true;
    }
    if (method == "vi.player.protections") {
        if (!params["speed"].IsNull()) {
            Action(id, XBase::VI::SetNoclipSpeed(
                static_cast<float>(params["speed"].AsNumber(10.0))),
                "设置穿墙速度失败");
            return true;
        }
        const std::string featureName = params["feature"].AsString();
        if (featureName.empty()) {
            Reply(id, ProtectionJson());
            return true;
        }
        XBase::VI::Protection feature{};
        if (!ParseProtection(featureName, feature)) {
            Fail(id, "未知的防护类型");
            return true;
        }
        Action(id, XBase::VI::SetProtection(feature, params["enabled"].AsBool()),
            "设置防护失败");
        return true;
    }
    if (method == "vi.player.refillArmour") {
        Action(id, XBase::VI::RefillPlayerArmour(), "补满护甲失败");
        return true;
    }
    if (method == "vi.player.maxWanted") {
        if (params["level"].IsNull()) {
            Reply(id, XBase::Json::Value(XBase::VI::GetMaxWantedLevel()));
            return true;
        }
        const int level = ClampInt(params["level"].AsInt(6), 0, 6);
        Action(id, XBase::VI::SetMaxWantedLevel(level), "设置通缉等级上限失败");
        return true;
    }
    if (method == "vi.player.teleportStatus") {
        Reply(id, TeleportJson());
        return true;
    }
    if (method == "vi.player.cancelTeleport") {
        XBase::VI::CancelTeleport();
        Reply(id, XBase::Json::Value(true));
        return true;
    }
    if (method == "vi.player.godMode") {
        if (params["enabled"].IsNull()) {
            Reply(id, XBase::Json::Value(XBase::VI::PlayerInvincible()));
            return true;
        }
        const bool enabled = params["enabled"].AsBool();
        Action(id, XBase::VI::SetPlayerInvincible(enabled), "设置玩家无敌失败");
        return true;
    }
    if (method == "vi.player.setHealth") {
        const float health = static_cast<float>(
            params["value"].AsNumber(params["health"].AsNumber(200.0)));
        Action(id, XBase::VI::SetPlayerHealth(health), "设置玩家生命值失败");
        return true;
    }
    if (method == "vi.player.refillHealth") {
        Action(id, XBase::VI::RefillPlayerHealth(), "回复玩家生命值失败");
        return true;
    }
    if (method == "vi.player.stamina") {
        Action(id, XBase::VI::RefillPlayerStamina(), "回复体力失败");
        return true;
    }
    if (method == "vi.player.staminaModifiers") {
        if (params["reset"].AsBool(false)) {
            Action(id, XBase::VI::ResetStaminaModifiers(), "恢复体力倍率失败");
            return true;
        }
        if (params["depletion"].IsNull() && params["recharge"].IsNull()) {
            Reply(id, StaminaModifiersJson());
            return true;
        }
        const float depletion = static_cast<float>(
            params["depletion"].AsNumber(1.0));
        const float recharge = static_cast<float>(
            params["recharge"].AsNumber(1.0));
        Action(id, XBase::VI::SetStaminaModifiers(depletion, recharge),
            "设置体力倍率失败");
        return true;
    }
    if (method == "vi.player.wanted") {
        const int level = ClampInt(params["level"].AsInt(0), 0, 6);
        Action(id, XBase::VI::SetWantedLevel(level), "设置通缉等级失败");
        return true;
    }
    if (method == "vi.player.clearWanted") {
        Action(id, XBase::VI::ClearWantedLevel(), "清除通缉失败");
        return true;
    }
    if (method == "vi.player.freezeWanted") {
        if (params["enabled"].IsNull()) {
            Reply(id, XBase::Json::Value(XBase::VI::WantedLevelFrozen()));
            return true;
        }
        const bool enabled = params["enabled"].AsBool();
        const int level = ClampInt(params["level"].AsInt(0), 0, 6);
        Action(id, XBase::VI::FreezeWantedLevel(enabled, level), "设置通缉冻结失败");
        return true;
    }
    if (method == "vi.player.teleportWaypoint") {
        const bool withVehicle = params["includeVehicle"].AsBool(true);
        Action(id, XBase::VI::TeleportToWaypoint(withVehicle), "传送到标记点失败");
        return true;
    }
    if (method == "vi.player.teleportCoords") {
        const float x = static_cast<float>(params["x"].AsNumber(0.0));
        const float y = static_cast<float>(params["y"].AsNumber(0.0));
        const float z = static_cast<float>(params["z"].AsNumber(0.0));
        const bool withVehicle = params["includeVehicle"].AsBool(true);
        Action(id, XBase::VI::TeleportTo(x, y, z, withVehicle), "传送失败");
        return true;
    }
    if (method == "vi.player.copyPosition") {
        const XBase::VI::PlayerSnapshot player = XBase::VI::GetPlayerSnapshot();
        if (!player.valid) {
            Fail(id, "玩家坐标尚不可用");
            return true;
        }
        char text[128]{};
        std::snprintf(text, sizeof(text), "%.2f, %.2f, %.2f",
            player.position.x, player.position.y, player.position.z);
        Reply(id, XBase::Json::Value(XBase::Platform::SetClipboardText(text)));
        return true;
    }

    if (method == "vi.weapon.catalog") {
        Reply(id, WeaponCatalogJson());
        return true;
    }
    if (method == "vi.weapon.snapshot") {
        Reply(id, WeaponJson());
        return true;
    }
    if (method == "vi.weapon.give") {
        const std::uint32_t hash = HashParam(params, "hash");
        const int quantity = ClampInt(params["quantity"].AsInt(1), 1, 1000);
        Action(id, XBase::VI::GiveWeapon(hash, quantity),
            "给予武器失败：游戏库存拒绝该武器");
        return true;
    }
    if (method == "vi.weapon.infiniteAmmo") {
        if (params["enabled"].IsNull()) {
            Reply(id, XBase::Json::Value(XBase::VI::PlayerInfiniteAmmo()));
            return true;
        }
        const bool enabled = params["enabled"].AsBool();
        const std::uint32_t hash = HashParam(params, "hash");
        Action(id, XBase::VI::SetPlayerInfiniteAmmo(enabled, hash),
            "设置无限弹药失败，当前版本可能不支持");
        return true;
    }
    if (method == "vi.weapon.ammo") {
        const std::uint32_t hash = HashParam(params, "hash");
        const int count = ClampInt(params["count"].AsInt(500), 0, 100000);
        Action(id, XBase::VI::SetWeaponAmmo(hash, count), "设置弹药失败");
        return true;
    }
    if (method == "vi.weapon.refillAmmo") {
        Action(id, XBase::VI::RefillCurrentWeaponAmmo(), "当前武器补弹失败");
        return true;
    }

    if (method == "vi.vehicle.snapshot") {
        Reply(id, VehicleJson());
        return true;
    }
    if (method == "vi.vehicle.godMode") {
        if (params["enabled"].IsNull()) {
            Reply(id, XBase::Json::Value(XBase::VI::VehicleInvincible()));
            return true;
        }
        const bool enabled = params["enabled"].AsBool();
        Action(id, XBase::VI::SetVehicleInvincible(enabled), "设置载具无敌失败");
        return true;
    }
    if (method == "vi.vehicle.repair") {
        Action(id, XBase::VI::RepairVehicle(), "修复载具失败");
        return true;
    }
    if (method == "vi.vehicle.engine") {
        Action(id, XBase::VI::SetVehicleEngine(params["on"].AsBool(true)), "设置引擎状态失败");
        return true;
    }
    if (method == "vi.vehicle.flip") {
        Action(id, XBase::VI::FlipVehicleUpright(), "扶正载具失败");
        return true;
    }
    if (method == "vi.vehicle.refillFuel") {
        Action(id, XBase::VI::RefillVehicleFuel(), "补满燃油失败");
        return true;
    }
    if (method == "vi.vehicle.nitro") {
        if (params["enabled"].IsNull()) {
            Reply(id, XBase::Json::Value(XBase::VI::VehicleNitroEnabled()));
            return true;
        }
        Action(id, XBase::VI::SetVehicleNitro(params["enabled"].AsBool()),
            "设置氮气套件失败");
        return true;
    }
    if (method == "vi.vehicle.presets") {
        Reply(id, VehiclePresetJson());
        return true;
    }
    if (method == "vi.vehicle.preset") {
        Action(id, XBase::VI::SetVehiclePreset(params["hash"].AsInt(0)), "应用载具预设失败");
        return true;
    }
    if (method == "vi.vehicle.recipe") {
        const std::int32_t hash = params["hash"].AsInt(0);
        const bool remove = params["remove"].AsBool(false);
        Action(id, remove ? XBase::VI::RemoveVehicleRecipe(hash)
                          : XBase::VI::AddVehicleRecipe(hash),
            remove ? "移除载具配方失败" : "添加载具配方失败");
        return true;
    }
    if (method == "vi.vehicle.extra") {
        const int extra = ClampInt(params["id"].AsInt(0), 0, 31);
        Action(id, XBase::VI::SetVehicleExtra(extra, params["enabled"].AsBool(true)),
            "设置载具附加件失败");
        return true;
    }
    if (method == "vi.vehicle.dirt") {
        const float level = std::clamp(
            static_cast<float>(params["level"].AsNumber(0.0)), 0.0f, 1.0f);
        Action(id, XBase::VI::SetVehicleDirtLevel(level), "设置载具脏污失败");
        return true;
    }
    if (method == "vi.vehicle.teleportWaypoint") {
        Action(id, XBase::VI::TeleportVehicleToWaypoint(), "载具传送到标记点失败");
        return true;
    }
    if (method == "vi.vehicle.catalog") {
        Reply(id, VehicleCatalogJson());
        return true;
    }
    if (method == "vi.vehicle.spawnStatus") {
        Reply(id, VehicleSpawnJson());
        return true;
    }
    if (method == "vi.vehicle.spawn") {
        std::uint64_t model = 0;
        if (!params["model"].IsNull() && !ParseModel(params["model"], model)) {
            Fail(id, "载具模型无效");
            return true;
        }
        const float distance = std::clamp(
            static_cast<float>(params["distance"].AsNumber(12.0)), 5.0f, 30.0f);
        Action(id, XBase::VI::SpawnVehicle(model, distance), "生成载具失败");
        return true;
    }
    if (method == "vi.vehicle.cancelSpawn") {
        XBase::VI::CancelVehicleSpawn();
        Reply(id, XBase::Json::Value(true));
        return true;
    }

    if (method == "vi.world.snapshot") {
        Reply(id, WorldJson());
        return true;
    }
    if (method == "vi.world.setTime") {
        const int hour = ClampInt(params["hour"].AsInt(12), 0, 23);
        const int minute = ClampInt(params["minute"].AsInt(0), 0, 59);
        const int second = ClampInt(params["second"].AsInt(0), 0, 59);
        Action(id, XBase::VI::SetClockTime(hour, minute, second), "设置时间失败");
        return true;
    }
    if (method == "vi.world.addHour") {
        Action(id, XBase::VI::AddClockTime(1, 0, 0), "推进时间失败");
        return true;
    }
    if (method == "vi.world.pauseClock") {
        Action(id, XBase::VI::PauseClock(params["paused"].AsBool(true)), "暂停时钟失败");
        return true;
    }
    if (method == "vi.world.timeScale") {
        if (params["restore"].AsBool(false)) {
            Action(id, XBase::VI::RestoreTimeScale(), "恢复时间倍率失败");
            return true;
        }
        if (params["scale"].IsNull()) {
            Reply(id, XBase::Json::Value(
                static_cast<double>(XBase::VI::GetTimeScale())));
            return true;
        }
        const float scale = static_cast<float>(params["scale"].AsNumber(1.0));
        Action(id, XBase::VI::SetTimeScale(scale), "设置时间倍率失败");
        return true;
    }
    if (method == "vi.world.weather") {
        if (params["restore"].AsBool(false)) {
            Action(id, XBase::VI::RestoreWeather(), "恢复天气失败");
            return true;
        }
        if (params["hash"].IsNull()) {
            Reply(id, WeatherJson());
            return true;
        }
        const std::uint32_t hash = HashParam(params, "hash");
        Action(id, XBase::VI::SetWeather(hash), "设置天气失败");
        return true;
    }

    if (method == "vi.map.locations") {
        XBase::VI::ReloadSavedLocations();
        Reply(id, LocationsJson());
        return true;
    }
    if (method == "vi.map.save") {
        const std::string name = params["name"].AsString();
        if (name.empty()) {
            Fail(id, "地点名称不能为空");
            return true;
        }
        Action(id, XBase::VI::SaveCurrentLocation(name.c_str()),
            "保存当前位置失败");
        return true;
    }
    if (method == "vi.map.delete") {
        Action(id, XBase::VI::DeleteSavedLocation(params["index"].AsInt(-1)),
            "删除收藏地点失败");
        return true;
    }
    if (method == "vi.map.teleport") {
        Action(id, XBase::VI::TeleportToSavedLocation(
            params["index"].AsInt(-1)), "传送到收藏地点失败");
        return true;
    }
    if (method == "vi.map.reload") {
        XBase::VI::ReloadSavedLocations();
        Reply(id, XBase::Json::Value(true));
        return true;
    }

    if (method == "vi.progress.snapshot") {
        Reply(id, ProgressJson());
        return true;
    }
    if (method == "vi.progress.attributes") {
        const int character = ClampInt(params["character"].AsInt(0), 0, 1);
        const int health = ClampInt(params["health"].AsInt(50), 0, 100);
        const int stamina = ClampInt(params["stamina"].AsInt(50), 0, 100);
        const int melee = ClampInt(params["melee"].AsInt(50), 0, 100);
        const int focus = ClampInt(params["focus"].AsInt(50), 0, 100);
        Action(id, XBase::VI::SetCharacterAttributes(
            character, health, stamina, melee, focus), "写入属性等级失败");
        return true;
    }
    if (method == "vi.progress.relationship") {
        Action(id, XBase::VI::SetRelationshipPoints(
            ClampInt(params["points"].AsInt(50), 0, 100)),
            "设置伴侣关系失败");
        return true;
    }
    if (method == "vi.progress.criminal") {
        const int character = ClampInt(params["character"].AsInt(0), 0, 1);
        const int level = ClampInt(params["level"].AsInt(0), 0, 3);
        Action(id, XBase::VI::SetCriminalRecord(character, level),
            "设置犯罪档案失败");
        return true;
    }

    return false;
}

void DispatchRequest(const XBase::Json::Value& request) {
    const XBase::Json::Value& id = request["id"];
    const std::string method = request["method"].AsString();
    const XBase::Json::Value& params = request["params"];
    if (method.empty()) {
        Fail(id, "missing method");
        return;
    }

    if (method == "bridge.capabilities") {
        Reply(id, CapabilitiesJson());
        return;
    }
    if (method == "i18n.dictionary") {
        const std::string lang = params["lang"].AsString("zh");
        XBase::Json::Value entries;
        XBase::Json::Value result;
        result.Set("lang", lang);
        result.Set("entries", entries);
        Reply(id, result);
        return;
    }
    if (method == "log.recent") {
        const int count = ClampInt(params["count"].AsInt(80), 1, 500);
        const std::vector<XBase::Log::Entry> all = XBase::Log::GetEntries();
        const std::size_t start =
            all.size() > static_cast<std::size_t>(count) ? all.size() - count : 0;
        XBase::Json::Value items;
        for (std::size_t index = start; index < all.size(); ++index) {
            XBase::Json::Value item;
            item.Set("level", std::string(LevelName(all[index].level)));
            item.Set("line", all[index].text);
            item.Set("time", all[index].timestamp);
            items.Push(item);
        }
        XBase::Json::Value result;
        result.Set("total", static_cast<double>(XBase::Log::GetTotalCount()));
        result.Set("items", items);
        Reply(id, result);
        return;
    }
    if (method == "log.copy") {
        Reply(id, XBase::Json::Value(
            XBase::Platform::SetClipboardText(XBase::Log::GetText().c_str())));
        return;
    }
    if (method == "update.open") {
        const std::string url = params["url"].AsString();
        Reply(id, XBase::Json::Value(
            !url.empty() && XBase::Platform::OpenExternal(url.c_str())));
        return;
    }

    if (HandleViMethod(method, id, params)) {
        return;
    }

    const auto found = g_methods.find(method);
    if (found != g_methods.end()) {
        try {
            Reply(id, found->second(params));
        } catch (const std::exception& error) {
            Fail(id, error.what());
        } catch (...) {
            Fail(id, "native method failed");
        }
        return;
    }

    Fail(id, "unknown method: " + method);
}

void HandleMessage(const std::string& json) {
    const std::uint64_t started = XBase::Platform::MonotonicMilliseconds();
    XBase::Json::Value request;
    try {
        request = XBase::Json::Value::Parse(json);
    } catch (...) {
        XBase::Log::Warn("VIWebBridge: 请求解析异常，已丢弃");
        return;
    }
    if (!request.IsObject()) {
        XBase::Log::Warn("VIWebBridge: 忽略非法请求");
        return;
    }
    // 网页侧等待超时后不会再收到应答，因此任何异常都必须转成失败应答。
    try {
        DispatchRequest(request);
    } catch (const std::exception& error) {
        XBase::Log::Error(std::string("VIWebBridge: 请求处理异常：") + error.what());
        Fail(request["id"], "native 请求处理异常");
    } catch (...) {
        XBase::Log::Error("VIWebBridge: 请求处理发生未知异常");
        Fail(request["id"], "native 请求处理异常");
    }
    const std::uint64_t elapsed =
        XBase::Platform::MonotonicMilliseconds() - started;
    if (elapsed >= kSlowRequestMs) {
        char message[192]{};
        std::snprintf(message, sizeof(message),
            "VIWebBridge: %s 处理耗时 %llu ms",
            request["method"].AsString("?").c_str(),
            static_cast<unsigned long long>(elapsed));
        XBase::Log::Warn(message);
    }
}

} // namespace

namespace XBase::VIWebBridge {

bool RegisterMethod(const std::string& method, MethodHandler handler) {
    if (method.empty() || !handler) return false;
    g_methods[method] = std::move(handler);
    return true;
}

void UnregisterMethod(const std::string& method) {
    g_methods.erase(method);
}

void Install() {
    XBase::VIWebView::SetMessageHandler(HandleMessage);
    XBase::VIWebView::InjectScript(kClientScript);
    g_installed = true;
    XBase::Log::Info("VIWebBridge: 已注册网页调用通道");
}

void Shutdown() {
    XBase::VIWebView::SetMessageHandler(nullptr);
    g_methods.clear();
    g_installed = false;
}

bool IsInstalled() {
    return g_installed;
}

bool Emit(const std::string& event, const Json::Value& payload) {
    if (!g_installed || event.empty()) return false;
    Json::Value message;
    message.Set("event", Json::Value(event));
    message.Set("payload", payload);
    return XBase::VIWebView::PostJson(message.Serialize(false));
}

} // namespace XBase::VIWebBridge
