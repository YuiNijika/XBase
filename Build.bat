@echo off
setlocal EnableDelayedExpansion
pushd "%~dp0"

set "CONFIG=Release"
set "NO_PAUSE="
if not defined PLATFORM_TOOLSET set "PLATFORM_TOOLSET=v145"

:parse_args
if "%~1"=="" goto args_done
if /i "%~1"=="Debug" (
    set "CONFIG=Debug"
    shift
    goto parse_args
)
if /i "%~1"=="Release" (
    set "CONFIG=Release"
    shift
    goto parse_args
)
if /i "%~1"=="--no-pause" (
    set "NO_PAUSE=1"
    shift
    goto parse_args
)
if /i "%~1"=="--toolset" goto parse_toolset
echo [Error] Unknown argument: %~1
echo Usage: Build.bat [Debug^|Release] [--toolset v145] [--no-pause]
goto fail

:parse_toolset
shift
if "%~1"=="" (
    echo [Error] --toolset requires a value, e.g. v145 / v143
    goto fail
)
set "TOOLSET_VALUE=%~1"
if /i "%TOOLSET_VALUE:~0,1%" NEQ "v" (
    echo [Error] Invalid platform toolset: %TOOLSET_VALUE%
    echo [Error] Expected a value such as v145 or v143.
    goto fail
)
for /f "delims=0123456789" %%C in ("%TOOLSET_VALUE:~1%") do (
    echo [Error] Invalid platform toolset: %TOOLSET_VALUE%
    echo [Error] Expected a value such as v145 or v143.
    goto fail
)
if "%TOOLSET_VALUE:~1%"=="" (
    echo [Error] Invalid platform toolset: %TOOLSET_VALUE%
    goto fail
)
set "PLATFORM_TOOLSET=%TOOLSET_VALUE%"
shift
goto parse_args

:args_done
if not defined PLATFORM_TOOLSET (
    echo [Error] PlatformToolset is empty.
    goto fail
)

echo ==========================================
echo    XBase Builder
echo ==========================================
echo Configuration: %CONFIG%
echo Platform: Win32
echo PlatformToolset: %PLATFORM_TOOLSET%
echo.

call :find_premake
if not defined PREMAKE_EXE (
    echo [Error] premake5 executable not found.
    goto fail
)

call :detect_plugin_sdk
if not defined PLUGIN_SDK_DIR (
    echo [Error] PLUGIN_SDK_DIR is required for all XBase targets.
    goto fail
)

call :find_msbuild
if not defined MSBUILD_EXE (
    echo [Error] MSBuild.exe not found.
    goto fail
)
call :build_plugin_sdk
if errorlevel 1 goto fail

if not exist "build" mkdir "build"

echo Removing stale generated project files...
del /Q "build\*.sln" "build\*.vcxproj" "build\*.vcxproj.filters" "build\*.vcxproj.user" >nul 2>nul

echo Generating Visual Studio 2022 project files...
"!PREMAKE_EXE!" vs2022
if errorlevel 1 (
    echo [Error] Project generation failed.
    goto fail
)

if not exist "build\XBase.sln" (
    echo [Error] build\XBase.sln not found.
    goto fail
)
for %%T in (XBaseBootstrap XBasePayloadEntry XBaseModEntry XBaseSA XBaseVC XBaseIII XBaseDInputShim XBaseVorbisShim) do (
    if not exist "build\%%T.vcxproj" (
        echo [Error] build\%%T.vcxproj was not generated.
        goto fail
    )
)

call :find_msbuild
if not defined MSBUILD_EXE (
    echo [Error] MSBuild.exe not found.
    goto fail
)

echo.
echo Using premake: !PREMAKE_EXE!
echo Using MSBuild: !MSBUILD_EXE!

"!MSBUILD_EXE!" "build\XBase.sln" /m /t:XBaseBootstrap /p:Configuration=%CONFIG% /p:Platform=Win32 /p:PlatformToolset=%PLATFORM_TOOLSET% /verbosity:minimal
if errorlevel 1 (
    echo.
    echo [Error] XBaseBootstrap build failed.
    goto fail
)

"!MSBUILD_EXE!" "build\XBase.sln" /m /t:XBasePayloadEntry /p:Configuration=%CONFIG% /p:Platform=Win32 /p:PlatformToolset=%PLATFORM_TOOLSET% /verbosity:minimal
if errorlevel 1 (
    echo.
    echo [Error] XBasePayloadEntry build failed.
    goto fail
)

rem [已移除] XBaseRuntimeEntry（多文件共享运行时形态废弃，不再构建）

"!MSBUILD_EXE!" "build\XBase.sln" /m /t:XBaseModEntry /p:Configuration=%CONFIG% /p:Platform=Win32 /p:PlatformToolset=%PLATFORM_TOOLSET% /verbosity:minimal
if errorlevel 1 (
    echo.
    echo [Error] XBaseModEntry build failed.
    goto fail
)

"!MSBUILD_EXE!" "build\XBase.sln" /m /t:XBaseSA /p:Configuration=%CONFIG% /p:Platform=Win32 /p:PlatformToolset=%PLATFORM_TOOLSET% /verbosity:minimal
if errorlevel 1 (
    echo.
    echo [Error] XBaseSA build failed.
    goto fail
)

"!MSBUILD_EXE!" "build\XBase.sln" /m /t:XBaseVC /p:Configuration=%CONFIG% /p:Platform=Win32 /p:PlatformToolset=%PLATFORM_TOOLSET% /verbosity:minimal
if errorlevel 1 (
    echo.
    echo [Error] XBaseVC build failed.
    goto fail
)

"!MSBUILD_EXE!" "build\XBase.sln" /m /t:XBaseIII /p:Configuration=%CONFIG% /p:Platform=Win32 /p:PlatformToolset=%PLATFORM_TOOLSET% /verbosity:minimal
if errorlevel 1 (
    echo.
    echo [Error] XBaseIII build failed.
    goto fail
)

for %%T in (XBaseBootstrap XBasePayloadEntry XBaseModEntry XBaseSA XBaseVC XBaseIII) do (
    if not exist "build\bin\%CONFIG%\%%T.lib" (
        echo [Error] build\bin\%CONFIG%\%%T.lib was not produced.
        goto fail
    )
)

if /i "%CONFIG%"=="Release" (
    rem 共享运行时只出 Release：plugin-sdk 的 output/lib 只有 Release 库，
    rem Debug 链接会因运行库与迭代器调试级别不匹配而失败
    "!MSBUILD_EXE!" "build\XBase.sln" /m /t:XBaseRuntimeSA /p:Configuration=%CONFIG% /p:Platform=Win32 /p:PlatformToolset=%PLATFORM_TOOLSET% /verbosity:minimal
    if errorlevel 1 (
        echo.
        echo [Error] XBaseRuntimeSA build failed.
        goto fail
    )

    "!MSBUILD_EXE!" "build\XBase.sln" /m /t:XBaseRuntimeVC /p:Configuration=%CONFIG% /p:Platform=Win32 /p:PlatformToolset=%PLATFORM_TOOLSET% /verbosity:minimal
    if errorlevel 1 (
        echo.
        echo [Error] XBaseRuntimeVC build failed.
        goto fail
    )

    "!MSBUILD_EXE!" "build\XBase.sln" /m /t:XBaseRuntimeIII /p:Configuration=%CONFIG% /p:Platform=Win32 /p:PlatformToolset=%PLATFORM_TOOLSET% /verbosity:minimal
    if errorlevel 1 (
        echo.
        echo [Error] XBaseRuntimeIII build failed.
        goto fail
    )

    "!MSBUILD_EXE!" "build\XBase.sln" /m /t:XBaseDInputShim /p:Configuration=%CONFIG% /p:Platform=Win32 /p:PlatformToolset=%PLATFORM_TOOLSET% /verbosity:minimal
    if errorlevel 1 (
        echo.
        echo [Error] XBaseDInputShim build failed.
        goto fail
    )

    "!MSBUILD_EXE!" "build\XBase.sln" /m /t:XBaseVorbisShim /p:Configuration=%CONFIG% /p:Platform=Win32 /p:PlatformToolset=%PLATFORM_TOOLSET% /verbosity:minimal
    if errorlevel 1 (
        echo.
        echo [Error] XBaseVorbisShim build failed.
        goto fail
    )

    rem shim 不需要导入库/导出文件，清掉（含历史遗留），保持 XBase-SA 产物干净
    del /Q "build\bin\%CONFIG%\XBase-SA\vorbisFile.lib" "build\bin\%CONFIG%\XBase-SA\vorbisFile.exp" >nul 2>nul
    del /Q "build\bin\%CONFIG%\XBase\Library\dinput8.lib" "build\bin\%CONFIG%\XBase\Library\dinput8.exp" >nul 2>nul

    if not exist "build\bin\%CONFIG%\XBase-SA\XBase.dll" (
        echo [Error] build\bin\%CONFIG%\XBase-SA\XBase.dll was not produced.
        goto fail
    )
    if not exist "build\bin\%CONFIG%\XBase-SA\vorbisFile.dll" (
        echo [Error] build\bin\%CONFIG%\XBase-SA\vorbisFile.dll vorbisFile shim was not produced.
        goto fail
    )
    rem VC 运行时改为单文件 XBase.dll（注入式），不再是 XBaseVC.dll
    if not exist "build\bin\%CONFIG%\XBase\Library\XBase.dll" (
        echo [Error] build\bin\%CONFIG%\XBase\Library\XBase.dll was not produced.
        goto fail
    )
    rem 运行时已统一为根目录 XBase.dll（single-file）。Library\XBase{ver}.dll 软弃用：
    rem 不再产出 XBaseVC.dll 兼容副本（Bootstrap::EnsureRuntime 仍保留对它的回退读取，避免老安装起不来）。
    if not exist "build\bin\%CONFIG%\XBase\Library\dinput8.dll" (
        echo [Error] build\bin\%CONFIG%\XBase\Library\dinput8.dll auto-load shim was not produced.
        goto fail
    )
    rem III 运行时改为单文件，输出到独立目录
    if not exist "build\bin\%CONFIG%\XBase-III\XBase.dll" (
        echo [Error] build\bin\%CONFIG%\XBase-III\XBase.dll was not produced.
        goto fail
    )

    call :build_modloader
    if errorlevel 1 goto fail

    call :stage_sdk "..\XMenu"
    call :stage_sdk "..\III.VC.SA.WebView2"
    rem example 是 XBase 自己的子目录，不是兄弟工程，路径不带上级
    call :stage_sdk "example"
    call :stage_symbols
    call :stage_panel
    call :stage_package
    call :stage_package_iii
    call :stage_package_sa
)

rem XBase viewer 已废弃，不再随 SDK 构建或发布。

echo.
echo Build completed successfully.
echo Outputs: XBaseBootstrap.lib, XBasePayloadEntry.lib, XBaseSA.lib, XBaseVC.lib, XBaseIII.lib
echo           XBaseModEntry.lib
echo           XBase.dll (single-file root) + d3d8.dll(d3d8to9) for VC/III
echo           Drop-in package: build\bin\%CONFIG%\XBase-VC\
echo           Drop-in package: build\bin\%CONFIG%\XBase-III\
echo           Drop-in package: build\bin\%CONFIG%\XBase-SA\
goto success

rem ============================================================
rem Stage the Release SDK for every sibling host that consumes it.
rem ============================================================
:stage_sdk
set "SDK_TARGET=%~1"
if not exist "%SDK_TARGET%\" exit /b 0
if not exist "%SDK_TARGET%\include\XBase" mkdir "%SDK_TARGET%\include\XBase"
if not exist "%SDK_TARGET%\lib" mkdir "%SDK_TARGET%\lib"
xcopy "include\XBase\*.h" "%SDK_TARGET%\include\XBase\" /Y /Q >nul
if errorlevel 1 (
    echo [Error] Failed to stage XBase public headers into %SDK_TARGET%.
    exit /b 1
)
for %%T in (XBaseBootstrap XBasePayloadEntry XBaseModEntry XBaseSA XBaseVC XBaseIII) do (
    copy /Y "build\bin\%CONFIG%\%%T.lib" "%SDK_TARGET%\lib\%%T.lib" >nul
    if errorlevel 1 (
        echo [Error] Failed to stage %%T.lib into %SDK_TARGET%.
        exit /b 1
    )
)
for %%P in (Plugin Plugin_VC Plugin_III) do (
    set "P_STAGE_NAME=%%P"
    set "P_SOURCE=%%P"
    if /i "%%P"=="Plugin" set "P_STAGE_NAME=PluginSA"
    if /i "%%P"=="Plugin_VC" set "P_STAGE_NAME=PluginVC"
    if /i "%%P"=="Plugin_III" set "P_STAGE_NAME=PluginIII"
    if not exist "%PLUGIN_SDK_DIR%\output\lib\!P_SOURCE!.lib" (
        echo [Error] Missing plugin-sdk game symbol library: !P_SOURCE!.lib
        exit /b 1
    )
    copy /Y "%PLUGIN_SDK_DIR%\output\lib\!P_SOURCE!.lib" "%SDK_TARGET%\lib\!P_STAGE_NAME!.lib" >nul
    if errorlevel 1 (
        echo [Error] Failed to stage !P_STAGE_NAME!.lib into %SDK_TARGET%.
        exit /b 1
    )
)
if exist "include\webview2\x86\WebView2Loader.dll" (
    copy /Y "include\webview2\x86\WebView2Loader.dll" "%SDK_TARGET%\lib\WebView2Loader.dll" >nul
    if errorlevel 1 (
        echo [Error] Failed to stage WebView2Loader.dll into %SDK_TARGET%.
        exit /b 1
    )
) else (
    echo [Warning] include\webview2\x86\WebView2Loader.dll not found; WebView feature will be unavailable.
)
echo [Info] Staged Release SDK to %SDK_TARGET%\include\XBase and %SDK_TARGET%\lib
exit /b 0

rem ============================================================
rem Stage the built React panel into the runtime library folder.
rem The panel ships with XBase, mods only mount into it.
rem ============================================================
:stage_panel
set "PANEL_DIST=%~dp0panel\dist"
if not exist "%PANEL_DIST%\index.html" (
    echo [Warning] panel\dist\index.html not found; run "npm install" and "npm run build" inside panel first.
    exit /b 0
)
if not exist "build\bin\%CONFIG%\XBase\Library\panel" mkdir "build\bin\%CONFIG%\XBase\Library\panel"
xcopy "%PANEL_DIST%\*" "build\bin\%CONFIG%\XBase\Library\panel\" /Y /Q /E >nul
if errorlevel 1 (
    echo [Error] Failed to stage the React panel.
    exit /b 1
)
echo [Info] Staged React panel to build\bin\%CONFIG%\XBase\Library\panel
exit /b 0

rem ============================================================
rem Generate game function symbols from plugin-sdk and ship them
rem beside the XBase runtime. The log resolver loads these files
rem lazily, so a missing symbol pack only degrades name quality.
rem ============================================================
:stage_symbols
if not exist "tools\gen_game_symbols.py" exit /b 0
if not defined PLUGIN_SDK_DIR exit /b 0

set "SYMBOL_TARGET=build\bin\%CONFIG%\XBase\Library\symbols"
echo Generating game function symbols from plugin-sdk...
python "tools\gen_game_symbols.py" --plugin-sdk "!PLUGIN_SDK_DIR!" --output "symbols"
if errorlevel 1 (
    py -3 "tools\gen_game_symbols.py" --plugin-sdk "!PLUGIN_SDK_DIR!" --output "symbols"
)
if errorlevel 1 (
    echo [Warning] Failed to generate game symbol files; using checked-in symbols.
)

dir /b "symbols\*.sym" >nul 2>nul
if errorlevel 1 (
    echo [Warning] No game symbol files found; stack traces will use fallback names.
    exit /b 0
)
if not exist "%SYMBOL_TARGET%" mkdir "%SYMBOL_TARGET%"
xcopy "symbols\*.sym" "%SYMBOL_TARGET%\" /Y /Q >nul
if errorlevel 1 (
    echo [Warning] Failed to stage game symbol files.
    exit /b 0
)
echo [Info] Staged game symbol files to %SYMBOL_TARGET%
exit /b 0

rem ============================================================
rem Assemble a drop-in folder for the VC single-file runtime.
rem Copy the folder contents into <game>\ and load XBase.dll
rem (injected at startup). Layout mirrors the game directory.
rem ============================================================
:stage_package
set "PKG=build\bin\%CONFIG%\XBase-VC"
set "LIB=build\bin\%CONFIG%\XBase\Library"
if not exist "%LIB%\XBase.dll" (
    echo [Warning] %LIB%\XBase.dll missing; skip drop-in package.
    exit /b 0
)
if exist "%PKG%" rmdir /S /Q "%PKG%"
mkdir "%PKG%"
mkdir "%PKG%\XBase\Library"
mkdir "%PKG%\XBase\Asis"
mkdir "%PKG%\XBase\Mods"

copy /Y "%LIB%\XBase.dll" "%PKG%\XBase.dll" >nul
if exist "%LIB%\dinput8.dll" (
    copy /Y "%LIB%\dinput8.dll" "%PKG%\dinput8.dll" >nul
)
rem VC 是 d3d8 游戏：附带 d3d8to9，发布为 d3d8.dll。本包 ASI 由 dinput8 桩 + XBase 统一加载，
rem 所以 d3d8.dll 固定为 d3d8to9，勿再叠 Ultimate ASI Loader（双加载器会导致 modloader std.asi 崩溃）。
if exist "redist\d3d8to9.dll" copy /Y "redist\d3d8to9.dll" "%PKG%\d3d8.dll" >nul
if exist "%LIB%\panel\index.html" (
    xcopy "%LIB%\panel\*" "%PKG%\XBase\Library\panel\" /Y /Q /E >nul
)
if exist "include\webview2\x86\WebView2Loader.dll" (
    copy /Y "include\webview2\x86\WebView2Loader.dll" "%PKG%\XBase\Library\WebView2Loader.dll" >nul
)
if exist "%LIB%\symbols\gta-vc.exe.sym" (
    if not exist "%PKG%\XBase\Library\symbols" mkdir "%PKG%\XBase\Library\symbols"
    copy /Y "%LIB%\symbols\gta-vc.exe.sym" "%PKG%\XBase\Library\symbols\gta-vc.exe.sym" >nul
)

> "%PKG%\XBase\Asis\README.txt" echo Put .asi files here; XBase loads them on startup.
> "%PKG%\XBase\Mods\README.txt" echo Put each mod in its own subfolder, e.g. Mods\MyMod\MyMod.asi

> "%PKG%\README.txt" echo XBase - GTA Vice City single-file runtime (drop-in)
>>"%PKG%\README.txt" echo.
>>"%PKG%\README.txt" echo Install:
>>"%PKG%\README.txt" echo   1. Copy everything in this folder into your GTA Vice City folder
>>"%PKG%\README.txt" echo      (next to gta-vc.exe; keep the XBase folder as XBase\).
>>"%PKG%\README.txt" echo   2. Launch the game normally. dinput8.dll is a tiny auto-load shim:
>>"%PKG%\README.txt" echo      it forwards DirectInput8Create to the system dll and loads XBase.dll.
>>"%PKG%\README.txt" echo   3. Only one dinput8.dll can sit in the game folder; if another tool already
>>"%PKG%\README.txt" echo      needs that name, chain them instead of overwriting.
>>"%PKG%\README.txt" echo.
>>"%PKG%\README.txt" echo Built-in: SilentPatch (VC) and an Ultimate-ASI-Loader compatible plugin loader.
>>"%PKG%\README.txt" echo ASI search order: loader dir, game root, scripts\, plugins\, XBase\Asis\, XBase\Mods\^<mod^>.
>>"%PKG%\README.txt" echo.
>>"%PKG%\README.txt" echo NOTE: d3d8.dll in this package is d3d8to9 (converts d3d8 to d3d9). Do NOT also use
>>"%PKG%\README.txt" echo Ultimate ASI Loader at d3d8.dll - XBase already loads ASI via dinput8.dll.
>>"%PKG%\README.txt" echo The runtime is the single root XBase.dll; XBase\Library\XBaseXX.dll is deprecated.

call :stage_modloader "%PKG%"
echo [Info] Assembled drop-in package: %PKG%
exit /b 0

rem ============================================================
rem Assemble a drop-in folder for the GTA III single-file runtime.
rem XBase.dll is the build output in XBase-III; add XBase data dirs + shim + README.
rem ============================================================
:stage_package_iii
set "PKG=build\bin\%CONFIG%\XBase-III"
set "LIB=build\bin\%CONFIG%\XBase\Library"
if not exist "%PKG%\XBase.dll" (
    echo [Warning] %PKG%\XBase.dll missing; skip III package.
    exit /b 0
)
mkdir "%PKG%\XBase\Library" 2>nul
mkdir "%PKG%\XBase\Asis" 2>nul
mkdir "%PKG%\XBase\Mods" 2>nul
if exist "%LIB%\dinput8.dll" copy /Y "%LIB%\dinput8.dll" "%PKG%\dinput8.dll" >nul
rem GTA III 也是 d3d8 游戏：附带 d3d8to9，发布为 d3d8.dll；勿再叠 Ultimate ASI Loader。
if exist "redist\d3d8to9.dll" copy /Y "redist\d3d8to9.dll" "%PKG%\d3d8.dll" >nul
if exist "%LIB%\panel\index.html" xcopy "%LIB%\panel\*" "%PKG%\XBase\Library\panel\" /Y /Q /E >nul
if exist "include\webview2\x86\WebView2Loader.dll" copy /Y "include\webview2\x86\WebView2Loader.dll" "%PKG%\XBase\Library\WebView2Loader.dll" >nul
if exist "%LIB%\symbols\gta3.exe.sym" (
    if not exist "%PKG%\XBase\Library\symbols" mkdir "%PKG%\XBase\Library\symbols"
    copy /Y "%LIB%\symbols\gta3.exe.sym" "%PKG%\XBase\Library\symbols\gta3.exe.sym" >nul
)
> "%PKG%\XBase\Asis\README.txt" echo Put .asi files here; XBase loads them on startup.
> "%PKG%\XBase\Mods\README.txt" echo Put each mod in its own subfolder, e.g. Mods\MyMod\MyMod.asi
> "%PKG%\README.txt" echo XBase - GTA III single-file runtime (drop-in)
>>"%PKG%\README.txt" echo.
>>"%PKG%\README.txt" echo   1. Copy everything in this folder into your GTA III folder, next to gta3.exe.
>>"%PKG%\README.txt" echo   2. Launch the game normally; dinput8.dll shim loads XBase.dll.
>>"%PKG%\README.txt" echo   3. Built-in SilentPatch III + ASI loader. Only one dinput8.dll may sit in the folder.
>>"%PKG%\README.txt" echo.
>>"%PKG%\README.txt" echo NOTE: d3d8.dll in this package is d3d8to9 (converts d3d8 to d3d9). Do NOT also use
>>"%PKG%\README.txt" echo Ultimate ASI Loader at d3d8.dll - XBase already loads ASI via dinput8.dll.
call :stage_modloader "%PKG%"
echo [Info] Assembled III drop-in package: %PKG%
exit /b 0

rem ============================================================
rem Assemble a drop-in folder for the GTA San Andreas single-file runtime.
rem ============================================================
:stage_package_sa
set "PKG=build\bin\%CONFIG%\XBase-SA"
set "LIB=build\bin\%CONFIG%\XBase\Library"
if not exist "%PKG%\XBase.dll" (
    echo [Warning] %PKG%\XBase.dll missing; skip SA package.
    exit /b 0
)
mkdir "%PKG%\XBase\Library" 2>nul
mkdir "%PKG%\XBase\Asis" 2>nul
mkdir "%PKG%\XBase\Mods" 2>nul
if exist "%LIB%\panel\index.html" xcopy "%LIB%\panel\*" "%PKG%\XBase\Library\panel\" /Y /Q /E >nul
if exist "include\webview2\x86\WebView2Loader.dll" copy /Y "include\webview2\x86\WebView2Loader.dll" "%PKG%\XBase\Library\WebView2Loader.dll" >nul
if exist "%LIB%\symbols\gta_sa.exe.sym" (
    if not exist "%PKG%\XBase\Library\symbols" mkdir "%PKG%\XBase\Library\symbols"
    copy /Y "%LIB%\symbols\gta_sa.exe.sym" "%PKG%\XBase\Library\symbols\gta_sa.exe.sym" >nul
)
> "%PKG%\XBase\Asis\README.txt" echo Put .asi files here; XBase loads them on startup.
> "%PKG%\XBase\Mods\README.txt" echo Put each mod in its own subfolder, e.g. Mods\MyMod\MyMod.asi
> "%PKG%\README.txt" echo XBase - GTA San Andreas single-file runtime (vorbisFile.dll + XBase.dll)
>>"%PKG%\README.txt" echo.
>>"%PKG%\README.txt" echo   1. Back up your existing vorbisFile.dll, then rename it to vorbisHooked.dll.
>>"%PKG%\README.txt" echo      This shim forwards all Ogg ov_* calls to vorbisHooked.dll.
>>"%PKG%\README.txt" echo   2. Copy vorbisFile.dll (this shim) and XBase.dll next to gta_sa.exe.
>>"%PKG%\README.txt" echo   3. Do NOT keep another ASI loader (Ultimate/Silent). dinput8.dll is untouched.
call :stage_modloader "%PKG%"
echo [Info] Assembled SA drop-in package: %PKG%
exit /b 0

rem ============================================================
rem Build the XBase edition of Mod Loader: XBaseModLoader.asi + std.* plugins.
rem Source lives in .\modloader (vendored). Output: modloader\bin.
rem ============================================================
:build_modloader
if not exist "modloader\premake5.lua" (
    echo [Warning] modloader source not found; skip XBaseModLoader build.
    exit /b 0
)
echo Building XBaseModLoader...
pushd "modloader"
"!PREMAKE_EXE!" vs2022 >nul
if errorlevel 1 (
    echo [Error] XBaseModLoader project generation failed.
    popd
    exit /b 1
)
"!MSBUILD_EXE!" "build\modloader.sln" /m /t:build_gta3 /p:Configuration=%CONFIG% /p:Platform=Win32 /p:PlatformToolset=%PLATFORM_TOOLSET% /verbosity:minimal
if errorlevel 1 (
    echo [Error] XBaseModLoader build failed.
    popd
    exit /b 1
)
popd
if not exist "modloader\bin\XBaseModLoader.asi" (
    echo [Error] modloader\bin\XBaseModLoader.asi was not produced.
    exit /b 1
)
echo [Info] Built XBaseModLoader.asi
exit /b 0

rem ============================================================
rem Stage XBaseModLoader.asi + plugins into a drop-in package.
rem %1 = package root.  Mods root is <pkg>\XBase\Mods (that's what XBaseModLoader scans).
rem ============================================================
:stage_modloader
set "MPKG=%~1"
if not exist "modloader\bin\XBaseModLoader.asi" exit /b 0
rem XBaseModLoader.asi 必须留在 Asis：挪到 Library 会让 modloader 的 std.asi 认不出调用者 ASI 而崩溃
if not exist "%MPKG%\XBase\Asis" mkdir "%MPKG%\XBase\Asis"
copy /Y "modloader\bin\XBaseModLoader.asi" "%MPKG%\XBase\Asis\XBaseModLoader.asi" >nul
rem 中央配置：首次投放默认模板到 Library，之后保留用户编辑
if not exist "%MPKG%\XBase\Library" mkdir "%MPKG%\XBase\Library"
if not exist "%MPKG%\XBase\Library\config.json" if exist "resources\library.config.json" copy /Y "resources\library.config.json" "%MPKG%\XBase\Library\config.json" >nul
if not exist "%MPKG%\XBase\Mods\.data\plugins\gta3" mkdir "%MPKG%\XBase\Mods\.data\plugins\gta3"
copy /Y "modloader\bin\plugins\gta3\*.dll" "%MPKG%\XBase\Mods\.data\plugins\gta3\" >nul
copy /Y "modloader\doc\config\*.0" "%MPKG%\XBase\Mods\.data\" >nul 2>nul
if exist "modloader\LICENSE" copy /Y "modloader\LICENSE" "%MPKG%\XBase\Mods\.data\" >nul
echo [Info] Staged XBaseModLoader into %MPKG%
exit /b 0

:find_premake
set "PREMAKE_EXE="
if exist "tools\premake5.exe" set "PREMAKE_EXE=%~dp0tools\premake5.exe" & goto :eof
if exist "..\XMenu\tools\premake5.exe" set "PREMAKE_EXE=%~dp0..\XMenu\tools\premake5.exe" & goto :eof
for /f "tokens=*" %%i in ('where premake5.exe 2^>nul') do if not defined PREMAKE_EXE set "PREMAKE_EXE=%%i"
if not defined PREMAKE_EXE (
    for /f "tokens=*" %%i in ('where premake5 2^>nul') do if not defined PREMAKE_EXE set "PREMAKE_EXE=%%i"
)
exit /b 0

:detect_plugin_sdk
if "%PLUGIN_SDK_DIR%"=="" (
    if exist "..\plugin-sdk\" (
        set "PLUGIN_SDK_DIR=%~dp0..\plugin-sdk"
        echo [Info] Auto-detected PLUGIN_SDK_DIR=!PLUGIN_SDK_DIR!
    ) else if exist "..\..\plugin-sdk\" (
        set "PLUGIN_SDK_DIR=%~dp0..\..\plugin-sdk"
        echo [Info] Auto-detected PLUGIN_SDK_DIR=!PLUGIN_SDK_DIR!
    ) else (
        echo [Error] plugin-sdk not found. Three-version backends require PLUGIN_SDK_DIR.
    )
)
if not "%PLUGIN_SDK_DIR%"=="" (
    if exist "%PLUGIN_SDK_DIR%" (
        echo [Info] Using plugin-sdk directory: %PLUGIN_SDK_DIR%
    ) else (
        echo [Warning] Ignoring invalid PLUGIN_SDK_DIR: %PLUGIN_SDK_DIR%
        set "PLUGIN_SDK_DIR="
        echo [Error] Three-version backends cannot be generated without plugin-sdk.
    )
)
exit /b 0

:build_plugin_sdk
rem XBase links plugin-sdk game symbols; build missing static libs before premake.
set "PSDK_LIB_DIR=!PLUGIN_SDK_DIR!\output\lib"
set "PSDK_NEED_BUILD="
if not exist "!PSDK_LIB_DIR!\Plugin.lib" set "PSDK_NEED_BUILD=1"
if not exist "!PSDK_LIB_DIR!\Plugin_VC.lib" set "PSDK_NEED_BUILD=1"
if not exist "!PSDK_LIB_DIR!\Plugin_III.lib" set "PSDK_NEED_BUILD=1"
if not defined PSDK_NEED_BUILD exit /b 0

echo Building plugin-sdk game symbol libraries...
if not exist "!PSDK_LIB_DIR!" mkdir "!PSDK_LIB_DIR!"
for %%P in ("plugin_sa\Plugin_SA" "plugin_vc\Plugin_VC" "plugin_III\Plugin_III") do (
    echo Building %%~P...
    "!MSBUILD_EXE!" "!PLUGIN_SDK_DIR!\%%~P.vcxproj" /m /p:Configuration=Release /p:Platform=Win32 /p:PlatformToolset=!PLATFORM_TOOLSET! /p:PLUGIN_SDK_DIR=!PLUGIN_SDK_DIR! /verbosity:minimal
    if errorlevel 1 (
        echo [Error] plugin-sdk build failed: %%~P
        exit /b 1
    )
)
exit /b 0

:find_msbuild
if defined MSBUILD_EXE if exist "!MSBUILD_EXE!" exit /b 0
set "MSBUILD_EXE="
if defined VSINSTALLDIR if exist "%VSINSTALLDIR%MSBuild\Current\Bin\MSBuild.exe" set "MSBUILD_EXE=%VSINSTALLDIR%MSBuild\Current\Bin\MSBuild.exe"
if not defined MSBUILD_EXE (
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    if exist "!VSWHERE!" (
        for /f "usebackq tokens=*" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe`) do (
            if not defined MSBUILD_EXE set "MSBUILD_EXE=%%i"
        )
    )
)
if not defined MSBUILD_EXE (
    for %%i in (
        "%ProgramFiles%\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe"
        "%ProgramFiles%\Microsoft Visual Studio\2022\Professional\MSBuild\Current\Bin\MSBuild.exe"
        "%ProgramFiles%\Microsoft Visual Studio\2022\Enterprise\MSBuild\Current\Bin\MSBuild.exe"
        "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe"
    ) do if exist %%~si if not defined MSBUILD_EXE set "MSBUILD_EXE=%%~si"
)
if not defined MSBUILD_EXE (
    for /f "tokens=*" %%i in ('where MSBuild.exe 2^>nul') do if not defined MSBUILD_EXE set "MSBUILD_EXE=%%i"
)
exit /b 0

:success
popd
if not defined NO_PAUSE pause
exit /b 0

:fail
popd
if not defined NO_PAUSE pause
exit /b 1
