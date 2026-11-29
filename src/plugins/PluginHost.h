#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include <XBase/Abi.h>

namespace XBase::Plugins {

using PanelReadFn = double (*)(void*);
using PanelWriteFn = void (*)(double, void*);
using PanelTextReadFn = int (*)(char*, std::uint32_t, void*);
using PanelTextWriteFn = void (*)(const char*, void*);
using PanelActionFn = void (*)(void*);

// 插件内核只依赖这个抽象，不直接触碰宿主模块的 STL 状态。
class Host {
public:
    virtual ~Host() = default;

    virtual const char* Name() const = 0;
    virtual bool HostDrivesRender() const = 0;

    virtual bool PanelMount(const std::string& specJson) = 0;
    virtual void PanelUnmount(const std::string& modId) = 0;
    virtual bool PanelBindValue(
        const std::string& controlId,
        PanelReadFn read,
        PanelWriteFn write,
        void* callbackUserData) = 0;
    virtual bool PanelBindText(
        const std::string& controlId,
        PanelTextReadFn read,
        PanelTextWriteFn write,
        void* callbackUserData) = 0;
    virtual bool PanelBindAction(
        const std::string& controlId,
        PanelActionFn run,
        void* callbackUserData) = 0;
    virtual void PanelNotifyChanged(const std::string& controlId, double value) = 0;
    virtual void PanelNotifyTextChanged(const std::string& controlId, const std::string& value) = 0;
    virtual bool PanelAvailable() = 0;
    virtual void PanelShow(const std::string& modId) = 0;
    virtual void PanelHide() = 0;

    virtual std::string GameSnapshot() = 0;
    virtual bool GameInvoke(
        const std::string& command,
        const std::string& argsJson,
        std::string& outputJson,
        std::string& error) = 0;
    virtual bool IsKeyDown(int key) = 0;

    virtual float FrameDelta() = 0;
    virtual bool WorldReady() = 0;
    virtual bool MenuVisible() = 0;
    virtual void QueueMessage(const std::string& message) = 0;

    virtual void DrawOverlayText(float x, float y, std::uint32_t color, const std::string& value) = 0;
    virtual void DrawRectFilled(
        float x1, float y1, float x2, float y2, std::uint32_t color) = 0;
    virtual void DrawRect(
        float x1, float y1, float x2, float y2, std::uint32_t color, float thickness) = 0;
    virtual void DrawLine(
        float x1, float y1, float x2, float y2, std::uint32_t color, float thickness) = 0;
    virtual void DisplaySize(float& width, float& height) = 0;
};

std::unique_ptr<Host> CreateRuntimeHost();
std::unique_ptr<Host> CreateAbiHost(const XBaseHostServices& services);

} // namespace XBase::Plugins
