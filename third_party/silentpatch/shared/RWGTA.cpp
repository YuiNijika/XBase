// XBase 单文件形态：运行时本身已链接 plugin-sdk（Plugin_VC.lib），其中已提供真实的游戏
// RenderWare 函数（RwD3D8SetRenderState / RwD3D8GetRenderState / RwRenderStateSet /
// RwRenderStateGet / RwIm2DGetNearScreenZ / RwMatrixDestroy 等）。
// SilentPatch 独立发行时因为不链接游戏/RW，才在 RWGTA.cpp 里自行重定义这些函数；
// 集成进 XBase 后这些重定义会与 Plugin_VC.lib 发生多重定义冲突，且仓库内无任何调用方，
// 所以整体移除，沿用 plugin-sdk 提供的真实实现（行为等价，且就是游戏实际使用的那份）。
#include "RWGTA.h"

// Common.cpp 会调用它来定位 RwD3D8 接口并重定向；集成后那些重定向函数已移除，
// 真实 RwD3D8* 由 plugin-sdk 提供，这里只需报告成功。
bool RWGTA::Patches::TryLocateRwD3D8()
{
    return true;
}
