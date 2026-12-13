# redist（构建随包二进制）

此目录存放随直丢包一起分发的第三方二进制。`Build.bat` 在组装 VC / III 直丢包时会把对应文件投到包内。

## d3d8to9.dll

- 用途：把 GTA VC / III 的 Direct3D 8 调用转换为 Direct3D 9。构建时会以 **`d3d8.dll`** 的名字投放到 VC / III 直丢包根目录。
- 因此本包的 `d3d8.dll` **就是 d3d8to9**。请勿再在 `d3d8.dll` 位置叠加 Ultimate ASI Loader——XBase 已通过 `dinput8.dll` 加载桩统一加载 ASI，双加载器会导致 modloader 的 `std.asi` 报 `failed to identify caller ASI` 并崩溃。
- SA 是原生 d3d9，不使用此文件。
- 来源/许可：d3d8to9（crosire / ReShade 系），遵循其原始许可。本仓库仅为 VC/III 运行环境随包分发。
- 如需更新：用新版 `d3d8to9.dll` 覆盖本文件即可，构建脚本按文件名自动投放。
