# XBase Launcher

> 面向 GTA6 的轻量启动客户端。深色底、落日橙与桃红、细线分隔和少量青绿，
> 视觉语言取自 Vice City，而不是通用的卡片式启动器。

XBase Launcher 从 G2M Next 中单独抽离，只保留启动所需的配置：游戏目录与渲染档位。
VIctory 默认使用启动器目录内置的 `victory.exe`，也可以切换为自定义路径。
本地 MOD 管理、诊断页、多游戏库、主题切换和系统级 GPU 调度都已移除；MOD 下载页
改为读取 GTA ModX 社区资源。

项目使用 [Kasumi](https://blog.miomoe.cn/docs/kasumi) 框架构建。前端为
React + TypeScript + Vite，Windows 宿主为 Win32 + WebView2。所有原生能力通过
应用插件 `xbase` 暴露，项目只消费 Kasumi SDK，不复制框架源码。

## 界面

页面保持单屏启动台结构：

- 自绘标题栏：品牌、当前游戏、拖动区域、最小化 / 最大化 / 关闭。
- 左侧窄导航：GTA6 启动、MOD 下载、运行时信息与宿主连接状态。
- 启动舞台：Vice City 日落、透视网格、棕榈剪影与 `VI` 水印。
- 启动前检查：Kasumi 宿主、VIctory 运行时、GTA6 主程序、工作目录。
- 双列配置：游戏路径与运行时来源（内置 / 自定义）；右侧为帧生成器、升频、倍率与 Series S。
- 底部保存栏：滚动到配置区时吸附，提供保存配置与恢复默认。

浏览器预览会保留完整界面，但文件选择、路径检测和启动只显示预览提示。

## 功能

- 单一 GTA6 配置：默认使用内置 `victory.exe`，也支持自定义 `victory.exe` 与 `game_scarlett_master.exe`。
- 启动链校验：检查运行时、游戏主程序、工作目录和文件名。
- 渲染分控：独立选择 FSR3 / DLSS、升频模式、DLSS 插帧倍率与 Series S 目标规格。
- MOD 下载：通过 Kasumi `http.request` 读取 GTA ModX 列表，支持分类、作品筛选和分页。
- 更新检测：读取 GTAMODX 的 `data.version`，24 小时缓存，接口未公开时静默降级。
- 原生启动：通过 `CreateProcessW` 注入 `VICTORY_*` 环境变量并拉起 VIctory。
- XMenu 加载：自动探测游戏进程的 PID，直接注入启动器目录的 `XMenuVI.dll`。
- 配置持久化：通过 Kasumi `store` 保存，加载时兼容旧版 G2M 配置键。
- 自绘窗口：无原生标题栏，支持拖动、双击最大化、还原与关闭。
- 浏览器降级：普通浏览器中不调用原生命令，只保留界面与本地存储。

## 目录结构

| 路径 | 责任 |
| --- | --- |
| `frontend/` | React 前端、启动页、MOD 列表、bridge 调用与样式 |
| `frontend/src/index.css` | 全局设计令牌、布局、组件与响应式样式 |
| `frontend/src/lib/mods.ts` | GTA ModX 请求、数据归一化与外部链接 |
| `frontend/src/lib/updates.ts` | 版本接口、版本比较、24 小时缓存与更新页链接 |
| `frontend/src/components/mods/` | MOD 下载页、筛选、分页与资源卡片 |
| `frontend/src/components/app/update-menu.tsx` | 标题栏版本面板与手动检查入口 |
| `windows/` | Win32 + WebView2 宿主 |
| `windows/app_plugins.cpp` | XBase 应用插件：检测、启动、XMenu 注入、文件选择、窗口最大化 |
| `extensions/xbase.extension.json` | 应用插件清单与命令契约 |
| `android/` | Android WebView 壳；GTA6 启动能力仅 Windows 可用 |
| `kasumi.config.json` | 包名、版本、权限、窗口、图标与插件配置 |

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

内置运行时的发布目录需要整体解压，不能只复制启动器：

```text
victory.exe
xbase-launcher.exe
XMenuVI.dll
XBase\Library\WebView2Loader64.dll
XBase\Mods\XMenu\ui.html
XBase\Mods\XMenu\data\...
```

内置模式会从 `victory.exe` 旁边的 `XBase` 目录加载 React 页面与 WebView2
Loader；如果该目录缺失，菜单会提示页面或运行时不可用。

构建需要 CMake、Visual Studio C++ 工具链、vcpkg 与 Evergreen WebView2 Runtime。
首次开发会在 `.ksm/vcpkg/` 初始化依赖，之后复用缓存。

## 启动配置

| 项 | 默认值 |
| --- | --- |
| 游戏本体 | 未设置，自动识别 `game_scarlett_master.exe` |
| VIctory 运行时 | 启动器目录内置 `victory.exe`，可切换自定义 |
| 数据目录 | 启动器目录下的 `data`，可选择旧的 `victory-fg\data` |
| 缓存目录 | 内置运行时使用启动器目录的 `cache`；自定义运行时使用 `victory.exe` 所在目录的 `cache` |
| 渲染档位 | FSR3 · 均衡升频 |

首次使用时点击「选择目录」，选择一个包含 `game_scarlett_master.exe` 的根目录，
宿主会递归扫描并回填游戏主程序与工作目录。默认不需要单独选择 `victory.exe`；
如需使用其他版本，在「运行时来源」切换到自定义，再浏览选择目标文件。

工作目录不单独配置：内置模式使用启动器（内置 `victory.exe`）所在目录，自定义
模式使用所选 `victory.exe` 所在目录。缓存目录默认跟随运行时：内置模式使用启动器
目录的 `cache`，自定义模式使用 `victory.exe` 所在目录的 `cache`，因此选择
`victory-fg\victory.exe` 时默认得到 `victory-fg\cache`。缓存目录也可以单独选择
或填写；留空即恢复上述自动规则。存档与设置由「数据目录」单独控制：留空时使用
启动器目录下的 `data`；选择 `victory-fg` 这类运行时目录时会自动匹配其中的 `data`
子目录，也可以直接选择或填写 `data` 目录本身。启动器不会复制旧缓存、存档或设置，
只有明确选择对应目录后才会复用原有内容。保存后会重新检测路径；启动时会先保存
当前配置，再校验并拉起 VIctory。

宿主构造的命令行等价于：

```text
victory.exe play <game_scarlett_master.exe> ^
  --dlss <off|dlaa|quality|balanced|performance> ^
  --fg-type <fsr|dlss> --framegen 2 --series-s
```

启动前会把 `%LOCALAPPDATA%\victory\victory-settings.txt` 备份为
`victory-settings.txt.last-f1` 并移除，避免上一次 F1 菜单里的 DLSS / 帧生成设置
覆盖启动器参数。F1 调整只影响当前一次运行，下一次启动仍以启动器配置为准。

启动前会注入：

```text
VICTORY_GAME_DIR
VICTORY_CACHE_DIR
VICTORY_DATA_DIR
VICTORY_STREAMLINE_DIR
VICTORY_FIDELITYFX_DIR
VICTORY_LOG=warn
```

## 渲染参数

- **FSR3**：AMD FidelityFX 帧生成，固定 2×；依赖 DLSS 升频作为输入。
- **DLSS**：NVIDIA DLSS 帧生成，可选 2×–6×；需要 RTX 显卡。
- **Series S**：以 720p 渲染再升频，降低显存与带宽压力。
- **升频模式**：`off`、`dlaa`、`quality`、`balanced`、`performance`。

插帧倍率与 Series S 开关会随配置持久化；DLSS 可选 `2×–6×`，FSR3 固定为 `2×`。

DLSS 帧生成仍要求 Windows 已开启硬件加速 GPU 计划；该设置由系统控制面板管理，
启动器不再代为修改注册表。

## 界面配色

标题栏右侧的外观面板提供日间模式与 5 套配色。日间模式默认为「跟随系统」，
也可固定为浅色或深色；系统主题变化时会实时同步。

配色默认使用 GTA6 风格的「迈阿密」霓虹粉，并共享 MusicStorm 的色板语言：

- **迈阿密**：霓虹粉、珊瑚橙与海盐青
- **日落**：暖橙余晖与低饱和海蓝
- **海风**：晴空蓝、浪花青与沙滩金
- **北境**：冷静蓝灰与轻盈晨雾
- **森林**：苔绿、湖水与暖金

配色与日间模式保存到 `localStorage`，同时驱动背景柔光、舞台日落、按钮、
焦点态与状态色。每套配色都分别提供浅色和深色变量。

## 加载修改器

启动游戏后点击「加载修改器」，启动器会自动查找 `victory.exe` 的 PID，并把
`XMenuVI.dll` 直接注入目标进程，不再依赖 `XMenuVILoader.exe`。游戏内按 `M`
打开 XMenu，按 `Esc` 关闭。

DLL 按以下顺序查找：显式参数、游戏主程序目录、`victory.exe` 目录、工作目录、
启动器目录、当前工作目录。外部启动游戏时也可以直接点击按钮，启动器会在 15 秒内
等待可注入的游戏窗口。

失败时会显示注入阶段、菜单初始化的真实结果；如果游戏尚未启动，会提示先进入主界面。

## MOD 下载

侧栏的「MOD 下载」页通过 `https://api.miomoe.cn/modx/mods` 获取 GTA ModX 资源，
调用由 Kasumi `http` 插件完成，避免 WebView 的跨域限制。页面支持分类、作品、每页数量
筛选和分页；「查看下载」会由 `shell.openExternal` 打开作品详情页。

GTA ModX 当前提供罪恶都市、圣安地列斯与 GTA III 资源，默认「全部作品」会显示全站内容。

## 更新检测

标题栏版本按钮会自动请求 `https://api.miomoe.cn/modx/mod/xbase_launcher`，读取响应的
`data.version` 并与当前版本比较。成功结果缓存 24 小时，点击「检查更新」会强制刷新。

MOD 尚未公开时接口会返回 404，面板会显示「未公开 / 暂无云端版本信息」，不弹错误通知，
也不影响启动器使用。发现新版本时可从面板直接打开：

```text
https://gtamodx.com/mods/xbase_launcher
```

构建版本由 `package.json` 注入；原生运行时优先使用 `KSM.app.getInfo().version`，
浏览器预览则回退到构建时版本。

## 应用插件

`kasumi.config.json` 启用以下 Windows 框架能力：

```text
core, store, window, log, dialog, http, shell
```

权限：

```text
store, window.control, window.manage, log.write, dialog,
http.request, shell.open, app.xbase
```

应用插件 `xbase` 暴露七个命令：

| 命令 | 说明 |
| --- | --- |
| `app.xbase.inspectGta6` | 校验内置或自定义 VIctory、GTA6 主程序与工作目录 |
| `app.xbase.launchGta6` | 使用内置或自定义 victory.exe 启动游戏 |
| `app.xbase.detectPaths` | 递归扫描所选目录并返回 GTA6 主程序路径 |
| `app.xbase.pickFile` | 选择 `victory.exe` 或游戏主程序 |
| `app.xbase.pickFolder` | 选择游戏根目录用于自动识别 |
| `app.xbase.loadMenu` | 自动探测 GTA6 进程并注入 XMenuVI |
| `app.xbase.toggleMaximize` | 切换主窗口最大化 / 还原 |

前端只通过 `kasumi-bridge` 调用上述命令。窗口拖动、最小化、关闭与确认框使用框架的
`window` 与 `dialog` 能力。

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
pnpm frontend:build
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
4. 找不到依赖：设置 `VCPKG_ROOT`，CMake 会按 `windows/vcpkg.json` 安装。
