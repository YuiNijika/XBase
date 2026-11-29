#include "PluginHost.h"

#include <XBase/Capabilities.h>
#include <XBase/Core.h>
#include <XBase/Hooks.h>
#include <XBase/Host.h>
#include <XBase/Input.h>
#include <XBase/Json.h>
#include <XBase/Panel.h>
#include <XBase/Player.h>
#include <XBase/Scene.h>
#include <XBase/Teleport.h>
#include <XBase/UI.h>
#include <XBase/Vehicle.h>
#include <XBase/World.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>

namespace XBase::Plugins {
namespace {

Json::Value Object() {
    Json::Value value;
    value.type = Json::Value::Object;
    value.data = std::unordered_map<std::string, Json::Value>();
    return value;
}

Color UnpackColor(std::uint32_t packed) {
    return Color{
        static_cast<std::uint8_t>((packed >> 16) & 0xFFu),
        static_cast<std::uint8_t>((packed >> 8) & 0xFFu),
        static_cast<std::uint8_t>(packed & 0xFFu),
        static_cast<std::uint8_t>((packed >> 24) & 0xFFu),
    };
}

bool RequireFeature(FeatureCapability capability, std::string& error) {
    if (HasCapability(capability)) return true;
    error = "Unsupported: capability is not available on this game/backend";
    return false;
}

std::string TextFromReader(
    PanelTextReadFn read,
    void* userData) {
    if (!read) return {};
    char buffer[1024]{};
    int needed = read(buffer, sizeof(buffer), userData);
    if (needed <= static_cast<int>(sizeof(buffer))) {
        return needed <= 1 ? std::string() : std::string(buffer, static_cast<std::size_t>(needed - 1));
    }
    if (needed > 1024 * 1024) return {};
    std::string value(static_cast<std::size_t>(needed), '\0');
    read(value.data(), static_cast<std::uint32_t>(value.size()), userData);
    if (!value.empty() && value.back() == '\0') value.pop_back();
    return value;
}

class RuntimeHost final : public Host {
public:
    const char* Name() const override { return "XBase-runtime"; }
    bool HostDrivesRender() const override { return false; }

    bool PanelMount(const std::string& specJson) override {
        return Panel::MountJson(specJson.c_str());
    }

    void PanelUnmount(const std::string& modId) override {
        Panel::Unmount(modId);
    }

    bool PanelBindValue(
        const std::string& controlId,
        PanelReadFn read,
        PanelWriteFn write,
        void* callbackUserData) override {
        return Panel::BindValue(
            controlId,
            [read, callbackUserData] {
                return read ? read(callbackUserData) : 0.0;
            },
            [write, callbackUserData](double value) {
                if (write) write(value, callbackUserData);
            });
    }

    bool PanelBindText(
        const std::string& controlId,
        PanelTextReadFn read,
        PanelTextWriteFn write,
        void* callbackUserData) override {
        return Panel::BindText(
            controlId,
            [read, callbackUserData] {
                return TextFromReader(read, callbackUserData);
            },
            [write, callbackUserData](const std::string& value) {
                if (write) write(value.c_str(), callbackUserData);
            });
    }

    bool PanelBindAction(
        const std::string& controlId,
        PanelActionFn run,
        void* callbackUserData) override {
        return Panel::BindAction(
            controlId,
            [run, callbackUserData] {
                if (run) run(callbackUserData);
            });
    }

    void PanelNotifyChanged(const std::string& controlId, double value) override {
        Panel::NotifyChanged(controlId, value);
    }

    void PanelNotifyTextChanged(const std::string& controlId, const std::string& value) override {
        Panel::NotifyTextChanged(controlId, value);
    }

    bool PanelAvailable() override {
        return Panel::IsAvailable();
    }

    void PanelShow(const std::string& modId) override {
        Panel::Show(modId);
    }

    void PanelHide() override {
        Panel::Hide();
    }

    std::string GameSnapshot() override {
        Json::Value root = Object();
        const bool ready = Core::IsWorldReady();
        root.Set("worldReady", Json::Value(ready));
        root.Set("menuVisible", Json::Value(Hooks::IsMenuVisible()));
        root.Set("frameDelta", Json::Value(static_cast<double>(Hooks::GetFrameDeltaSeconds())));
        if (!ready) {
            return root.Serialize(false);
        }

        const Player::PlayerSnapshot player = Player::GetSnapshot();
        Json::Value playerValue = Object();
        playerValue.Set("valid", Json::Value(player.valid));
        playerValue.Set("health", Json::Value(player.health));
        playerValue.Set("armour", Json::Value(player.armour));
        playerValue.Set("money", Json::Value(player.money));
        playerValue.Set("wantedLevel", Json::Value(player.wantedLevel));
        playerValue.Set("x", Json::Value(player.position.x));
        playerValue.Set("y", Json::Value(player.position.y));
        playerValue.Set("z", Json::Value(player.position.z));
        root.Set("player", playerValue);

        const Vehicle::VehicleSnapshot vehicle = Vehicle::GetSnapshot();
        Json::Value vehicleValue = Object();
        vehicleValue.Set("id", Json::Value(static_cast<double>(vehicle.id.value)));
        vehicleValue.Set("modelId", Json::Value(static_cast<double>(vehicle.modelId)));
        vehicleValue.Set("health", Json::Value(vehicle.health));
        vehicleValue.Set("lights", Json::Value(vehicle.lights));
        vehicleValue.Set("locked", Json::Value(vehicle.locked));
        vehicleValue.Set("visible", Json::Value(vehicle.visible));
        root.Set("vehicle", vehicleValue);

        int hour = 0;
        int minute = 0;
        World::GetTime(hour, minute);
        Json::Value world = Object();
        world.Set("hour", Json::Value(hour));
        world.Set("minute", Json::Value(minute));
        world.Set("weather", Json::Value(World::GetWeather()));
        world.Set("gravity", Json::Value(World::GetGravity()));
        root.Set("world", world);
        return root.Serialize(false);
    }

    bool GameInvoke(
        const std::string& command,
        const std::string& argsJson,
        std::string& outputJson,
        std::string& error) override {
        if (!Core::IsWorldReady()) {
            error = "NotReady: world is not ready";
            return false;
        }
        const Json::Value args = Json::Value::Parse(argsJson);

        if (command == "player.heal") {
            if (!RequireFeature(FeatureCapability::PlayerBasicState, error)) return false;
            Player::Heal();
        } else if (command == "player.giveArmour") {
            if (!RequireFeature(FeatureCapability::PlayerBasicState, error)) return false;
            Player::GiveArmour();
        } else if (command == "player.setHealth") {
            if (!RequireFeature(FeatureCapability::PlayerBasicState, error)) return false;
            Player::SetHealth(static_cast<float>(args["value"].AsNumber()));
        } else if (command == "player.setArmour") {
            if (!RequireFeature(FeatureCapability::PlayerBasicState, error)) return false;
            Player::SetArmour(static_cast<float>(args["value"].AsNumber()));
        } else if (command == "player.setMoney") {
            if (!RequireFeature(FeatureCapability::PlayerBasicState, error)) return false;
            Player::SetMoney(args["value"].AsInt());
        } else if (command == "player.setWantedLevel") {
            if (!RequireFeature(FeatureCapability::PlayerBasicState, error)) return false;
            Player::SetWantedLevel(std::clamp(args["value"].AsInt(), 0, 6));
        } else if (command == "player.clearWanted") {
            if (!RequireFeature(FeatureCapability::PlayerBasicState, error)) return false;
            Player::ClearWantedLevel();
        } else if (command == "vehicle.repair") {
            if (!RequireFeature(FeatureCapability::VehicleBasic, error)) return false;
            Vehicle::Repair();
        } else if (command == "vehicle.setEngine") {
            if (!RequireFeature(FeatureCapability::VehicleBasic, error)) return false;
            Vehicle::SetEngine(args["enabled"].AsBool(true));
        } else if (command == "vehicle.setLights") {
            if (!RequireFeature(FeatureCapability::VehicleBasic, error)) return false;
            Vehicle::SetLights(args["enabled"].AsBool(true));
        } else if (command == "vehicle.setLocked") {
            if (!RequireFeature(FeatureCapability::VehicleBasic, error)) return false;
            Vehicle::SetLocked(args["enabled"].AsBool(true));
        } else if (command == "vehicle.unflip") {
            if (!RequireFeature(FeatureCapability::VehicleBasic, error)) return false;
            Vehicle::Unflip();
        } else if (command == "vehicle.setAlwaysSkidMarks") {
            if (!RequireFeature(FeatureCapability::VehicleAlwaysSkidMarks, error)) return false;
            if (!Vehicle::SetAlwaysSkidMarks(args["enabled"].AsBool(true))) {
                error = "Unsupported: always skid marks";
                return false;
            }
        } else if (command == "vehicle.setDisableParticles") {
            if (!RequireFeature(FeatureCapability::VehicleDisableParticles, error)) return false;
            if (!Vehicle::SetDisableParticles(args["enabled"].AsBool(true))) {
                error = "Unsupported: vehicle particles";
                return false;
            }
        } else if (command == "vehicle.setTrafficDensity") {
            if (!RequireFeature(FeatureCapability::VehicleTrafficDensity, error)) return false;
            if (!Vehicle::SetTrafficDensity(static_cast<float>(args["value"].AsNumber()))) {
                error = "Unsupported: traffic density";
                return false;
            }
        } else if (command == "vehicle.getTrafficDensity") {
            if (!RequireFeature(FeatureCapability::VehicleTrafficDensity, error)) return false;
            float value = 0.0f;
            if (!Vehicle::TryGetTrafficDensity(value)) {
                error = "Unsupported: traffic density";
                return false;
            }
            Json::Value result = Object();
            result.Set("value", Json::Value(static_cast<double>(value)));
            outputJson = result.Serialize(false);
            return true;
        } else if (command == "vehicle.getDisableParticles") {
            if (!RequireFeature(FeatureCapability::VehicleDisableParticles, error)) return false;
            bool value = false;
            if (!Vehicle::TryGetDisableParticles(value)) {
                error = "Unsupported: vehicle particles";
                return false;
            }
            Json::Value result = Object();
            result.Set("value", Json::Value(value));
            outputJson = result.Serialize(false);
            return true;
        } else if (command == "vehicle.getAlwaysSkidMarks") {
            if (!RequireFeature(FeatureCapability::VehicleAlwaysSkidMarks, error)) return false;
            bool value = false;
            if (!Vehicle::TryGetAlwaysSkidMarks(value)) {
                error = "Unsupported: always skid marks";
                return false;
            }
            Json::Value result = Object();
            result.Set("value", Json::Value(value));
            outputJson = result.Serialize(false);
            return true;
        } else if (command == "scene.getMissionStatus") {
            if (!RequireFeature(FeatureCapability::SceneMission, error)) return false;
            Json::Value result = Object();
            result.Set("status", Json::Value(Scene::GetMissionStatus()));
            outputJson = result.Serialize(false);
            return true;
        } else if (command == "scene.startMission") {
            if (!RequireFeature(FeatureCapability::SceneMission, error)) return false;
            const int missionId = args["missionId"].AsInt(-1);
            if (!Scene::StartMission(missionId)) {
                error = "MissionUnavailable: cannot start mission";
                return false;
            }
        } else if (command == "scene.abortMission") {
            if (!RequireFeature(FeatureCapability::SceneMission, error)) return false;
            if (!Scene::AbortMission()) {
                error = "MissionUnavailable: no mission running";
                return false;
            }
        } else if (command == "scene.passMission") {
            if (!RequireFeature(FeatureCapability::SceneMissionPass, error)) return false;
            if (!Scene::PassMission()) {
                error = "MissionUnavailable: no mission running";
                return false;
            }
        } else if (command == "scene.setMissionTimerFrozen") {
            if (!RequireFeature(FeatureCapability::SceneMissionTimer, error)) return false;
            Scene::SetMissionTimerFrozen(args["enabled"].AsBool(true));
        } else if (command == "scene.getMissionTimerFrozen") {
            if (!RequireFeature(FeatureCapability::SceneMissionTimer, error)) return false;
            Json::Value result = Object();
            result.Set("value", Json::Value(Scene::IsMissionTimerFrozen()));
            outputJson = result.Serialize(false);
            return true;
        } else if (command == "world.setTime") {
            if (!RequireFeature(FeatureCapability::WorldTime, error)) return false;
            World::SetTime(
                std::clamp(args["hour"].AsInt(), 0, 23),
                std::clamp(args["minute"].AsInt(), 0, 59));
        } else if (command == "world.setWeather") {
            if (!RequireFeature(FeatureCapability::WorldWeather, error)) return false;
            World::SetWeather(args["id"].AsInt(), args["lock"].AsBool(false));
        } else if (command == "world.setNoWaterPhysics") {
            if (!RequireFeature(FeatureCapability::WorldNoWaterPhysics, error)) return false;
            World::SetNoWaterPhysics(args["enabled"].AsBool(true));
        } else if (command == "world.getNoWaterPhysics") {
            if (!RequireFeature(FeatureCapability::WorldNoWaterPhysics, error)) return false;
            Json::Value result = Object();
            result.Set("value", Json::Value(World::IsNoWaterPhysics()));
            outputJson = result.Serialize(false);
            return true;
        } else if (command == "world.setGravity") {
            if (!RequireFeature(FeatureCapability::WorldGravity, error)) return false;
            World::SetGravity(static_cast<float>(args["value"].AsNumber(9.8)));
        } else if (command == "teleport.to") {
            if (!RequireFeature(FeatureCapability::TeleportBasic, error)) return false;
            if (!Teleport::To(
                    static_cast<float>(args["x"].AsNumber()),
                    static_cast<float>(args["y"].AsNumber()),
                    static_cast<float>(args["z"].AsNumber()),
                    args["interior"].AsInt())) {
                error = "Teleport rejected";
                return false;
            }
        } else if (command == "host.message") {
            XBase::Host::QueueMessage(args["text"].AsString().c_str());
        } else {
            error = "UnknownCommand: " + command;
            return false;
        }

        outputJson = "{\"ok\":true}";
        return true;
    }

    bool IsKeyDown(int key) override {
        return Input::IsDown(static_cast<Input::Key>(key));
    }

    float FrameDelta() override {
        return Hooks::GetFrameDeltaSeconds();
    }

    bool WorldReady() override {
        return Core::IsWorldReady();
    }

    bool MenuVisible() override {
        return Hooks::IsMenuVisible();
    }

    void QueueMessage(const std::string& message) override {
        XBase::Host::QueueMessage(message.c_str());
    }

    void DrawOverlayText(float x, float y, std::uint32_t color, const std::string& value) override {
        UI::Canvas::Text(Vec2{x, y}, UnpackColor(color), value.c_str());
    }

    void DrawRectFilled(
        float x1, float y1, float x2, float y2, std::uint32_t color) override {
        UI::Canvas::RectFilled(Vec2{x1, y1}, Vec2{x2, y2}, UnpackColor(color));
    }

    void DrawRect(
        float x1, float y1, float x2, float y2, std::uint32_t color, float thickness) override {
        UI::Canvas::Rect(Vec2{x1, y1}, Vec2{x2, y2}, UnpackColor(color), thickness);
    }

    void DrawLine(
        float x1, float y1, float x2, float y2, std::uint32_t color, float thickness) override {
        UI::Canvas::Line(Vec2{x1, y1}, Vec2{x2, y2}, UnpackColor(color), thickness);
    }

    void DisplaySize(float& width, float& height) override {
        const Vec2 size = UI::GetDisplaySize();
        width = size.x;
        height = size.y;
    }
};

} // namespace

std::unique_ptr<Host> CreateRuntimeHost() {
    return std::make_unique<RuntimeHost>();
}

} // namespace XBase::Plugins
