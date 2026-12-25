#pragma once

// 极早期启动与保底日志：转发到 NativeLog，追加写入 <game>\XBase\Logs\Boot.log。
// 不截断历史日志，崩溃处理器与初始化早期均可安全落盘。
namespace XBase::Loader {

void BootLog(const char* message);
void BootLogLine(const char* tag, const char* level, const char* message);

void InstallCrashHandler();
void UninstallCrashHandler();

} // namespace XBase::Loader
