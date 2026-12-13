# XBase

> GTA SA / VC / III 的底层能力库与运行时。上层模组只通过 `include/XBase` 的公共头调用它，不碰 plugin-sdk、ImGui、D3D 或裸地址。

## 边界

```mermaid
flowchart LR
  MOD[XMenu / 各模组] --> API[XBase 公共头 include/XBase]
  API --> CORE[XBase Core / 领域状态机]
  CORE --> BE[SA / VC / III backend]
  BE --> LOW[plugin-sdk / Hook / RW / D3D / Win32]
```

- 公共头：`include/XBase/*.h`，`XBase.h` 聚合全部头。
- 私有实现：`src/controllers/`、`src/backends/`。
- 宿主只能 include `include/XBase`，不得引用 `XBase/src`、plugin-sdk、ImGui、D3D 或裸地址。
- `XBaseSA` / `XBaseVC` / `XBaseIII` 按游戏版本分别链接，禁止交叉使用。

不属于 XBase 的内容：具体模组的业务编排、数据内容与界面文案，归各自模组。

## 交付形态

XBase 有三种交付形态，按使用方式区分：

| 形态 | 产物 | 谁用 |
| --- | --- | --- |
| 静态库 | `XBaseSA.lib` / `XBaseVC.lib` / `XBaseIII.lib` | 宿主直接链接（如 XMenu） |
| 单文件前置 | `XBase.dll`（根目录，每游戏各一份） | 注入进程，内置 ASI 加载器 + SilentPatch（VC/III）；运行时统一为这一份 |

两类共用同一套 `include/XBase` 与领域实现，区别只在装载方式。原「共享运行时（多文件，`XBase\Library\XBase{ver}.dll`）」形态已**移除**。

### 单文件 XBase.dll（VC / III / SA）

目标：前置组件只装一个 XBase 运行时入口，并由 XBase 统一承载 ASI 加载和版本补丁。

- VC / III 产物：`XBase.dll` + `dinput8.dll` 加载桩；XBase.dll 内置 SilentPatch 与 ASI 加载器。
- SA 产物：`XBase.dll` + `vorbisFile.dll` 加载桩；XBase.dll 内置 ASI 加载器，SilentPatch SA 仍未接入。
- 加载时机兼容 Ultimate ASI Loader：XBase 在入口阶段只安装游戏 EXE 的启动 API 触发器，等游戏线程首次进入 `GetStartupInfo*` / `GetModuleHandle*` / `GetProcAddress` 后，再恢复导入表并加载 ASI。触发器不可用时才回退到 worker 加载。
- ASI 加载日志：`XBase\\Logs\\XBase_ASI_Loader.log`；启动和崩溃日志：`XBase\\Logs\\XBase_Boot.log`。
- 直丢包：`Build.bat Release --no-pause` 产出 `build/bin/Release/XBase-VC/`、`XBase-III/`、`XBase-SA/`，按游戏把对应目录内容覆盖进游戏根目录。

VC / III / SA 都已具备单文件前置形态；modloader 通过 `XBaseModLoader.asi` 接入 `XBase\\Mods` 资源目录，避免 XBase 内置扫描器与 ModLoader 重复加载同一批 ASI。

### ASI 加载目录（单文件形态）

内置加载器按下列顺序扫描（先子目录，后本目录）：

| # | 目录 | 递归 |
| :-: | --- | --- |
| 1 | `XBase.dll` 所在目录 | 否 |
| 2 | `<游戏根目录>\` | 否 |
| 3 | `<游戏根目录>\scripts\` | 递归扫描 |
| 4 | `<游戏根目录>\plugins\` | 递归扫描 |
| 5 | `<游戏根目录>\XBase\Asis\` | 递归扫描 |

- 只认 `*.asi`（大小写不敏感，排除 `*.asix`）。
- 跳过 junction / symlink，避免目录环。
- 加载前把工作目录切到该 asi 所在目录，全部加载后恢复。
- 已加载（同全路径）跳过。
- `XBase\\Mods` 不由内置扫描器处理，由 `XBaseModLoader.asi` 交给 ModLoader 统一扫描，避免重复加载。
- 加载时机遵循 UAL 兼容模型：优先由游戏线程启动 API 触发，不能安装触发器时才使用 worker fallback。
- 日志写入 `<游戏根目录>\\XBase\\Logs\\XBase_ASI_Loader.log`，逐行记录 `OK / SKIP / FAIL(err)`。

## 前置条件

- Windows x86 工具链，Visual Studio C++ Desktop Development。
- Premake 5：优先 `tools/premake5.exe`。
- plugin-sdk：设置 `PLUGIN_SDK_DIR`，或在相邻目录提供 `../plugin-sdk`。
- 工程固定 C++20、Win32 / x86、静态运行库 `/MT`、MBCS。

面板前端改 `panel/` 时才需要 Node.js。

## 构建

```bat
Build.bat Release --no-pause
```

批处理必须保持 CRLF 行尾，`cmd` 在 LF 下会找不到 `call :label` 标签。`.gitattributes` 固定 `*.bat` 为 CRLF。

| 参数 | 说明 |
| --- | --- |
| `Release` / `Debug` | 构建配置，默认 Release |
| `--toolset v143` | 覆盖平台工具集，默认 `v145` |
| `--no-pause` | 结束不暂停，适合 CI 与脚本调用 |

构建产出：

| 产物 | 职责 |
| --- | --- |
| `XBaseBootstrap.lib` | 加载器 asi 入口，含版本探测与共享库引导 |
| `XBasePayloadEntry.lib` | 两段式形态 payload dll 入口 |
| `XBaseRuntimeEntry.lib` | `XBase.asi` 入口，只引导共享运行时 |
| `XBaseModEntry.lib` | 单文件 asi 入口，引导后跑本模块业务 |
| `XBaseSA.lib` / `XBaseVC.lib` / `XBaseIII.lib` | 按版本的静态后端 |
| `XBase/Library/XBase.dll` | VC 单文件运行时（内置 SilentPatch + ASI 加载器） |
| `XBase-III/XBase.dll` | III 单文件运行时（内置 SilentPatch + ASI 加载器） |
| `XBase-SA/XBase.dll` | SA 单文件运行时（内置 ASI 加载器；SilentPatch SA 待接 libFLAC） |
| `XBase-VC/` / `XBase-III/` / `XBase-SA/` | 三游戏直丢包：`XBase.dll` + `XBase\` 目录 + `dinput8.dll` 桩 + README |

共享运行时只出 Release：plugin-sdk 的 `output/lib` 只有 Release 库，Debug 链接会因运行库与迭代器调试级别不匹配失败。

Release 成功后自动 stage：

```text
../XMenu/include/XBase/*.h       相邻宿主存在时同步
../XMenu/lib/XBase*.lib
../III.VC.SA.WebView2/...
example/include/XBase/*.h        示例骨架共用同一份 SDK
example/lib/*.lib
build/bin/Release/XBase/Library/panel/          通用面板前端
build/bin/Release/XBase-VC/                      VC 直丢包
```

同步只在全部 Release 目标通过产物核验后执行，不用旧库顶替缺失库。

## 安装（单文件形态）

把 `XBase-VC/` 内容覆盖进游戏根目录：

```text
<游戏根目录>\
  XBase.dll                 ← 与 gta-vc.exe 同级：唯一的 XBase 运行时（单文件）
  dinput8.dll               ← 自动加载桩：转发 dinput8 + 加载 XBase.dll（ASI 统一由它加载）
  d3d8.dll                  ← VC/III 自带 d3d8to9；勿再叠 Ultimate ASI Loader（双加载器会崩）
  XBase\
    Library\                ← 公用二进制与中央配置
      config.json           ← XBase 库配置（用 XBase Launcher 配置编辑器改，勿手改）
      WebView2Loader.dll
      panel\                ← 通用面板前端
      symbols\              ← 游戏函数符号，供崩溃栈解析
    Asis\                   ← XBase 自带/受控 asi（含 XBaseModLoader.asi），内置加载器加载
    Mods\<mod>\             ← 用户自定义 Mod / asi / 数据，交由 XBaseModLoader(modloader) 加载
```

> ASI 加载职责单一化：**自带 asi 走 `Asis`，自定义 Mod/asi 走 `Mods`**。两套加载链互不重叠，避免同一批 asi 被重复加载导致 modloader 的 `std.asi` 认不出“调用者 ASI”。
>
> 运行时统一为根目录 `XBase.dll`（单文件）；`XBase\Library\XBase{ver}.dll` 已**软弃用**——不再随包产出，仅保留对旧安装的回退读取。
> VC/III 直丢包自带的 `d3d8.dll` 就是 **d3d8to9**（vc/iii 为 d3d8 游戏）；SA 为原生 d3d9，不含此文件。

双击 `gta-vc.exe` 启动即可，不需要注入器。若已有别的东西占用 `dinput8.dll`，需要串联而不是覆盖。

## 目录约定

```text
<游戏根目录>\
  XBase.dll                 ← VC 单文件运行时（注入）
  XBase\
    Library\                ← 公用二进制与中央配置
      XBase.dll             ← 单文件形态（VC）
      XBaseSA.dll / XBaseIII.dll  ← 多文件形态（SA / III）
      config.json           ← 中央库配置（modloader 等；Launcher 编辑器维护）
      WebView2Loader.dll
      panel\                ← 通用面板前端
      symbols\              ← 游戏函数符号，供崩溃栈解析
    Asis\                   ← XBase 自带/受控 asi（含 XBaseModLoader.asi）
    Mods\
      <mod>\                ← 用户自定义 Mod 的 payload、数据、asi（由 modloader 处理）
        package.json
        config.json
    Logs\                   ← 结构化日志
      XBase.log             ← 框架日志（顶层）
      XBase_ASI_Loader.log       ← ASI 加载器日志
      Mods\<mod>\debug.log  ← 模组日志
```

`Library\` 只放公用二进制；`Mods\<mod>\` 放模组自身的一切。日志统一在 `Logs\`：框架日志在顶层，模组日志在 `Logs\Mods\<mod>\`。

`Platform::ModDirectory()` 带建目录副作用，只读路径不要用它。

## 模组接入

单文件 asi 形态的四个导出缺一不可，且必须带 `__declspec(dllexport)`：

```cpp
extern "C" __declspec(dllexport) const char* XBasePayloadBaseName();   // 基名，决定目录名
extern "C" __declspec(dllexport) const char* XBaseModTargetGame();     // "SA" / "VC" / "III"
extern "C" __declspec(dllexport) void XBasePayloadAttach();
extern "C" __declspec(dllexport) void XBasePayloadDetach();
```

不导出基名时 Bootstrap 按 asi 文件名推导，`MyModVC.asi` 会被推成 `MyModVC`，目录名、载荷名、清单校验三处一起错。

premake 写法：

```lua
links { "XBaseModEntry", "XBase" .. upperID, "Plugin" .. upperID }
linkoptions { "/WHOLEARCHIVE:XBaseModEntry.lib" }
```

`/WHOLEARCHIVE` 必需：入口只由系统加载时调用，静态链接器不会因普通符号引用而自动选择含 `DllMain` 的对象文件。

入口库整包拉入，必须自足：`Bootstrap.cpp` 用到的 `Package.cpp` / `Json.cpp` / `Platform.cpp` 由 `ENTRY_SUPPORT_SOURCES` 一起编入。往 `Bootstrap.cpp` 引新 controller 时同步这份清单，否则只链入口库的宿主会 LNK2019。

## 共享运行时与 ABI

单文件形态下进程内只加载一份根 `XBase.dll`，所有模组共用同一套 Hooks、ImGui 上下文、输入键态与配置。契约在 `include/XBase/Abi.h`：

- 唯一导出 `xbaseGetRuntime(uint32 abiVersion)` 返回函数指针表。
- 字段只追加不改，调用方用 `size` 判断新字段是否存在。
- 字符串由调用方提供缓冲区。
- 回调用 `void(*)(void*)` 加 `userData`。

XBase 用 `/MT`，跨模块传 `std::string` / `std::function` / `std::vector` 会因 CRT 堆不匹配崩溃，所以 ABI 只有 C 风格类型。

单文件形态下 `XBase.dll` 本身就是这份运行时，模组 `Bootstrap` 通过 `GetModuleHandleW("XBase.dll")` 复用它，不再去 `Library\` 找 `XBaseVC.dll`。

## 能力矩阵（粗粒度）

与 `src/controllers/Capabilities.cpp` 一致。✅ Supported　◐ Partial　✖ Unsupported

| Capability | SA | VC | III |
| --- | :-: | :-: | :-: |
| Player | ✅ | ◐ | ◐ |
| Ped | ◐ | ◐ | ◐ |
| Vehicle | ✅ | ◐ | ◐ |
| Weapon | ✅ | ◐ | ◐ |
| World | ◐ | ◐ | ◐ |
| Visual | ✅ | ◐ | ◐ |
| Teleport | ✅ | ◐ | ◐ |
| Scene | ◐ | ◐ | ◐ |
| Camera | ✅ | ✖ | ✖ |
| Cheats | ✅ | ◐ | ◐ |
| VehicleEffects | ✅ | ✖ | ✖ |
| BulletAssist | ◐ | ◐ | ◐ |
| Hooks / Ui / WebView / Panel | ✅ | ✅ | ✅ |
| Overlay | ◐ | ◐ | ◐ |

细粒度 `FeatureCapability` 支持级别见线上 [能力矩阵](https://blog.miomoe.cn/docs/xbase)，以 `Capabilities.cpp` 为准。`VehicleEffects` 是 SA 专属，VC/III 不提供。

## 配置一致性

- Release 宿主只能链 Release 库，Debug 链 Debug，禁止混链。
- 禁止混用 x86 / x64，或不同源码版本的头文件与 `.lib`。
- 更新 XBase 后必须重新构建并同步，二者必须同源。

## 排查路径

| 现象 | 优先检查 |
| --- | --- |
| MSB6001「字典中的关键字 HTTPS_PROXY」 | 环境有大小写重复代理变量，构建前 `unset http_proxy https_proxy HTTP_PROXY HTTPS_PROXY` |
| `build\bin\*.lib` 没产出 | 看构建日志哪个目标失败；共享运行时 Release 才有 |
| 单文件形态 asi 没被加载 | 确认根目录有 `dinput8.dll`（加载桩）与 `XBase.dll`；看 `XBase\Logs\XBase_ASI_Loader.log` 的候选数与该 asi 的 `OK / FAIL` 行 |
| 同一个 asi 被加载两次 | 同时存在另一套 ASI 加载器（如 UAL 的 dinput8.dll），移除其一 |
| 启动弹 Failed to detect | 游戏版本不支持，或 asi 放错目录 |
| 弹共享运行时加载失败 | 多文件形态缺 `XBase\Library\XBase{ver}.dll`，重装 XBase |
| 弹 ABI 版本不符 | 模组与本库不同源，一起重建 |
| 数据目录名带版本后缀 | 没导出 `XBasePayloadBaseName`，被按文件名推导 |
| 只链入口库的宿主 LNK2019 | `Bootstrap.cpp` 引了新 controller，补 `ENTRY_SUPPORT_SOURCES` |
| 面板打不开 | `XBase\Library\panel\index.html` 是否存在，机器是否有 WebView2 运行时 |
| 面板打开后短暂空白 | WebView2 是异步创建的；面板会在 ImGui 层显示“XBase WebView2 正在初始化中”，检查 `XBase.log` 是否出现控制器就绪或初始化失败 |
| 多个 ASI 启动只剩进程 | 确认没有第二套 ASI Loader；检查 `XBase_ASI_Loader.log` 是否出现启动 API 触发，加载失败时再逐个隔离 ASI |
| `std.asi: translator.SetupASI failed to identify caller ASI!` 或启动即崩 | `XBaseModLoader.asi` 被放进了 `Library`（放这里必崩）；必须放 `Asis`，并保证 asi 只走一条加载链（自带→Asis，自定义→Mods） |
| VC 下 WebView2 原生面板空白（能交互区却没有画面） | 运行环境是 `d3d8to9` 时原生 HWND 叠层常被交换链盖住、DWM 不合成；XBase 自动回退抓帧回显。要原生网页请在真 d3d9 代理（如 RTX Remix）环境运行 |
| 打开面板先闪旧样式 / 需等一会才正常 | WebView2 冷启动首帧未按面板尺寸重排；XBase 打开时丢弃旧帧并强制重抓，通常很快恢复 |

日志统一在 `XBase\Logs\`：框架日志为 `XBase.log`，模组日志在 `XBase\Logs\Mods\<模组名>\debug.log`，ASI 加载器日志为 `XBase\Logs\XBase_ASI_Loader.log`，启动崩溃排查日志为 `XBase\Logs\XBase_Boot.log`。`Log::InitForMod(name, filePath)` 传 `filePath` 可自定义输出文件；`Platform::ModLogDirectory(name)` 返回该模组日志目录。

## 配置（`XBase\Library\config.json`）

统一库配置，目标是用它替代逐项修改 `XBase\Mods\.data`。首次部署由构建投放模板，**请使用 XBase Launcher 配置编辑器修改，不要直接手改**（避免被覆盖）。

```json
{
  "schema": "xbase-library-config/v1",
  "asiLoader": { "loadLibraryAsis": true, "extraSearchPaths": [] },
  "modloader": {
    "enabled": true,
    "modsRoot": "XBase\\Mods",
    "dataRoot": "XBase\\Mods\\.data",
    "profile": "Default",
    "priorityLimit": 100,
    "ignoreMods": ["_ignore"],
    "includeMods": [],
    "plugins": {
      "std.asi": true, "std.data": true, "std.stream": true,
      "std.text": true, "std.txd": true
    }
  }
}
```

- `modloader.enabled=false`：整组 modloader 插件不加载（用于排除 mod 冲突、排查启动问题）。
- `modloader.plugins.<name>`：按插件名开关，含 mod 自带的前置组件（如 `std.asi`/`std.data`），`false` 即跳过该 dll 插件。
- 界面 / 窗口模式 / 热键等**属于各模组自身配置**（如 XMenu 的 `config.json`），不放进库配置。
- 现状：`modloader.enabled` 与 `modloader.plugins.*` 已生效；`profile / priorityLimit / ignoreMods / includeMods` 暂仍从 `XBase\Mods\modloader.ini` 读取（后续接入中央配置）。

## 开源引用与致谢

本项目站在这些开源项目之上（致敬原作者，遵循各自许可证）：

| 项目 | 用途 |
| --- | --- |
| [kiero](https://github.com/Rebzzel/kiero) | D3D9 vtable 挂钩辅助 |
| [MinHook](https://github.com/TsudaKageyu/minhook) | x86 inline hook 引擎 |
| [Dear ImGui](https://github.com/ocornut/imgui) | 即时渲染原生界面 |
| [Microsoft WebView2](https://learn.microsoft.com/microsoft-edge/webview2/) | 网页 UI 运行容器 |
| [plugin-sdk](https://github.com/DK22Pac/plugin-sdk) | GTA SA/VC/III 插件开发 SDK |
| [ModLoader](https://github.com/thelink2012/modloader) | `XBaseModLoader.asi` 基础（含 injector / cereal / boost 等依赖） |
| [injector](https://github.com/thelink2012/injector) | 运行期打补丁 |
| [stb_image](https://github.com/nothings/stb) | 图像解码（抓帧回显纹理） |
| [SilentPatch](https://github.com/CookiePLMonster/SilentPatch) | VC/III 兼容补丁（SA 待接 libFLAC） |
| [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) | 加载时机兼容参考 |
| [d3d8to9](https://github.com/crosire/d3d8to9) | VC 的 d3d8→d3d9 转换（运行环境） |
| [Premake 5](https://premake.github.io/) | 构建工程生成 |

如有遗漏或需调整署名，以各依赖仓库的 LICENSE 为准。

## 文档

完整 API 说明在线上 https://blog.miomoe.cn/docs/xbase ，本地不保留文档副本。
