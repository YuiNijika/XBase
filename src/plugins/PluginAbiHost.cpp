#include "PluginHost.h"

#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace XBase::Plugins {
namespace {

class AbiHost final : public Host {
public:
    explicit AbiHost(const XBaseHostServices& services)
        : services_(services),
          fallback_(CreateRuntimeHost()) {}

    const char* Name() const override {
        return services_.owner ? services_.owner : "abi-host";
    }

    bool HostDrivesRender() const override {
        return services_.drawText != nullptr
            && services_.drawRectFilled != nullptr
            && services_.drawRect != nullptr
            && services_.drawLine != nullptr;
    }

    bool PanelMount(const std::string& specJson) override {
        if (services_.panelMount) {
            return services_.panelMount(specJson.c_str(), services_.userData) != 0;
        }
        return fallback_->PanelMount(specJson);
    }

    void PanelUnmount(const std::string& modId) override {
        if (services_.panelUnmount) {
            services_.panelUnmount(modId.c_str(), services_.userData);
        } else {
            fallback_->PanelUnmount(modId);
        }
    }

    bool PanelBindValue(
        const std::string& controlId,
        PanelReadFn read,
        PanelWriteFn write,
        void* callbackUserData) override {
        if (services_.panelBindValue) {
            return services_.panelBindValue(
                controlId.c_str(),
                read,
                write,
                callbackUserData,
                services_.userData) != 0;
        }
        return fallback_->PanelBindValue(controlId, read, write, callbackUserData);
    }

    bool PanelBindText(
        const std::string& controlId,
        PanelTextReadFn read,
        PanelTextWriteFn write,
        void* callbackUserData) override {
        if (services_.panelBindText) {
            return services_.panelBindText(
                controlId.c_str(),
                read,
                write,
                callbackUserData,
                services_.userData) != 0;
        }
        return fallback_->PanelBindText(controlId, read, write, callbackUserData);
    }

    bool PanelBindAction(
        const std::string& controlId,
        PanelActionFn run,
        void* callbackUserData) override {
        if (services_.panelBindAction) {
            return services_.panelBindAction(
                controlId.c_str(),
                run,
                callbackUserData,
                services_.userData) != 0;
        }
        return fallback_->PanelBindAction(controlId, run, callbackUserData);
    }

    void PanelNotifyChanged(const std::string& controlId, double value) override {
        if (services_.panelNotifyChanged) {
            services_.panelNotifyChanged(controlId.c_str(), value, services_.userData);
        } else {
            fallback_->PanelNotifyChanged(controlId, value);
        }
    }

    void PanelNotifyTextChanged(const std::string& controlId, const std::string& value) override {
        if (services_.panelNotifyTextChanged) {
            services_.panelNotifyTextChanged(controlId.c_str(), value.c_str(), services_.userData);
        } else {
            fallback_->PanelNotifyTextChanged(controlId, value);
        }
    }

    bool PanelAvailable() override {
        if (services_.panelAvailable) return services_.panelAvailable(services_.userData) != 0;
        return fallback_->PanelAvailable();
    }

    void PanelShow(const std::string& modId) override {
        if (services_.panelShow) {
            services_.panelShow(modId.c_str(), services_.userData);
        } else {
            fallback_->PanelShow(modId);
        }
    }

    void PanelHide() override {
        if (services_.panelHide) {
            services_.panelHide(services_.userData);
        } else {
            fallback_->PanelHide();
        }
    }

    std::string GameSnapshot() override {
        if (!services_.gameSnapshot) return fallback_->GameSnapshot();
        char buffer[4096]{};
        const int needed = services_.gameSnapshot(buffer, sizeof(buffer), services_.userData);
        if (needed <= 0) return "{}";
        if (needed <= static_cast<int>(sizeof(buffer))) {
            return std::string(buffer, static_cast<std::size_t>(needed - 1));
        }
        std::vector<char> large(static_cast<std::size_t>(needed), '\0');
        services_.gameSnapshot(large.data(), static_cast<std::uint32_t>(large.size()), services_.userData);
        return std::string(large.data());
    }

    bool GameInvoke(
        const std::string& command,
        const std::string& argsJson,
        std::string& outputJson,
        std::string& error) override {
        if (!services_.gameInvoke) {
            return fallback_->GameInvoke(command, argsJson, outputJson, error);
        }
        char output[4096]{};
        const int result = services_.gameInvoke(
            command.c_str(),
            argsJson.c_str(),
            output,
            sizeof(output),
            services_.userData);
        outputJson.assign(output);
        if (result == 0) {
            error = outputJson.empty() ? "host rejected command" : outputJson;
            return false;
        }
        return true;
    }

    bool IsKeyDown(int key) override {
        if (services_.isKeyDown) return services_.isKeyDown(key, services_.userData) != 0;
        return fallback_->IsKeyDown(key);
    }

    float FrameDelta() override {
        if (services_.frameDelta) return services_.frameDelta(services_.userData);
        return fallback_->FrameDelta();
    }

    bool WorldReady() override {
        if (services_.worldReady) return services_.worldReady(services_.userData) != 0;
        return fallback_->WorldReady();
    }

    bool MenuVisible() override {
        if (services_.menuVisible) return services_.menuVisible(services_.userData) != 0;
        return fallback_->MenuVisible();
    }

    void QueueMessage(const std::string& message) override {
        if (services_.queueMessage) {
            services_.queueMessage(message.c_str(), services_.userData);
        } else {
            fallback_->QueueMessage(message);
        }
    }

    void DrawOverlayText(float x, float y, std::uint32_t color, const std::string& value) override {
        if (services_.drawText) {
            services_.drawText(x, y, color, value.c_str(), services_.userData);
        } else {
            fallback_->DrawOverlayText(x, y, color, value);
        }
    }

    void DrawRectFilled(
        float x1, float y1, float x2, float y2, std::uint32_t color) override {
        if (services_.drawRectFilled) {
            services_.drawRectFilled(x1, y1, x2, y2, color, services_.userData);
        } else {
            fallback_->DrawRectFilled(x1, y1, x2, y2, color);
        }
    }

    void DrawRect(
        float x1, float y1, float x2, float y2, std::uint32_t color, float thickness) override {
        if (services_.drawRect) {
            services_.drawRect(x1, y1, x2, y2, color, thickness, services_.userData);
        } else {
            fallback_->DrawRect(x1, y1, x2, y2, color, thickness);
        }
    }

    void DrawLine(
        float x1, float y1, float x2, float y2, std::uint32_t color, float thickness) override {
        if (services_.drawLine) {
            services_.drawLine(x1, y1, x2, y2, color, thickness, services_.userData);
        } else {
            fallback_->DrawLine(x1, y1, x2, y2, color, thickness);
        }
    }

    void DisplaySize(float& width, float& height) override {
        if (services_.getDisplaySize) {
            services_.getDisplaySize(&width, &height, services_.userData);
        } else {
            fallback_->DisplaySize(width, height);
        }
    }

private:
    XBaseHostServices services_{};
    std::unique_ptr<Host> fallback_;
};

} // namespace

std::unique_ptr<Host> CreateAbiHost(const XBaseHostServices& services) {
    if (services.size < sizeof(XBaseHostServices)) return nullptr;
    return std::make_unique<AbiHost>(services);
}

} // namespace XBase::Plugins
