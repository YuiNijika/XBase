#pragma once

// 极早期、崩溃安全的启动日志。不依赖 Log/Platform 初始化：
// 每次调用以 Win32 追加写 <game>\XBase_boot.log 并关闭句柄，保证崩溃前最后一行已落盘。
// 用于定位 XBase.dll 初始化（尤其 SilentPatch）在哪一步出问题。
namespace XBase::Loader {

void BootLog(const char* message);

// 安装进程级未处理异常过滤器：崩溃时把异常码/地址/出错模块写进全局日志。
void InstallCrashHandler();

} // namespace XBase::Loader
