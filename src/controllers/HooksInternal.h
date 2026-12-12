#pragma once

#include <Windows.h>
#include <d3d9.h>

namespace XBase::Detail::Hooks {

// 游戏窗口句柄，仅在 Hooks 初始化完成后有效。
HWND GetGameWindow();

// 当前 ImGui 使用的 D3D9 设备，未就绪时返回 nullptr。
IDirect3DDevice9* GetD3D9Device();

// 当前 ImGui 显示尺寸，通常等于游戏后缓冲像素，未就绪时返回零
void GetDisplaySize(float& width, float& height);

// 游戏自身记录的全屏状态，用于识别转换层伪装成窗口模式的独占全屏
bool IsGameFullscreen();

// 是否有外部组件（WindowedMode / Remix 等）接管了窗口过程。此时原生 HWND 覆盖层
// 容易抢焦点导致游戏暂停，WebView 应改用抓帧回显（贴图）呈现。
bool IsExternalWindowManagerActive();

} // namespace XBase::Detail::Hooks
