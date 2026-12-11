#pragma once

// 单文件 XBase.dll 形态的注入式自举。
// 仅在定义 XBASE_SINGLE_DLL 的运行时目标里生效：DllMain 早期装补丁并异步加载 asi。
namespace XBase::Loader {

void SingleDllAttach(void* module);
void SingleDllDetach();

} // namespace XBase::Loader
