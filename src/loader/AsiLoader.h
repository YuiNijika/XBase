#pragma once

// 内置于 XBase 单文件 DLL 的 ASI 加载器。
// 取代外部 Ultimate ASI Loader：XBase.dll 注入进程后由它扫描并 LoadLibrary 各 *.asi 模组，
// 让模组无需再依赖 dinput8 代理或独立的 ASI loader。
//
// 目录契约（检测到外部 ASI Loader 时只扫第 5 项）：
//   1. 运行时模块所在目录（不递归）
//   2. <game>\            游戏根目录（不递归）
//   3. <game>\scripts\    递归扫描（保护上限 64 层）
//   4. <game>\plugins\    递归扫描（保护上限 64 层）
//   5. <game>\XBase\Asis\ 递归扫描（保护上限 64 层，始终由内置加载器负责）
// 路径大小写不敏感去重；XBase\Mods 由 XBaseModLoader.asi 处理，这里不扫。
namespace XBase::Loader {

// 进程内是否已存在外部 ASI Loader（如 UAL）：命中后内置加载器只负责 XBase\Asis。
bool ExternalAsiLoaderDetected();

// 在游戏 EXE 的 kernel32 导入表上安装一次性启动触发器。
// 触发器命中后才在游戏线程执行 Install，避免在 DllMain 或独立 worker 中提前加载 ASI。
bool PrepareStartupTrigger();

// 扫描上述目录并逐个加载 asi。可重复调用，内部只执行一次。线程安全。
void Install();

// 反向卸载已加载的 asi（进程正常退出时调用；进程终止时不调用，交给系统回收）。
void Shutdown();

} // namespace XBase::Loader