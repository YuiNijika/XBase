# XBase

> GTA SA / VC / III 的底层能力库与单文件运行时。上层模组只通过 `include/XBase` 的公共头调用它，不碰 plugin-sdk、ImGui、D3D 或裸地址。

当前版本：`v26.12.25`（`VersionTriple{26, 12, 25}`，编码 `26<<16 | 12<<8 | 25`）。当前 C ABI 版本：`XBASE_ABI_VERSION = 6`。

## 边界

```mermaid
flowchart LR
  MOD[XMenu / 各模组] --> API[XBase 公共头 include/XBase]
  API --> CORE[XBase Core / 领域状态机]
  CORE --> BE[SA / VC / III backend]
  BE --> LOW[plugin-sdk / Hook / RW / D3D / Win32]
```

- 公共头：`include/XBase/*.h`，`XBase.h` 聚合全部头（VI 独立头单独包含）。
- 私有实现：`src/controllers/`、`src/backends/`、`src/loader/`、`src/logging/`。
- 宿主只能 include `include/XBase`，不得引用 `XBase/src`、plugin-sdk、ImGui、D3D 或裸地址。
- `XBaseSA` / `XBaseVC` / `XBaseIII` 按游戏版本分别链接，禁止交叉使用。
- 模组业务编排、界面文案与玩法状态归各模组自身，不属于 XBase。

## 交付形态

| 形态 | 产物 | 用途 |
| --- | --- | --- |
| 版本静态库 | `XBaseSA.lib` / `XBaseVC.lib` / `XBaseIII.lib` | 宿主直接静态链接（如 XMenu） |
| 单文件运行时 | `<游戏根目录>\XBase.dll`（每游戏一份） | 进程内唯一运行时，内置 ASI 加载器与 SilentPatch（VC/III），导出 `xbaseGetRuntime` |
| 代理加载桩 | `dinput8.dll`（VC/III）/ `vorbisFile.dll`（SA） | 转发系统/原版 DLL 导出并在启动早期拉起根目录 `XBase.dll`（**推荐主形态**） |
| 兼容运行时 | `compat/XBase.asi`（与 `XBase.dll` 完全同一份二进制） | 部分环境依赖冲突导致根 `XBase.dll` 不便加载时，交给外部 ASI Loader（如 UAL）当 `.asi` 加载的**兼容备选** |
| 入口静态库 | `XBaseBootstrap.lib` / `XBasePayloadEntry.lib` / `XBaseModEntry.lib` | loader asi、两段式 payload dll、单文件 asi 的入口 |

入口静态库已自足：清单校验、路径与编码转换、原生启动日志和异常钩子所需源码全部在 `ENTRY_SUPPORT_SOURCES` 中，只链 `XBaseBootstrap.lib` 的宿主不需要再链 `XBaseSA.lib`。已废弃的 `XBaseRuntimeEntry.lib`、`src/main.cpp`、`src/controllers/CoreStub.cpp` 与独立 viewer 工程不再存在。

### 兼容加载形态：`XBase.asi`（外部 ASI Loader 加载）

`.asi` 本质就是 PE DLL，因此构建把 `XBase.dll` 原样另存一份 `XBase.asi` 放在直丢包的 `compat/` 子目录（同时也在 `build/bin/Release/Runtime/<TAG>/XBase.asi`），不在根目录直接混放，避免外部加载器把两份运行时都拉起来。

- 适用场景：游戏环境已有 UAL 等外部 ASI Loader（如 `dinput8.dll` 是 UAL）或因依赖问题根目录 `XBase.dll` 不方便直接用代理桩拉起时。
- 用法：把 `compat\XBase.asi` 复制到外部加载器会扫描的目录（如 `plugins\XBase.asi` 或 `scripts\XBase.asi`），保留 `XBase\` 目录及 `Library\` 文件；**不要同时加载根 `XBase.dll` 和 `XBase.asi`**（用外部加载器模式时移除/改名根 `XBase.dll` 并避免代理桩 `dinput8.dll` 顶掉外部加载器）。
- 复用保护：`Bootstrap` 的 `EnsureRuntime` 先通过 Toolhelp 快照在所有已加载模块中查找 `xbaseGetRuntime` 导出，命中（无论是 `XBase.dll` 还是 `plugins\XBase.asi`）就直接复用该模块，绝不二次 `LoadLibrary` 另一份运行时。
- 分工：检测到外部 ASI Loader（`global.ini`、`dinput8.ini`、`d3d8.ini`、`scripts|plugins\global.ini`、已加载 UAL 代理的 `FileDescription` 或已知 loader asi）时，根目录、`scripts`、`plugins` 等外部目录交给外部加载器扫描；内置轻量 AsiLoader 延迟 2 秒启动（等外部 UAL / ModLoader 完成首轮加载），只负责 `XBase\Asis` 与（外部 ModLoader 存在时的）`XBase\Mods`，并按 `.asi` 文件名跳过已被加载的模组。外部已有 `modloader.asi` 时内置 `XBaseModLoader.asi` 让位不加载，避免两套 `std.asi` 交叉识别。内置 SilentPatch 在外部目录（含 `modloader\` 递归目录）存在 SilentPatch 或进程已加载 SilentPatch 模块时自动让位。模组侧 `Bootstrap` 找不到已加载运行时时按自身目录 → `plugins` → `scripts` → 根目录顺序从磁盘按需加载 `XBase.asi`，加载顺序无关。想强制使用 XBase 自包含全套加载，可放 `XBase_no_external_asiloader.txt` 逃生开关。外部 UAL 不存在时默认走启动 API 触发器由内置加载器全量扫描。

### 单文件运行时与 ASI 加载

- VC / III：`XBase.dll` + `dinput8.dll` 代理桩 + `d3d8.dll`（随包 `d3d8to9`）。内置 SilentPatch（外部已放 SilentPatch asi 时自动停用内置实现）。
- SA：`XBase.dll` + `vorbisFile.dll` 代理桩（原版改名为 `vorbisHooked.dll`），内置 ASI 加载器，未内置 SilentPatch。若 `vorbisHooked.dll` 缺失或导出解析失败，`ov_*` thunk 跳到返回 0 的安全桩而不是空地址，避免安装错误直接触发 AV。
- 加载时机：入口阶段给游戏 EXE 的 kernel32 导入项安装启动触发器（`GetStartupInfoA/W`、`GetModuleHandleA/W`、`GetProcAddress`），游戏线程首次触发后恢复原导入表并加载 ASI；触发器不可用时回退 worker 线程加载。
- 内置扫描顺序（先子目录、后本目录）：
  1. `XBase.dll` 所在目录（不递归）
  2. `<游戏根目录>\`（不递归）
  3. `scripts\`（递归，跳过 junction/symlink）
  4. `plugins\`（递归，跳过 junction/symlink）
  5. `XBase\Asis\`（递归）
- 无外部 ModLoader 时，`XBase\Mods\` 由 `XBase\Asis\XBaseModLoader.asi` 交给内置 ModLoader 统一加载（内置扫描器不重复扫 `Mods`）。`XBaseModLoader.asi` 必须留在 `Asis`（放 `Library` 会导致 `std.asi` 找不到调用者 ASI 而崩溃）。外部 ModLoader 存在时，内置 `XBaseModLoader` 让位，`XBase\Mods` 下的 `.asi` 改由内置轻量 AsiLoader 直接加载。
- 只认 `.asi` 扩展名（大小写不敏感）；无外部加载器时按全路径去重，外部加载器模式下额外按 `.asi` 文件名跨模块去重（`GetModuleHandleW` + Toolhelp 快照比对 `me.szModule`，命中记 `SKIP(duplicate-name)`）。加载期间临时切换当前目录到 asi 目录并在结束后恢复；单个 asi 加载失败只记日志并继续后续模组，抑制系统「损坏映像」弹窗。

### 与第三方加载器/补丁共存

| 外部组件 | XBase 行为 | 逃生开关（放 `<游戏根目录>\`） |
| --- | --- | --- |
| 外部 ASI Loader（见上文 UAL ini / 代理 FileDescription / loader asi 判定），无外部 ModLoader | 外部目录交给 UAL；内置 AsiLoader 延迟 2 秒只加载 `XBase\Asis`（含内置 `XBaseModLoader` 接管 `XBase\Mods`），跳过外部目录 | 建空文件 `XBase_no_external_asiloader.txt` 强制回到 XBase 自包含内置全量加载 |
| 外部 ASI Loader + 外部 ModLoader（如 `scripts\modloader.asi`） | 外部目录交给外部环境；内置 `XBaseModLoader.asi` 从候选中剔除不加载，内置 AsiLoader 延迟 2 秒只加载 `XBase\Asis`（剔除 ModLoader 后）与 `XBase\Mods` 下的 `.asi`，杜绝双 `std.asi` 冲突且 XBase 目录内模组不丢 | 同上 |
| 外部 SilentPatch asi（含 `modloader\` 递归目录）或已加载的 SilentPatch 模块 | 跳过内置 SilentPatch，避免重复打补丁触发 `0xC0000409` 栈破坏 | 建空文件 `XBase_no_silentpatch.txt` 只关闭内置 SilentPatch |
| 已加载过的 asi | 同全路径命中记 `SKIP(loaded)`；外部模式下同名文件命中也记 `SKIP(duplicate-name)`，不重复初始化 | — |

## 前置条件

- Windows x86 工具链，Visual Studio C++ Desktop Development。
- Premake 5：优先 `tools/premake5.exe`。
- plugin-sdk：设置 `PLUGIN_SDK_DIR`，或在相邻目录提供 `../plugin-sdk`。
- 工程固定 C++20、Win32 / x86、静态运行库 `/MT`、MBCS；`Build.bat` 通过单次 MSBuild `/m:4` 按工程并行构建（不开编译器内 `/MP`，避免 `.c`/`.cpp` 混编触发 D8040）。

## 构建

```bat
Build.bat Release --no-pause
```

批处理必须保持 CRLF 行尾，`.bat` 内注释与标签保持 ASCII（避免 CP936 下多字节注释被拆行后误执行命令片段）。

| 参数 | 说明 |
| --- | --- |
| `Release` / `Debug` | 构建配置，默认 Release |
| `--toolset v143` | 覆盖平台工具集，默认 `v145` |
| `--no-pause` | 结束不暂停 |

| 构建输出 | 说明 |
| --- | --- |
| `build/bin/Release/*.lib` | 6 个静态库/入口库 |
| `build/bin/Release/Runtime/{SA,VC,III}/XBase.dll` | 单文件运行时中间输出（三版本目录对称） |
| `build/bin/Release/Runtime/SA/vorbisFile.dll` | SA `vorbisFile` 代理桩 |
| `build/bin/Release/Runtime/Shim/dinput8.dll` | VC/III `dinput8` 代理桩 |
| `build/bin/Release/XBase-SA/`、`XBase-VC/`、`XBase-III/` | 组装完成的直丢包，内容直接覆盖对应游戏根目录 |

单文件运行时只出 Release：plugin-sdk 的 `output/lib` 只有 Release 库。Release 通过后自动 stage 公共头与 `.lib` 到 `../XMenu`、`../III.VC.SA.WebView2`（存在时）与 `example/`，同时生成 `.sym` 符号包并从 `panel/dist` 打包面板前端。

## 安装布局（以 VC 为例）

```text
<游戏根目录>\
  XBase.dll                 ← 单文件运行时（SA/III 同理放各自根目录）
  dinput8.dll               ← dinput8 代理桩（SA 对应为 vorbisFile.dll）
  d3d8.dll                  ← d3d8to9（仅 VC/III）
  XBase\
    Library\
      config.json           ← 库级中央配置模板（modloader 开关）
      WebView2Loader.dll
      panel\                ← 通用面板前端
      symbols\              ← 游戏函数符号包
    Asis\                   ← 自带 asi（含 XBaseModLoader.asi）
    Mods\<mod>\             ← 模组目录（ModLoader 接管），放配置、package.json、资源
    Logs\                   ← 统一日志目录（见下节）
```

## 全局日志与崩溃记录

日志根目录统一为 `<游戏根目录>\XBase\Logs\`：

| 文件 | 写入方 | 内容 | 轮转/保留策略 |
| --- | --- | --- | --- |
| `Boot.log` | shim、`BootLog`/`NativeLog`、Bootstrap、AsiLoader、异常钩子 | 启动早期到模组加载全链路（带毫秒时间戳与来源 tag），正常 `ExitProcess` 退出码 | 永不截断清空；单次进程首写时若超过 8 MB 滚动为 `Boot.previous.log` |
| `XBase.log` | `Log::Init()` / 框架运行时默认通道 | 框架运行时主日志（UTF-8 BOM，`[YYYY-MM-DD HH:MM:SS] [LEVEL] ...`） | 每进程首次打开时把旧文件改名为 `XBase.previous.log` 再新建，保留上次会话尾部 |
| `Mods\<mod>\debug.log` | `Log::InitForMod("<mod>")` | 模组独立日志 | 首次打开时改名为 `debug.previous.log` |
| `Crash.log` | 崩溃钩子保底直写 | 致命异常码、故障地址、出错模块、EBP 帧链 + 栈扫描帧、符号名、minidump 路径 | 纯追加，跨多次崩溃累积，不覆盖 |
| `Crash\crash_<时间>_<pid>.dmp` | `dbghelp!MiniDumpWriteDump` | minidump 转储文件 | 每次崩溃独立新文件，SEH 保护写失败不影响文本栈 |
| `session-<exe名>.state` | 会话跟踪 | 当前 `<pid> running` / `<pid> clean` | 下次启动若旧 pid 进程已不存在且状态仍是 `running`，在 `Boot.log` 记异常退出告警（多开时旧进程仍存活不误报） |

日志链路契约：

- 未显式调用 `Log::Init*` 就写 `Log::Info` 时会自动打开框架 `XBase.log`，初始化早期日志不丢弃。
- 文件写入使用未缓冲 `CreateFileW(FILE_APPEND_DATA)` + `WriteFile` 直达内核，不依赖 `ofstream` flush；崩溃路径零 `std::mutex`、零堆分配、零流对象，符号表在 `Install()` 时预加载进固定静态数组，崩溃时只做内存二分查找。
- 崩溃捕获分两层防误报：首次机会 VEH 只抓不可恢复致命异常（`0xC0000409` fastfail、`0xC0000374` 堆破坏、`EXCEPTION_NONCONTINUABLE`，且排除栈 guard page 正常增长），普通可恢复异常交给 UEF——只有真正未被任何 `__try/__except` 接住的异常才由 UEF 记录 `FATAL`（避免 ModLoader 等插件 SEH 保护下的内存探测误报成崩溃）；UEF 链式调用前任，`std::terminate` / `SIGABRT` 也会记录。`XBase.dll` 与静态链接的 `NativeLog` 副本通过命名共享内存跨模块去重，一次崩溃只写一段 `Crash.log` 和一个 `.dmp`，会话分隔头也只写一次。
- 正常关闭由 MinHook 钩 `kernel32`/`kernelbase` 的 `ExitProcess` 记录一次退出码并写 `clean` 状态（若本进程已记录过 `FATAL` 崩溃，则状态保持 `crash` 不被覆盖）；只记录日志与状态文件、不在退出钩子里析构游戏对象。
- 模组 `Log::Shutdown()` 只关闭当前模块默认日志通道，**不会**卸载进程级崩溃钩子；`XBase.dll` 被显式 `FreeLibrary`（非进程退出）时自动摘除本模块安装的 VEH/UEF/ExitProcess 钩子，杜绝悬空函数指针。
- `Error` 默认附带最多 32 帧符号化调用栈（可用 `SetStackTraceEnabled(false)` 关闭）；`Trace` / `ErrorWithTrace` 始终带栈；`ResolveAddress` 依次尝试 PDB → `.sym` → PE 导出 → 序言扫描 → 段/模块偏移。

## 多模组隔离与 ABI 兼容

共享运行时（`XBase.dll`）对通过 `Abi.h` 函数表接入的多个 mod 按**调用方 asi 模块（HMODULE）**隔离：

| ABI 接口组 | 隔离行为 |
| --- | --- |
| `logInitForMod` / `logInitForModWithPath` / `logWrite` / `logShutdown` | 每个 asi 绑定各自的日志文件；`logShutdown` 只关闭本模块绑定，其他模组与崩溃日志不受影响 |
| `configInitForMod` / `configGet*` / `configSet*` / `configSave` | 每个 asi 读写各自 `Mods\<名>\config.json` 对应的配置 Store，互不覆盖内存树 |
| `hostInstall` / `hostShutdown` | `hostShutdown` 只移除本模块注册的回调，不再清空其他模组的订阅 |

C++ 命名空间的 `Config` / `Log` 在多 Store / 多通道模型下同样保留原有函数签名：同一模块内 `InitForMod` 后调用的 `Get*`/`Write` 落到该模块当前绑定对象。配置与文本写入统一走 `Platform::WriteTextFile`（先写 `.tmp` 再原子替换），避免写到一半崩溃损坏 JSON。

### ABI 向下/向上兼容

- `XBaseRuntime` 字段只追加、不重排、不改类型；`XBASE_ABI_VERSION` 当前为 `6`，与已发布 v6 运行时二进制兼容。
- `xbaseGetRuntime(abiVersion)`：只拒绝 `abiVersion == 0 || abiVersion > XBASE_ABI_VERSION`。
- 判断新字段用 `table->size` 或 `XBASE_ABI_PANEL_OFFSET` / `XBASE_ABI_PLUGINS_OFFSET` 等偏移宏，不只看 `abiVersion`。
- `Bootstrap` 加载运行时只要求 `table->abiVersion >= 1 && table->size >= XBASE_ABI_V1_SIZE`（新宏）且 `acquire` 非空；若老运行时拒绝新 `abiVersion` 请求，`Bootstrap` 自动回退以 `getRuntime(1)` 取表，因此新 mod 只要不用高版本字段即可接旧运行时。
- `Bootstrap` 查找运行时顺序：进程内已加载 `XBase.dll` → `<游戏根目录>\XBase.dll` → 旧安装回退 `<游戏根目录>\XBase\Library\XBase{SA,VC,III}.dll`（仅兼容读取，不再产出）。`acquire` 与显式卸载时的 `release` 成对调用。
- 进程退出阶段（`DLL_PROCESS_DETACH` 且 `reserved != nullptr`）不回调业务 `Detach`、不逆序 `FreeLibrary` 其他模组，资源由 OS 回收；显式 `FreeLibrary`（`reserved == nullptr`）才走有序卸载。

## 模组接入

单文件 asi 需导出以下符号（必须带 `__declspec(dllexport)`）：

```cpp
extern "C" __declspec(dllexport) const char* XBasePayloadBaseName();   // 基名，决定 Mods 目录与清单名
extern "C" __declspec(dllexport) const char* XBaseModTargetGame();     // 可选："SA" / "VC" / "III"
extern "C" __declspec(dllexport) void XBasePayloadAttach();
extern "C" __declspec(dllexport) void XBasePayloadDetach();
```

未导出 `XBasePayloadBaseName()` 时按 asi 文件名推导，并自动剥离 `SA` / `VC` / `III` 后缀（如 `MyModVC.asi` 推得 `MyMod`）。

premake 写法：

```lua
links { "XBaseModEntry", "XBase" .. upperID, "Plugin" .. upperID }
linkoptions { "/WHOLEARCHIVE:XBaseModEntry.lib" }
```

`XBaseCore` 三版本统一用 `Player::IsAvailable()` 判定 `IsWorldReady()`，`Core.h` 不再暴露内部 `s_gameInitialized` 变量。`Platform::Mod*` 为正式路径接口，`Runtime*` 为等价兼容别名。

## 配置一致性

- Release 宿主只链 Release 库，Debug 链 Debug；x86/x64 与头文件、`.lib` 必须同源。
- 修改公共 API 后先构建 XBase（自动 stage 到宿主），再重建宿主。

## 排查路径

| 现象 | 优先检查 |
| --- | --- |
| MSB6001「字典中的关键字 HTTPS_PROXY」 | 构建前清空大小写重复的代理变量（`$env:http_proxy=''` 等） |
| 游戏起不来 / 黑屏 | 看 `XBase\Logs\Boot.log` 最后一条：定位卡在 `shim` → `SilentPatch` → `asiloader TRY` 哪一步；`Boot.log` 或 `Crash.log` 有 `FATAL` 段与 `Crash\*.dmp` 则直接定位崩溃地址 |
| 启动后立刻报错弹窗 | 看 `Boot.log` 中 `[bootstrap]` 行（`DetectGame` 失败、`XBase.dll` 缺失或 payload 路径不存在） |
| 上次崩溃原因不明 | 查 `XBase\Logs\Crash.log` 追加段、`XBase\Logs\Crash\` 的 `.dmp`、`Boot.log` 是否缺 `clean exit via ExitProcess`、是否有 `previous session ended abnormally` |
| 外部模式下 ASI 没按预期加载 | 查 `Boot.log`（tag `asiloader`）：外部目录的 asi 由外部 UAL / 外部 ModLoader 负责；`XBase\Asis` 与 `XBase\Mods` 由内置延迟 worker 负责，若看到 `SKIP(duplicate-name)` 表示同名 asi 已被外部加载；要切回内置自包含全量加载可放 `XBase_no_external_asiloader.txt` |
| `std.asi: translator.SetupASI failed to identify caller ASI!` | 外部 ModLoader 遇到不在其 `asiList` 的调用者：确认没有同时加载内置 `XBaseModLoader.asi`（外部 `modloader.asi` 存在时 XBase 会自动让位），新版内置 ModLoader 已改为未识别调用者直接透传并只记一次 Warning |
| SA 没声音（不崩） | 检查原 `vorbisFile.dll` 是否已改名为 `vorbisHooked.dll`；`Boot.log` 会记 `vorbisHooked.dll load FAILED` |
| 只链 `XBaseBootstrap.lib` LNK2019 | 若在 `Bootstrap.cpp` 引新 `.cpp` 依赖，需同步 premake 的 `ENTRY_SUPPORT_SOURCES` |

## 配置（`XBase\Library\config.json`）

库级中央配置，首次部署由构建投放模板（schema `xbase-library-config/v1`），手工编辑 `config.json` 维护。`modloader.enabled` 与 `modloader.plugins.<name>` 已生效；界面、窗口模式与热键属于各模组自身 `Mods\<mod>\config.json`。

运行时域所有权约定：`table->acquire()` 首次启动时默认只在共享运行时内启用 `Panel` 与 `WebView` 两个域（`Host` 回调分发照常运行）。游戏玩法域（Player / Ped / Vehicle / Bounce 等）由宿主模组自己链接的 `XBase::Core` 负责，避免共享运行时与静态库各打一份 `plugin::Events` 钩子（例如 `Bounce` 的 `vehicleRenderEvent` / `pedRenderEvent`）造成嵌套 trampoline 栈损坏。`Bounce` 领域本身也改为按需挂钩：仅当 `enabled` / `otherVehicles` / `people` 任一为 `true` 时才订阅渲染/析构事件并打 hook，全部关闭或 `Shutdown` 时自动解挂并恢复帧矩阵。

## 当前范围说明

- 本仓库不含 `launcher/`（旧 Launcher 源码仅保留在归档分支 `v26.12.25` 与同级目录 `XBase_v26.12.25`）。
- 不含 JS/TS 插件引擎（QuickJS、`src/plugins/`、插件模板与示例均已移除）。`Abi.h` 中 `XBaseHostServices` 与 `setHostServices` / `clearHostServices` 宿主服务桥保留；`XBaseRuntime` 中其余 `plugins*` 槽位保留原偏移但指向安全桩（`pluginsRender` 无操作，`pluginsListJson` 返回空 `plugins` 数组，`pluginsStatusJson` 返回 `{}`，`pluginsReload` / `pluginsSetEnabled` / `pluginsOpenLog` 返回 0），旧 ABI 调用方即使不判空调用也不会崩。

## 开源引用与致谢

| 项目 | 用途 |
| --- | --- |
| [kiero](https://github.com/Rebzzel/kiero) | D3D vtable 挂钩辅助 |
| [MinHook](https://github.com/TsudaKageyu/minhook) | x86 inline hook 引擎（含 `ExitProcess` 正常退出日志钩子） |
| [Dear ImGui](https://github.com/ocornut/imgui) | 即时渲染原生界面 |
| [Microsoft WebView2](https://learn.microsoft.com/microsoft-edge/webview2/) | 网页 UI 运行容器 |
| [plugin-sdk](https://github.com/DK22Pac/plugin-sdk) | GTA SA/VC/III 插件开发 SDK |
| [ModLoader](https://github.com/thelink2012/modloader) | `XBaseModLoader.asi` 基础 |
| [injector](https://github.com/thelink2012/injector) | 运行期打补丁 |
| [SilentPatch](https://github.com/CookiePLMonster/SilentPatch) | VC/III 内置兼容补丁 |
| [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) | 加载时机兼容参考 |
| [d3d8to9](https://github.com/crosire/d3d8to9) | VC/III 的 d3d8→d3d9 转换 |
| [Premake 5](https://premake.github.io/) | 构建工程生成 |

## 文档

线上文档：https://blog.miomoe.cn/docs/xbase （唯一真源，本地不维护 `Docs/` 副本）。
