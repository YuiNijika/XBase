#pragma once

// 内置于 XBase 单文件 DLL 的 ASI 加载器。
// 取代外部 Ultimate ASI Loader：XBase.dll 注入进程后由它扫描并 LoadLibrary 各 *.asi 模组，
// 让模组无需再依赖 dinput8 代理或独立的 ASI loader。
//
// 目录契约（按加载顺序，先子目录后本目录，与 UAL 的 ForEachFolder 一致）：
//   1. XBase.dll 所在目录（UAL 的 loader 目录，不递归）
//   2. <game>\            游戏根目录（UAL loader 在根目录时的等价位置，不递归）
//   3. <game>\scripts\    1 层子目录（UAL）
//   4. <game>\plugins\    1 层子目录（UAL）
//   5. <game>\XBase\Asis\ 1 层子目录（XBase 专用 asi 目录，新增）
//   6. <game>\XBase\Mods\<mod>\**  每个 mod 子目录向下 3 层（新增）
// 路径大小写不敏感去重；加载前把工作目录切到该 asi 所在目录，便于插件读取同目录资源。
namespace XBase::Loader {

// 在游戏 EXE 的 kernel32 导入表上安装一次性启动触发器。
// 触发器命中后才在游戏线程执行 Install，避免在 DllMain 或独立 worker 中提前加载 ASI。
bool PrepareStartupTrigger();

// 扫描上述目录并逐个加载 asi。可重复调用，内部只执行一次。线程安全。
void Install();

// 反向卸载已加载的 asi（进程正常退出时调用；进程终止时不调用，交给系统回收）。
void Shutdown();

} // namespace XBase::Loader