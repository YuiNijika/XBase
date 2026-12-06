# XBase Launcher

> 面向多游戏的桌面启动器。界面采用 Comfy Desktop 布局与 shadcn/ui 中性色体系，
> 左侧为游戏库与导航，主区域为欢迎页、游戏幻灯片与启动配置。

XBase Launcher 从 G2M Next 中单独抽离，保留启动所需的配置与游戏库管理。
游戏库支持 `gtaiii`、`gtaiii_de`、`gtavc`、`gtavc_de`、`gtasa`、`gtasa_de`、
`gtaiv`、`gtav`、`gtav_de`、`gtalcs`、`gtavi_pc_for_xbox` 与 `custom`。
添加目录时会自动识别类型与主程序；GTA6 不再默认创建，需要用户自行添加。
GTA6 使用 VIctory 运行时，其它游戏直接拉起主程序。MOD 下载页读取 GTA ModX
社区资源。

项目使用 [Kasumi](https://blog.miomoe.cn/docs/kasumi) 框架构建。前端为
React + TypeScript + Vite，Windows 宿主为 Win32 + WebView2。所有原生能力通过
应用插件 `xbase` 暴露，项目只消费 Kasumi SDK，不复制框架源码。

## 界面

页面采用 Comfy Desktop 风格：

- 左侧固定侧栏：品牌、添加游戏、主页 / 游戏库 / MOD 下载、已添加游戏列表、
  登录账号、桌面端设置与宿主状态。
- 右上角窗口控制：版本检测、最小化、最大化 / 还原、关闭；顶部空白区域可拖动。
- 主页：欢迎语、已添加游戏的幻灯片轮播、空库引导与游戏库状态卡片。
- 游戏库：网格视图，支持打开、启动、管理与移除任意已添加游戏。
- 游戏详情：对齐 Comfy Desktop 应用详情页，顶部标题、状态、操作、标签页与
  四列统计卡片；概览、启动配置、文件位置分栏展示。
- MOD 页：对齐 Comfy Desktop 应用网格，顶部搜索、紧凑筛选与封面卡片。
- 添加游戏对话框：12 种游戏类型选择，选择目录后自动识别类型、名称与主程序。
- 登录对话框：OAuth PKCE 授权、回调粘贴、账号信息与退出登录。

浏览器预览会保留完整界面，但文件选择、路径检测和启动只显示预览提示。

## 功能

- 多游戏库：保留全部已添加游戏，支持切换、编辑与移除；首次启动为空库。
- 游戏类型：完整覆盖 GTA III / VC / SA 重置版、GTA V 增强版、GTA IV / LCS、GTA VI（Xbox 移植版）与自定义。
- 自动识别：按主程序名与目录关键词推断类型，识别失败时保留手动选择。
- 资源映射：封面与图标直接读取 `launcher/assets/games`，构建时复制到 `dist/games`。
- GTA VI（Xbox 移植版）配置：内置四种运行时来源——`VIctory`、`Darner`、`Foxhound`、`Mandy`——另可切换到自定义启动器；主程序定位 `game_scarlett_master.exe`。
- 自定义游戏：直接启动任意 `.exe`，可配置工作目录、启动参数与本地封面。
- 启动链校验：检查运行时、游戏主程序、工作目录和文件名。
- 渲染分控：独立选择 FSR3 / DLSS、升频模式、DLSS 插帧倍率与 Series S 目标规格。
- MOD 管理：游戏详情页读取该游戏的 `XBase/Mods`、`XBase/Launcher/Mods` 与 `XBase/Plugins`，通过「导入 MOD」下拉菜单选择文件夹、ZIP 或单文件（`.asi`、`.dll`、`.ini`、`.cs`、`.js`、`.ts`），可卸载已安装 MOD、启停 XPlugins、打开目录；在线 MOD 库支持分类、作品筛选和分页。「文件位置」页同时列出 `modloader/`、`cleo/`、`plugins/`、`scripts/`、`update/`、`XBase/Mods`、`XBase/Plugins` 并可直接打开。
- MOD 导入：经典 III / VC / SA 兼容旧版 `modx.json` 清单并安装到 `plugins/`、`cleo/`、`scripts/`、`update/`、`modloader/[G2M] 名称/`；GTA V 使用 ASI / ScriptHookV / `mods/` / LML 规则，三部曲最终版使用 `Gameface` 的 PAK / LogicMods / UE4SS 规则。原始文件保存在 `XBase/Launcher/Mods/<id>`，游戏目录中的目标优先创建软链接，失败时回退硬链接或复制；与已有文件冲突时自动备份为 `*.xbasebak`，卸载时删除链接并恢复备份。安装记录写入 `XBase/Launcher/records/<id>.json`（含文件列表、存储路径、挂载方式、备份路径、类型、启用状态、游戏类型与打开路径），并兼容旧的 `XBase/Launcher/mods/<id>.json`。
- MOD 构建器：选择 MOD 目录后自动扫描并推断安装目标，可编辑元数据与逐文件安装路径、按 III/VC/SA 限定生效游戏，一键生成 `modx.json`、打包 ZIP 或直接导入当前游戏；类型选择 `XBase` 时按 XBase 结构拆分 `plugins/*.asi` 与 `XBase/Mods/<基名>/`，并生成/合并 `package.json`。游戏过滤兼容旧清单里的 `iii`/`vc`/`sa` 别名。
- 游戏下载：侧栏「游戏下载」页通过 `https://api.miomoe.cn/xbase/games/downlaod/list` 拉取分类作品，含封面/图标、标签、体积与夸克/迅雷/百度/123 多网盘下载源；接口不可用时回退离线列表，下载后可通过「添加本地游戏」加入游戏库。
- 更新检测：同时读取 GitHub Releases 与 GTA ModX 的版本号并取较高者，24 小时缓存；navbar 版本号在检测到新版本时悬停触发卡片，展示更新内容、GitHub 与 GTAMODX 下载源以及刷新按钮。
- 原生启动：通过 `CreateProcessW` 拉起所选启动器，并按其约定注入环境变量（`VICTORY_*` / `DARNER_*` / `LEONIDA_*`）。
- XMenu 加载：GTA VI 自动探测游戏进程 PID 并注入 `XMenuVI.dll`。
- 配置持久化：通过 Kasumi `store` 保存，加载时兼容旧版 G2M 配置键。
- 账号登录：侧边栏登录入口点击后展开账号卡片，卡片内按钮直接跳转系统浏览器完成 PKCE 授权；30 秒内没有收到 `xbase://` 回调时自动打开手动登录窗口，可重新授权或粘贴回调地址。优先读取 `GET /xbase/oauth` 的客户端标识与端点，失败时使用内置公开配置；账号名称优先展示公开昵称而不是登录名。
- 开发资源：`windows.resources` 会把 `runtime/` 整体复制到开发、构建与打包输出目录。`runtime/` 下 `GTAVI_Launcher/` 存放各 GTA6 启动器（`victory.exe`、`darner.exe`、`Foxhound/`、`mandy/`、`larp/`）；`XBase/` 是游戏侧 `XBase` 的完整载荷（`Library/WebView2Loader64.dll`、`Mods/XMenuVI.dll` 与 `Mods/XMenu/` 的 GTA6 React 构建资源），启动或加载修改器时整体镜像到游戏根目录的 `XBase`，保证 DLL、WebView2 加载器与菜单页面同版本。旧的 `runtime/XMenu` 与启动器 `XBase/Mods/XMenu/` 仅作为兼容回退，三部曲资源由 XMenu 自己的安装器维护。
- 自绘窗口：无原生标题栏，支持拖动、双击最大化、还原与关闭。
- 浏览器降级：普通浏览器中不调用原生命令，只保留界面与本地存储。

## 目录结构

| 路径 | 责任 |
| --- | --- |
| `frontend/` | React 前端、主页、游戏库、详情页、MOD 列表、bridge 调用与样式 |
| `frontend/src/index.css` | 全局设计令牌、布局、组件与响应式样式 |
| `frontend/src/lib/games.ts` | 游戏库模型、归一化、持久化与增删改 |
| `frontend/src/lib/game-types.ts` | 游戏类型、资源映射、主程序候选与类型推断 |
| `frontend/src/lib/auth.ts` | OAuth PKCE、会话持久化与用户资料 |
| `frontend/src/lib/mods.ts` | GTA ModX 请求、数据归一化与外部链接 |
| `frontend/src/lib/updates.ts` | 版本接口、版本比较、24 小时缓存与更新页链接 |
| `frontend/src/components/home/` | 欢迎页、游戏轮播与游戏库状态卡片 |
| `frontend/src/components/library/` | 游戏库网格与操作 |
| `frontend/src/components/game/` | 游戏详情、概览、启动配置与文件位置 |
| `frontend/src/components/dialogs/` | 添加游戏、登录与桌面端设置对话框 |
| `frontend/src/components/mods/` | MOD 下载页、筛选、分页与资源卡片 |
| `frontend/src/components/app/` | 侧栏、窗口栏、版本面板 |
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

登录默认连接 `https://api.miomoe.cn/xbase/oauth`，可通过环境变量覆盖：

```text
VITE_XBASE_API_BASE_URL=https://api.miomoe.cn
VITE_XBASE_OAUTH_REDIRECT_URI=xbase://oauth/callback
```

发现端点返回 `client_id` 与 `authorize`、`token`、`userinfo` 三个端点。
该端点可能要求站内登录态，因此启动器内置了同样的端点与公开 `client_id`
作为兜底，可用 `VITE_XBASE_OAUTH_CLIENT_ID` 覆盖。授权码换取令牌使用
`authorization_code`、`code_verifier` 与 `redirect_uri`。启动器使用系统浏览器
完成授权，并通过 `xbase://oauth/callback` 深链自动接收授权码，不需要应用密钥。

Windows 构建产物位于：

```text
.ksm/dist/windows/xbase-launcher.exe
```

内置运行时的发布目录需要整体解压，不能只复制启动器：

```text
xbase-launcher.exe
runtime\GTAVI_Launcher\victory.exe
runtime\GTAVI_Launcher\darner.exe
runtime\GTAVI_Launcher\Foxhound\
runtime\GTAVI_Launcher\mandy\
runtime\GTAVI_Launcher\larp\
runtime\XBase\Library\WebView2Loader64.dll
runtime\XBase\Mods\XMenuVI.dll
runtime\XBase\Mods\XMenu\ui.html
runtime\XBase\Mods\XMenu\package.json
runtime\XBase\Mods\XMenu\data\app.js
runtime\XBase\Mods\XMenu\data\app.css
runtime\XBase\Mods\XMenu\data\ui-schema.json
runtime\XBase\Mods\XMenu\data\i18n\...
```

启动器只携带 GTA6 的 React 菜单资源，不包含 III / VC / SA 的菜单定义。
启动游戏或加载修改器时，会把 `runtime\XBase` 整体镜像到所选游戏根目录的 `XBase`：
`Library\WebView2Loader64.dll`、`Mods\XMenuVI.dll` 与 `Mods\XMenu` 的 React 资源一起
同步，保证注入的 DLL 与菜单页面始终来自同一版本。如果启动器本身就解压在游戏根目录，则
直接复用，不重复复制。

### GTA6 启动器来源

| 来源 | 入口 | 说明 |
| --- | --- | --- |
| `VIctory`（内置） | `victory.exe play <game>` | 默认；注入 `VICTORY_*` 环境变量，启动前清理旧的 F1 设置 |
| `Darner` | `darner play <game>` | 注入 `DARNER_GAME_DIR/CACHE_DIR/DATA_DIR` |
| `Foxhound` | `Foxhound.exe`（图形界面） | 自带 `victory.exe` 与 `D3D12\D3D12Core.dll`，由界面自行启动游戏 |
| `Mandy` | `powershell -File mandy\scripts\play-d3d12.ps1 -Game <游戏目录>` | 终端启动，注入 `LEONIDA_*`，走 D3D12 兼容运行时 |
| `larp` | `larp.exe run <game> --execute --console series-s 或 series-x` | 社区增强版 VIctory（Rust 重写），注入 `LARP_*`，使用独立 `Larp\bin` 运行时与专属缓存 |
| 自定义 | 任意 `.exe` | 注入 `VICTORY_*`，按 VIctory 参数约定启动 |

Foxhound 会校验同目录下存在 `victory.exe` 与 `D3D12\D3D12Core.dll` 才算完整。
Mandy 仅保留终端启动所需的精简载荷：`scripts/play-d3d12.ps1` 为入口，
`d3d12/scripts/play-nvidia.ps1` 负责预编译与真正的启动，`d3d12/target/diag/leonida.exe`
为运行时，另含 `built-with.txt`、`D3D12/D3D12Core.dll` 与可选的
`tools/prompt_glyph_movies.py`（无 Python 时回退 Xbox 图标）。源码、测试、GUI
启动器与构建产物均已从运行时中移除。Mandy 使用独立的 D3D12 缓存：XBase 把
`LEONIDA_CACHE_DIR` 指向 `<数据目录>\cache-2`、`LEONIDA_DATA_DIR` 指向
`<数据目录>\data`，与 VIctory 的 `cache` 完全隔离——共用同一缓存会让 D3D12
管线缓存与 VIctory 的格式不匹配，导致加载动画后崩溃。

larp 是 VIctory 的社区增强版（Rust 重写）。把 `Larp\` 目录放到
`runtime\GTAVI_Launcher\larp\`（`larp.exe` 位于 `bin\`）即可被自动识别；也可把
`larp.exe` 放在 `runtime\GTAVI_Launcher\larp\` 或 `runtime\` 下。XBase 在 larp 包
根目录启动，注入 `LARP_GAME_DIR/CACHE_DIR/DATA_DIR`（以及存在时的
`LARP_DLSS_PATH/LARP_FSR_PATH`），把缓存与存档指向 `<数据目录>\larp\cache` 与
`<数据目录>\larp\data`，默认带 `-- -skipToIIS` 跳过开场动画。

内置的 larp 运行时已精简为「终端启动 + 调试」最小集：保留 `bin\larp.exe`、
`bin\launch.ps1`、`bin\configure.ps1`、VC 运行库、`bin\dlss\`（NVIDIA DLSS 升频/插帧/
光线重建）、`bin\D3D12\`（含 `d3d12SDKLayers.dll` 调试层）与 `bin\shader-replace\`，
以及根目录的 `configure.cmd`、`series-s.cmd`、`series-x.cmd`、`options.ini`。已移除
文档/示例（`README.txt`、`controls.example.ini`）与 AMD `fsr\` 载荷；如需 FSR，把
`fsr\` 放回 `bin\` 下即可（XBase 仅在目录存在时才注入 `LARP_FSR_PATH`）。

构建需要 CMake、Visual Studio C++ 工具链、vcpkg 与 Evergreen WebView2 Runtime。
首次开发会在 `.ksm/vcpkg/` 初始化依赖，之后复用缓存。

## 启动配置

| 项 | 默认值 |
| --- | --- |
| 游戏本体 | 未设置，自动识别 `game_scarlett_master.exe` |
| 运行时来源 | 内置 `VIctory` / `Darner` / `Foxhound` / `Mandy` / `larp`，或切换自定义 |
| 数据目录 | 游戏目录下的 `data`，可选择旧的 `victory-fg\data` 或其它目录 |
| 缓存目录 | 游戏目录下的 `cache`，可选择旧的 `victory-fg\cache` 或其它目录 |
| 渲染档位 | FSR3 · 均衡升频 |

首次使用时点击「选择目录」，选择一个包含 `game_scarlett_master.exe` 的根目录，
宿主会递归扫描并回填游戏主程序与工作目录。默认不需要单独选择 `victory.exe`；
如需使用其他版本，在「运行时来源」切换到自定义，再浏览选择目标文件。

工作目录不单独配置：内置模式使用启动器（内置 `victory.exe`）所在目录，自定义
模式使用所选 `victory.exe` 所在目录。缓存目录默认使用游戏目录下的 `cache`；
也可以单独选择或填写其它目录，选择 `victory-fg` 这类运行时目录时会自动匹配其中
的 `cache` 子目录；留空即恢复默认规则。存档与设置由「数据目录」单独控制：留空时使用
游戏目录下的 `data`；选择 `victory-fg` 这类运行时目录时会自动匹配其中的 `data`
子目录，也可以直接选择或填写 `data` 目录本身。启动器不会复制旧缓存、存档或设置，
只有明确选择对应目录后才会复用原有内容。保存后会重新检测路径；启动时会先保存
当前配置，再校验并拉起 VIctory。

宿主构造的命令行等价于：

```text
# VIctory / 自定义
victory.exe play <game_scarlett_master.exe> ^
  --dlss <off|dlaa|quality|balanced|performance> ^
  --fg-type <fsr|dlss> --framegen 2 --series-s

# Darner
darner.exe play <game_scarlett_master.exe> ^
  --dlss <off|dlaa|quality|balanced|performance> ^
  --fg-type <fsr|dlss> --framegen 2 --series-s

# Mandy（经 powershell 转交 D3D12 终端脚本；DLAA 映射为 quality）
powershell -NoProfile -ExecutionPolicy Bypass -File mandy\scripts\play-d3d12.ps1 ^
  -Game <游戏目录> -NoSmoothMotion -SeriesX ^
  -Dlss <quality|balanced|performance> -FrameGen 2

# larp（社区增强版 VIctory，Rust 重写）
larp.exe run <game_scarlett_master.exe> --execute --console series-s -- -skipToIIS
```

启动前会把 `%LOCALAPPDATA%\victory\victory-settings.txt` 备份为
`victory-settings.txt.last-f1` 并移除，避免上一次 F1 菜单里的 DLSS / 帧生成设置
覆盖启动器参数。F1 调整只影响当前一次运行，下一次启动仍以启动器配置为准。

启动前会注入：

```text
# VIctory / 自定义
VICTORY_GAME_DIR
VICTORY_CACHE_DIR
VICTORY_DATA_DIR
VICTORY_STREAMLINE_DIR
VICTORY_FIDELITYFX_DIR
VICTORY_LOG=warn

# Darner
DARNER_GAME_DIR
DARNER_CACHE_DIR
DARNER_DATA_DIR

# Mandy
LEONIDA_GAME_DIR
LEONIDA_CACHE_DIR
LEONIDA_DATA_DIR

# larp
LARP_GAME_DIR
LARP_CACHE_DIR
LARP_DATA_DIR
LARP_DLSS_PATH
LARP_FSR_PATH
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

「桌面端设置」提供日间模式与自定义调色板。日间模式默认为「跟随系统」，
也可固定为浅色或深色；系统主题变化时会实时同步。

调色板包含四个可编辑颜色：

- **主色**：选中状态、强调边框与重点信息。
- **辅色**：渐变与辅助强调。
- **高亮**：标题光晕与高亮细节。
- **底色**：深色模式的背景基色，浅色模式会据此派生中性背景。

默认使用 GTA6 风格的迈阿密配色（`#FF4F96 / #FF8A5C / #FFD166 / #080B16`），
可以随时恢复。自定义颜色与日间模式保存到 `localStorage`，并自动计算对比文字色，
同时驱动侧栏、卡片、按钮与焦点态。

## 游戏库

游戏库使用 `GameLibrary` v3 结构，保留全部游戏条目与当前选中项：

```ts
interface GameLibrary {
  version: 3
  activeGameId: string
  games: GameProfile[]
}
```

`GameProfile.kind` 为 `gta6` 或 `custom`。GTA6 条目携带 `gta6` 运行时配置；
自定义条目只保存主程序、工作目录、启动参数与封面。旧版单游戏数据会自动迁移，
并补齐 `kind`、时间戳与排序字段。

添加游戏时选择游戏目录，宿主会扫描目录并优先选择体积最大的可执行文件；
封面支持 PNG、JPEG、WebP 与 GIF，读取后以 data URL 保存到游戏库。

## 加载修改器

启动游戏后点击「加载修改器」，启动器会自动查找游戏进程的 PID，并把
`XMenuVI.dll` 直接注入目标进程，不再依赖 `XMenuVILoader.exe`。游戏内按 `M`
打开 XMenu，按 `Esc` 关闭。进程识别覆盖 `game_scarlett_master.exe`、`victory.exe`、
`leonida.exe`、`larp.exe` 与 `darner*.exe`；Foxhound 与 Mandy 先经自己的启动器拉起游戏，
启动器的 GUI/PowerShell 进程不会被误注入。

注入前会检查并在需要时把启动器 `runtime\XBase` 整体同步到游戏根目录的 `XBase`
（`Library\WebView2Loader64.dll`、`Mods\XMenuVI.dll` 与 `Mods\XMenu` 资源）。
由于 VIctory / Darner / Larp 都是在加载器进程内加载游戏镜像，菜单实际运行在加载器
进程里、`XBaseDirectory()` 指向加载器自身目录，因此启动器会把同一份载荷额外同步到
被注入进程的真实模块目录（例如 `larp\bin\XBase`），并通过 `VICTORY_GAME_DIR` 把真正的
游戏根目录告知 XBase，避免 WebView2 后端因找不到加载器与菜单页面而初始化失败。

DLL 优先使用启动器内置的 `runtime\XBase\Mods\XMenuVI.dll`；若缺失，再依次查找游戏
`XBase\Mods`、游戏主程序目录（兼容根目录旧版 DLL）、`victory.exe` 目录、工作目录、
启动器 `runtime` 目录与启动器目录。内置 `victory.exe` 优先从
启动器 `runtime` 目录读取，找不到时回退到启动器根目录以兼容旧安装。
外部启动游戏时也可以直接点击按钮，启动器会在 15 秒内等待可注入的游戏窗口。

失败时会显示注入阶段、菜单初始化的真实结果；如果游戏尚未启动，会提示先进入主界面。

## MOD 构建器

侧栏的「MOD 构建器」页参照旧版 GtaModxManager 的构建流程实现：

1. 「选择 MOD 目录」调用 `app.xbase.scanModSource`，递归列出文件并按扩展名推断安装目标
   （`modloader/`、`cleo/`、`plugins/`、`scripts/`、`update/`），若目录已含 `modx.json`
   或 `package.json` 则读取并回填。
2. 填写名称、版本、作者、描述、类型与 GTAMODX/GitHub 链接；每个文件可改安装目标路径，
   并勾选 III / VC / SA 限定生效游戏（不勾选表示通用）。选择 XBase 类型时可填写载荷基名与
   XBase 版本要求，文件会按 `.asi/.dll/.ini/.cxx → plugins/`、其余文件 →
   `XBase/Mods/<基名>/` 重排。
3. 「生成 modx.json」调用 `app.xbase.writeModManifest` 写入来源目录；XBase 类型会同时合并
   或生成 `package.json`（`name`、`version`、`author`、`description`、`engines.xbase`）。
   「打包 ZIP」调用 `app.xbase.packageMod`；「导入到当前游戏」复用 `app.xbase.importMod`。

生成的 `modx.json` 与导入逻辑保持一致（`files[].path/installTo/games`）；导入端的游戏过滤
同时接受旧清单的 `iii`/`vc`/`sa` 与 XBase 的 `gtaiii`/`gtavc`/`gtasa` 等标识。

XBase 模组的安装结果与官方目录约定一致：ASI 载荷进入 `plugins/`，清单、`config.json`、
`data/`、`ui/` 等进入 `XBase/Mods/<基名>/`，与 `XBasePayloadBaseName()` 导出的基名保持一致。

### GTA V 安装规则

- `.asi` 及其所在文件夹的伴生文件安装到游戏根目录；`ScriptHookV.dll`、ASI Loader
  代理 DLL 与 `OpenIV.asi` 同样保留在根目录。
- `.cs` / `.vb` 与普通脚本 DLL 安装到 `scripts/`；已有 `mods/`、`update/`、
  `scripts/`、`plugins/`、`lml/`、`menyoostuff/`、`eup/`、`ScriptHookVDotNet/`
  前缀的目录会原样保留。
- `dlc.rpf` 所在文件夹会整体安装到
  `mods/update/x64/dlcpacks/<DLC 名称>/`；DLC 名称优先读取 `setup2.xml` 中的
  `nameHash`，读不到时回退到文件夹名。同一目录的 `content.xml` 等文件不会漏装。
  仍需在 OpenIV 中把该 DLC 名称写入 `update.rpf` 的 `dlclist.xml`。
- `gameconfig.xml`、`.oiv`、`.rpf` 与 YFT / YTD / YDD 等 RPF 资源无法仅靠复制生效，
  会跳过并提示使用 OpenIV / CodeWalker，避免把资源散落到游戏根目录。

### 三部曲最终版安装规则

最终版（`gtaiii_de` / `gtavc_de` / `gtasa_de`）的游戏内容位于 `Gameface/`：

- `.pak`、`.utoc`、`.ucas`、`.sig` 安装到 `Gameface/Content/Paks/~mods`；
  带 `LogicMods/` 前缀的蓝图模组安装到 `Gameface/Content/Paks/LogicMods`。
- `UE4SS.dll`、`dwmapi.dll`、`xinput1_3.dll`、`UE4SS-settings.ini` 及其同目录的
  完整 `ue4ss/` 文件夹安装到 `Gameface/Binaries/Win64`。
- 含 `Enabled.txt` 的模组文件夹、带 `Scripts/` 的 Lua 模组与散装 `.lua` 文件安装到
  `Gameface/Binaries/Win64/ue4ss/Mods/<MOD 名称>/`；C++ UE4SS 模组会提示检查
  `mods.txt` 是否启用。
- 已经带 `Gameface/`、`Content/Paks/`、`~mods/`、`LogicMods/` 或 `Binaries/Win64/`
  前缀的压缩包会保持原有目录结构，不会重复套一层 `Gameface`。

MOD 构建器扫描目录时会传入当前游戏类型，因此 GTA V 与最终版显示的目标路径和实际导入
规则一致；经典三部曲仍按 ModLoader / CLEO / ASI 规则推断。

## 游戏下载

侧栏的「游戏下载」页通过 Kasumi `http` 插件请求
`https://api.miomoe.cn/xbase/games/downlaod/list`，按接口返回的 `data.categories`
渲染分类与作品卡片。每张卡片展示封面/图标、平台与版本、体积、标签，并按
`downloadLinks` 生成夸克、迅雷、百度、123 网盘下载按钮（`shell.openExternal` 打开）。

前端会根据作品名称与标签把接口条目映射到 `GameType`（如血战唐人街 `gtacw`、
罪恶都市传奇 `gtavcs`），从而复用对应的封面/图标；速通版与手机版分别回退到
`gtavc_speedrun.webp` 与各移动端图标。接口不可用或返回空数据时，页面自动回退到
内置离线备用列表并提示可刷新重试。

## MOD 下载

侧栏的「MOD 下载」页通过 `https://api.miomoe.cn/modx/mods` 获取 GTA ModX 资源，
调用由 Kasumi `http` 插件完成，避免 WebView 的跨域限制。页面支持分类、作品、每页数量
筛选和分页；「查看下载」会由 `shell.openExternal` 打开作品详情页。

GTA ModX 当前提供罪恶都市、圣安地列斯与 GTA III 资源，默认「全部作品」会显示全站内容。

## 更新检测

标题栏版本按钮会自动并行请求两个来源并取较高版本：

```text
https://api.miomoe.cn/modx/mods/xbase_launcher      # GTAMODX，读取 data.version + data.description
https://api.github.com/repos/YuiNijika/XBase/releases?per_page=10  # GitHub，取最高 semver
```

成功结果缓存 24 小时，点击「检查更新」或卡片内「刷新」会强制刷新。检测到新版本时，
navbar 版本号悬停（或点击固定）触发卡片，展示当前/云端版本、来源版本、更新内容
（GitHub Release notes）、以及「刷新更新 / GitHub / GTAMODX」按钮。

仅当两个来源都不可用时才显示「版本接口没有返回有效数据」；MOD 尚未公开时接口返回 404
会静默跳过，不影响启动器使用。构建版本由 `package.json` 注入；原生运行时优先使用
`KSM.app.getInfo().version`，浏览器预览则回退到构建时版本。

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

应用插件 `xbase` 暴露以下命令：

| 命令 | 说明 |
| --- | --- |
| `app.xbase.inspectGta6` | 校验内置或自定义 VIctory、GTA6 主程序与工作目录 |
| `app.xbase.launchGta6` | 使用内置或自定义 victory.exe 启动游戏 |
| `app.xbase.launchGame` | 使用 `CreateProcessW` 启动任意自定义游戏主程序 |
| `app.xbase.detectPaths` | 递归扫描所选目录并返回 GTA6 主程序路径 |
| `app.xbase.detectGame` | 扫描游戏目录，返回主程序、候选列表与建议名称 |
| `app.xbase.readImage` | 读取本地封面并转换为 data URL |
| `app.xbase.pickFile` | 选择 `victory.exe` 或游戏主程序 |
| `app.xbase.pickFolder` | 选择游戏根目录用于自动识别 |
| `app.xbase.pickModArchive` | 选择用于导入的 `.zip` 压缩包 |
| `app.xbase.pickModFile` | 选择用于导入的单文件 MOD |
| `app.xbase.importMod` | 将文件夹、ZIP 或单文件 MOD 安装到游戏目录 |
| `app.xbase.loadMenu` | 自动探测 GTA6 进程并注入 XMenuVI |
| `app.xbase.toggleMaximize` | 切换主窗口最大化 / 还原 |
| `app.xbase.scanModSource` | 扫描 MOD 目录，返回文件列表与推断的安装目标 |
| `app.xbase.writeModManifest` | 将编辑后的清单写入 `modx.json` |
| `app.xbase.packageMod` | 将 MOD 目录打包为 ZIP（依赖系统 `tar.exe`） |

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
