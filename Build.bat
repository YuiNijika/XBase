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
    echo [Error] Expected a value such as v145 or v143.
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

echo.
echo Using premake: !PREMAKE_EXE!
echo Using MSBuild: !MSBUILD_EXE!

"!MSBUILD_EXE!" "build\XBase.sln" /m:4 /t:XBaseBootstrap,XBasePayloadEntry,XBaseModEntry,XBaseSA,XBaseVC,XBaseIII /p:Configuration=%CONFIG% /p:Platform=Win32 /p:PlatformToolset=%PLATFORM_TOOLSET% /verbosity:minimal
if errorlevel 1 (
    echo.
    echo [Error] Static library build failed.
    goto fail
)
for %%T in (XBaseBootstrap XBasePayloadEntry XBaseModEntry XBaseSA XBaseVC XBaseIII) do (
    if not exist "build\bin\%CONFIG%\%%T.lib" (
        echo [Error] build\bin\%CONFIG%\%%T.lib was not produced.
        goto fail
    )
)

rem Single-file runtimes are Release-only: plugin-sdk output/lib is Release-only.
if /i "%CONFIG%"=="Release" (
    "!MSBUILD_EXE!" "build\XBase.sln" /m:4 /t:XBaseRuntimeSA,XBaseRuntimeVC,XBaseRuntimeIII,XBaseDInputShim,XBaseVorbisShim /p:Configuration=%CONFIG% /p:Platform=Win32 /p:PlatformToolset=%PLATFORM_TOOLSET% /verbosity:minimal
    if errorlevel 1 (
        echo.
        echo [Error] Runtime or shim build failed.
        goto fail
    )

    rem Compatibility XBase.asi is the exact same DLL binary under .asi extension for external ASI loaders.
    for %%T in (SA VC III) do (
        copy /Y "build\bin\%CONFIG%\Runtime\%%T\XBase.dll" "build\bin\%CONFIG%\Runtime\%%T\XBase.asi" >nul
    )

    for %%P in (Runtime\SA\XBase.dll Runtime\VC\XBase.dll Runtime\III\XBase.dll Runtime\SA\XBase.asi Runtime\VC\XBase.asi Runtime\III\XBase.asi Runtime\SA\vorbisFile.dll Runtime\Shim\dinput8.dll) do (
        if not exist "build\bin\%CONFIG%\%%P" (
            echo [Error] build\bin\%CONFIG%\%%P was not produced.
            goto fail
        )
    )

    call :build_modloader
    if errorlevel 1 goto fail

    call :stage_sdk "..\XMenu"
    call :stage_sdk "..\III.VC.SA.WebView2"
    rem example is a child folder of XBase, not a sibling project.
    call :stage_sdk "example"
    call :stage_symbols
    if errorlevel 1 goto fail
    if exist "panel\dist\index.html" (
        if not exist "build\bin\%CONFIG%\XBase\Library\panel" mkdir "build\bin\%CONFIG%\XBase\Library\panel"
        xcopy "panel\dist\*" "build\bin\%CONFIG%\XBase\Library\panel\" /Y /Q /E >nul
    )
    call :stage_package SA "gta_sa.exe.sym"
    if errorlevel 1 goto fail
    call :stage_package VC "gta-vc.exe.sym"
    if errorlevel 1 goto fail
    call :stage_package III "gta3.exe.sym"
    if errorlevel 1 goto fail
)

echo.
echo Build completed successfully.
echo Outputs: XBaseBootstrap.lib, XBasePayloadEntry.lib, XBaseModEntry.lib
echo          XBaseSA.lib, XBaseVC.lib, XBaseIII.lib
echo          Drop-in package: build\bin\%CONFIG%\XBase-SA\
echo          Drop-in package: build\bin\%CONFIG%\XBase-VC\
echo          Drop-in package: build\bin\%CONFIG%\XBase-III\
goto success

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
    if /i "%%P"=="Plugin" set "P_STAGE_NAME=PluginSA"
    if /i "%%P"=="Plugin_VC" set "P_STAGE_NAME=PluginVC"
    if /i "%%P"=="Plugin_III" set "P_STAGE_NAME=PluginIII"
    if not exist "%PLUGIN_SDK_DIR%\output\lib\%%P.lib" (
        echo [Error] Missing plugin-sdk game symbol library: %%P.lib
        exit /b 1
    )
    copy /Y "%PLUGIN_SDK_DIR%\output\lib\%%P.lib" "%SDK_TARGET%\lib\!P_STAGE_NAME!.lib" >nul
    if errorlevel 1 (
        echo [Error] Failed to stage !P_STAGE_NAME!.lib into %SDK_TARGET%.
        exit /b 1
    )
)
if exist "include\webview2\x86\WebView2Loader.dll" (
    copy /Y "include\webview2\x86\WebView2Loader.dll" "%SDK_TARGET%\lib\WebView2Loader.dll" >nul
) else (
    echo [Warning] include\webview2\x86\WebView2Loader.dll not found; WebView feature will be unavailable.
)
echo [Info] Staged Release SDK to %SDK_TARGET%\include\XBase and %SDK_TARGET%\lib
exit /b 0

:stage_symbols
if not exist "tools\gen_game_symbols.py" exit /b 0
if not defined PLUGIN_SDK_DIR exit /b 0

echo Generating game function symbols from plugin-sdk...
python "tools\gen_game_symbols.py" --plugin-sdk "!PLUGIN_SDK_DIR!" --output "symbols"
if errorlevel 1 (
    py -3 "tools\gen_game_symbols.py" --plugin-sdk "!PLUGIN_SDK_DIR!" --output "symbols"
)
if errorlevel 1 (
    echo [Warning] Failed to generate game symbol files; using checked-in symbols.
)
exit /b 0

rem Assemble a drop-in package from Runtime\<Tag> and shared staging assets.
rem Usage: call :stage_package <SA|VC|III> <game-sym-file>
:stage_package
set "TAG=%~1"
set "SYM_NAME=%~2"
set "PKG=build\bin\%CONFIG%\XBase-%TAG%"
set "RT=build\bin\%CONFIG%\Runtime"

if not exist "%RT%\%TAG%\XBase.dll" (
    echo [Error] Runtime\%TAG%\XBase.dll missing; cannot assemble %PKG%.
    exit /b 1
)
if exist "%PKG%" rmdir /S /Q "%PKG%"
mkdir "%PKG%\XBase\Library\symbols"
mkdir "%PKG%\XBase\Asis"
mkdir "%PKG%\XBase\Mods"

copy /Y "%RT%\%TAG%\XBase.dll" "%PKG%\XBase.dll" >nul
if /i "%TAG%"=="SA" (
    copy /Y "%RT%\SA\vorbisFile.dll" "%PKG%\vorbisFile.dll" >nul
) else (
    copy /Y "%RT%\Shim\dinput8.dll" "%PKG%\dinput8.dll" >nul
    if exist "redist\d3d8to9.dll" copy /Y "redist\d3d8to9.dll" "%PKG%\d3d8.dll" >nul
)
if exist "panel\dist\index.html" (
    xcopy "panel\dist\*" "%PKG%\XBase\Library\panel\" /Y /Q /E >nul
)
if exist "include\webview2\x86\WebView2Loader.dll" (
    copy /Y "include\webview2\x86\WebView2Loader.dll" "%PKG%\XBase\Library\WebView2Loader.dll" >nul
)
if exist "symbols\%SYM_NAME%" (
    copy /Y "symbols\%SYM_NAME%" "%PKG%\XBase\Library\symbols\%SYM_NAME%" >nul
)
if exist "%RT%\%TAG%\XBase.asi" (
    mkdir "%PKG%\compat" 2>nul
    copy /Y "%RT%\%TAG%\XBase.asi" "%PKG%\compat\XBase.asi" >nul
)
> "%PKG%\compat\README.txt" echo Optional compatibility runtime: XBase.asi (for external ASI loaders like UAL).
>>"%PKG%\compat\README.txt" echo Recommended: use root XBase.dll with the proxy shim (root package files). Only use XBase.asi if root XBase.dll cannot load in your environment.
>>"%PKG%\compat\README.txt" echo How to use: copy XBase.asi into a folder your external ASI loader scans (for example plugins\XBase.asi). Keep XBase\ folder and its Library files in place.
>>"%PKG%\compat\README.txt" echo Important: do NOT load both root XBase.dll and XBase.asi at the same time. If switching to XBase.asi, remove or rename root XBase.dll and do not use the XBase proxy dinput8.dll over an external ASI loader.

> "%PKG%\XBase\Asis\README.txt" echo Put .asi files here; XBase loads them on startup.
> "%PKG%\XBase\Mods\README.txt" echo Put each mod in its own subfolder for XBaseModLoader, e.g. Mods\MyMod\.
> "%PKG%\README.txt" echo XBase %TAG% single-file runtime (drop-in)
>>"%PKG%\README.txt" echo.
if /i "%TAG%"=="SA" (
    >>"%PKG%\README.txt" echo Install:
    >>"%PKG%\README.txt" echo   1. Rename your existing vorbisFile.dll to vorbisHooked.dll.
    >>"%PKG%\README.txt" echo   2. Copy everything in this folder into your GTA San Andreas folder.
    >>"%PKG%\README.txt" echo      Keep XBaseModLoader.asi in XBase\Asis and use XBase\Mods for ModLoader packages.
    >>"%PKG%\README.txt" echo   3. Logs - startup: XBase\Logs\Boot.log ; crashes: XBase\Logs\Crash.log
) else (
    >>"%PKG%\README.txt" echo Install:
    >>"%PKG%\README.txt" echo   1. Copy everything in this folder into your GTA %TAG% folder next to the game exe.
    >>"%PKG%\README.txt" echo   2. dinput8.dll is a proxy that forwards to System32 dinput8 and loads XBase.dll.
    >>"%PKG%\README.txt" echo   3. d3d8.dll is d3d8to9. Do NOT replace d3d8.dll with Ultimate ASI Loader.
    >>"%PKG%\README.txt" echo   4. Logs - startup: XBase\Logs\Boot.log ; crashes: XBase\Logs\Crash.log
)

call :stage_modloader "%PKG%"
if errorlevel 1 exit /b 1
echo [Info] Assembled drop-in package: %PKG%
exit /b 0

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

:stage_modloader
set "MPKG=%~1"
if not exist "modloader\bin\XBaseModLoader.asi" exit /b 0
rem XBaseModLoader.asi must stay in Asis so std.asi identifies its caller ASI.
if not exist "%MPKG%\XBase\Asis" mkdir "%MPKG%\XBase\Asis"
copy /Y "modloader\bin\XBaseModLoader.asi" "%MPKG%\XBase\Asis\XBaseModLoader.asi" >nul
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
rem Build plugin-sdk game symbol libraries if missing.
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
