# XBase Launcher

> 面向 GTA6 的轻量启动客户端。深色底、落日橙与桃红、细线分隔和少量青绿，
> 视觉语言取自 Vice City，而不是通用的卡片式启动器。

XBase Launcher 从 G2M Next 中单独抽离，只保留 GTA6 启动能力：路径检测、
VIctory 运行时、FSR3 / DLSS 渲染参数与 Windows 硬件加速 GPU 计划。MOD 管理、
诊断页、多游戏库和主题切换都已移除。

项目使用 [Kasumi](https://blog.miomoe.cn/docs/kasumi) 框架构建。前端为
React + TypeScript + Vite，Windows 宿主为 Win32 + WebView2。所有原生能力通过
应用插件 `xbase` 暴露，项目只消费 Kasumi SDK，不复制框架源码。

## 界面

页面保持单屏启动台结构：

- 自绘标题栏：品牌、当前游戏、拖动区域、最小化 / 最大化 / 关闭。
- 左侧窄导航：当前游戏、运行时信息与宿主连接状态。
- 启动舞台：Vice City 日落、透视网格、棕榈剪影与 `VI` 水印。
- 启动前检查：Kasumi 宿主、`victory.exe`、GTA6 主程序、工作目录。
- 快捷参数条：帧生成、升频模式、目标规格与缓存目录。
- 双列配置：启动路径与高级运行时目录；帧生成器、升频、Series S 与 HAGS。
- 底部保存栏：保存配置、恢复默认，并提示未保存改动。

浏览器预览会保留完整界面，但文件选择、路径检测、系统设置和启动只显示预览提示。

## 功能

- 单一 GTA6 配置：只接受 `victory.exe` 与 `game_scarlett_master.exe`。
- 启动链校验：检查启动器、游戏主程序、工作目录和文件名。
- FSR3 / DLSS：支持升频模式、2×–6× 插帧与 Series S 720p 目标规格。
- 原生启动：通过 `CreateProcessW` 注入 `VICTORY_*` 环境变量并拉起 VIctory。
- 硬件加速 GPU 计划：读取和切换 `HwSchMode`，需要 UAC，重启后生效。
- 配置持久化：通过 Kasumi `store` 保存，加载时兼容旧版 G2M 配置键。
- 自绘窗口：无原生标题栏，支持拖动、双击最大化、还原与关闭。
- 浏览器降级：普通浏览器中不调用原生命令，只保留界面与本地存储。

## 目录结构

| 路径 | 责任 |
| --- | --- |
| `frontend/` | React 前端、启动页、bridge 调用与样式 |
| `frontend/src/index.css` | 全局设计令牌、布局、组件与响应式样式 |
| `windows/` | Win32 + WebView2 宿主 |
| `windows/app_plugins.cpp` | XBase 应用插件：检测、启动、HAGS、窗口最大化 |
| `extensions/xbase.extension.json` | 应用插件清单与命令契约 |
| `android/` | Android WebView 壳；GTA6 启动能力仅 Windows 可用 |
| `kasumi.config.json` | 包名、版本、权限、窗口与插件配置 |

## 快速开始

```bash
pnpm install
pnpm ksm doctor
pnpm dev:windows
pnpm build:windows
```

Windows 构建产物位于：

```text
.ksm/dist/windows/xbase-launcher.exe
```

构建需要 CMake、Visual Studio C++ 工具链、vcpkg 与 Evergreen WebView2 Runtime。
首次开发会在 `.ksm/vcpkg/` 初始化依赖，之后复用缓存。

## 默认启动配置

| 项 | 默认值 |
| --- | --- |
| VIctory | 未设置，首次启动选择游戏目录后自动识别 |
| 工作目录 | 未设置，识别 `victory.exe` 后使用其所在目录 |
| 游戏本体 | 未设置，自动识别 `game_scarlett_master.exe` |
| 缓存目录 | 未设置，默认使用工作目录下的 `cache` |
| 数据目录 | 未设置，默认使用工作目录下的 `data` |
| 帧生成器 | FSR3 |
| 升频模式 | balanced |
| 插帧倍率 | 2× |
| Series S | 开启 |

首次使用时点击「选择游戏目录并自动识别」，选择一个包含 `victory.exe` 与
`game_scarlett_master.exe` 的根目录，宿主会递归扫描并回填启动路径、工作目录与
缓存/数据目录。也可以在每个路径输入框里直接选择文件或目录。保存后会重新检测
路径；启动时会先保存当前配置，再校验并拉起 VIctory。

宿主构造的命令行等价于：

```text
victory.exe play <game_scarlett_master.exe> ^
  --dlss <off|dlaa|quality|balanced|performance> ^
  --fg-type <fsr|dlss> --framegen <2..6> [--series-s]
```

启动前会注入：

```text
VICTORY_GAME_DIR
VICTORY_CACHE_DIR
VICTORY_DATA_DIR
VICTORY_STREAMLINE_DIR
VICTORY_FIDELITYFX_DIR
VICTORY_LOG=warn
```

## 渲染档位

- **FSR3**：AMD FidelityFX 帧生成，固定 2×；依赖 DLSS 升频作为输入。
- **DLSS**：NVIDIA DLSS 帧生成，可设 2×–6×；需要 RTX 显卡与 HAGS。
- **Series S**：以 720p 渲染再升频，降低显存与带宽压力。
- **升频模式**：`off`、`dlaa`、`quality`、`balanced`、`performance`。

## 硬件加速 GPU 计划

宿主读取：

```text
HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\HwSchMode
```

- `2` 表示开启，`1` 表示关闭。
- 已提权时直接写注册表；未提权时通过 `reg.exe` 触发 UAC。
- 修改成功返回 `requiresRestart: true`，需要重启 Windows。
- 取消 UAC 返回 `cancelled: true`，不会修改系统设置。

## 应用插件

`kasumi.config.json` 启用以下 Windows 框架能力：

```text
core, store, window, log, dialog
```

权限：

```text
store, window.control, window.manage, log.write, dialog, app.xbase
```

应用插件 `xbase` 暴露五个命令：

| 命令 | 说明 |
| --- | --- |
| `app.xbase.inspectGta6` | 校验 VIctory、GTA6 主程序与工作目录 |
| `app.xbase.launchGta6` | 组装参数与环境变量并启动 VIctory |
| `app.xbase.detectPaths` | 递归扫描所选目录并返回识别到的可执行文件路径 |
| `app.xbase.gpuScheduling` | 读取或修改 Windows 硬件加速 GPU 计划 |
| `app.xbase.toggleMaximize` | 切换主窗口最大化 / 还原 |

前端只通过 `kasumi-bridge` 调用上述命令。窗口拖动、最小化、关闭、文件选择与
确认框使用框架的 `window` 与 `dialog` 能力。

## 配置持久化

配置通过 Kasumi `store` 保存，键名固定。加载顺序为：

1. 读取当前存储键；
2. 读取旧版 G2M 存储键并归一化；
3. 回退到 `localStorage`；
4. 最后使用默认配置。

浏览器预览中只写入 `localStorage`，不会触碰原生存储。

## 验证

```bash
pnpm typecheck
pnpm ksm doctor
pnpm build:windows
```

冒烟测试可运行：

```powershell
.\.ksm\dist\windows\xbase-launcher.exe --smoke-test
```

前端冒烟流程会 ping bridge、执行一次 GTA6 路径检测，然后关闭窗口。失败信息写入
`%TEMP%\xbase-self-test-error.txt`，宿主在 15 秒后兜底退出。

## 排查

1. `kasumi.config.json` 非法：运行 `pnpm ksm doctor`。
2. 缺少 WebView2 Runtime：安装 Evergreen Runtime 后重启应用。
3. 启动失败：检查 VIctory、游戏主程序和文件名是否完全匹配。
4. HAGS 修改失败：确认 UAC 未取消；旧版 Windows 可能不支持。
5. 找不到依赖：设置 `VCPKG_ROOT`，CMake 会按 `windows/vcpkg.json` 安装。
