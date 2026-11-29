#pragma once

#include <memory>
#include <string>

#include "PluginHost.h"

namespace XBase::Plugins {

struct Status {
    std::string id;
    std::string name;
    std::string version;
    std::string state;
    std::string error;
    bool enabled = false;
    bool loaded = false;
    bool active = false;
    std::uint64_t memoryBytes = 0;
    double lastCallbackMs = 0.0;
    std::uint64_t lastReloadMs = 0;
    std::uint64_t overBudgetCount = 0;
};

// 共享运行时在首次 Process 前注册宿主；重复注册会整体重建插件实例。
bool SetHost(std::unique_ptr<Host> host);
void ClearHost();
Host* CurrentHost();

void Process(float deltaSeconds);
void Render();
void Shutdown();

std::string Directory();
std::string ListJson();
std::string StatusJson(const std::string& pluginId);
bool Reload(const std::string& pluginId);
bool SetEnabled(const std::string& pluginId, bool enabled);
bool OpenLog(const std::string& pluginId);

// 宿主在渲染或界面线程调用时只入队，下一次 Process 按游戏线程顺序执行。
void QueueReload(const std::string& pluginId);
void QueueSetEnabled(const std::string& pluginId, bool enabled);

// 供管理页的宿主 WebBridge 使用；返回结果已序列化为 JSON。
std::string HandleWebCall(const std::string& method, const std::string& paramsJson);

} // namespace XBase::Plugins
