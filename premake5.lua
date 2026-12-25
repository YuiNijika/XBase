workspace "XBase"
    configurations { "Debug", "Release" }
    platforms { "Win32" }
    architecture "x86"
    language "C++"
    cppdialect "C++20"
    characterset "MBCS"
    staticruntime "On"
    toolset "msc"
    buildoptions { "/utf-8", "/FS", "/MP4" }
    location "build"
    targetdir "build/bin/%{cfg.buildcfg}"
    objdir "build/obj/%{prj.name}/%{cfg.buildcfg}"

local pluginSdkDir = os.getenv("PLUGIN_SDK_DIR")
if pluginSdkDir == nil or pluginSdkDir == "" then
    if os.isdir("../plugin-sdk") then
        pluginSdkDir = "../plugin-sdk"
    elseif os.isdir("../../plugin-sdk") then
        pluginSdkDir = "../../plugin-sdk"
    end
end

local hasPluginSdk = false
if pluginSdkDir ~= nil and pluginSdkDir ~= "" and os.isdir(pluginSdkDir) then
    hasPluginSdk = true
end

if not hasPluginSdk then
    error("plugin-sdk is required to build XBaseSA, XBaseVC, and XBaseIII")
end

local hasKiero = os.isdir("include/kiero")

defines {
    "_CRT_SECURE_NO_WARNINGS",
    "_CRT_NON_CONFORMING_SWPRINTFS",
}

-- QuickJS-ng amalgam, linked into the single-file runtime only.
project "QuickJS"
    kind "StaticLib"
    targetname "QuickJS"
    language "C"
    files {
        "third_party/quickjs/quickjs.h",
        "third_party/quickjs/quickjs-amalgam.c",
        "third_party/quickjs/LICENSE",
    }
    includedirs { "third_party/quickjs" }
    buildoptions { "/std:c11", "/experimental:c11atomics", "/utf-8", "/O2" }

    filter "configurations:Debug"
        defines { "DEBUG" }
        optimize "Off"
        symbols "On"
    filter "configurations:Release"
        defines { "NDEBUG" }
        optimize "Speed"
        symbols "Off"
    filter {}

local IMGUI_HOOK_FILES = {
    "include/imgui/imgui.cpp",
    "include/imgui/imgui_draw.cpp",
    "include/imgui/imgui_tables.cpp",
    "include/imgui/imgui_widgets.cpp",
    "include/imgui/imgui_impl_win32.cpp",
    "include/imgui/imgui_impl_dx9.cpp",
    "include/kiero/kiero.cpp",
    "include/kiero/minhook/buffer.c",
    "include/kiero/minhook/hook.c",
    "include/kiero/minhook/trampoline.c",
    "include/kiero/minhook/hde/hde32.c",
}

local COMMON_CONTROLLERS = {
    "Capabilities.cpp",
    "BulletAssist.cpp",
    "Targeting.cpp",
    "Config.cpp",
    "Core.cpp",
    "Panel.cpp",
    "I18n.cpp",
    "Json.cpp",
    "Log.cpp",
    "Hooks.cpp",
    "Input.cpp",
    "Overlay.cpp",
    "Hotkey.cpp",
    "Host.cpp",
    "Platform.cpp",
    "Package.cpp",
    "Runtime.cpp",
    "RenderFonts.cpp",
    "Theme.cpp",
    "UI.cpp",
    "WebView.cpp",
    "WebBridge.cpp",
    "Bounce.cpp",
}

-- Portable (VC/III) stub/portable files and the SA native file each replaces.
local PORTABLE_TO_SA = {
    { "CheatsPortable.cpp", "Cheats.cpp" },
    { "PlayerPortable.cpp", "Player.cpp" },
    { "PedPortable.cpp", "Ped.cpp" },
    { "ScenePortable.cpp", "Scene.cpp" },
    { "VehiclePortable.cpp", "Vehicle.cpp" },
    { "WeaponPortable.cpp", "Weapon.cpp" },
    { "WorldPortable.cpp", "World.cpp" },
    { "VisualPortable.cpp", "Visual.cpp" },
    { "TeleportPortable.cpp", "Teleport.cpp" },
}

local function portableControllerFiles()
    local files = {}
    for _, name in ipairs(COMMON_CONTROLLERS) do
        table.insert(files, "src/controllers/" .. name)
    end
    for _, pair in ipairs(PORTABLE_TO_SA) do
        table.insert(files, "src/controllers/" .. pair[1])
    end
    table.insert(files, "src/controllers/PortableStubs.cpp")
    return files
end

local function saControllerFiles()
    local files = {}
    for _, name in ipairs(COMMON_CONTROLLERS) do
        table.insert(files, "src/controllers/" .. name)
    end
    for _, pair in ipairs(PORTABLE_TO_SA) do
        table.insert(files, "src/controllers/" .. pair[2])
    end
    for _, extra in ipairs({ "Camera.cpp", "VehicleEffects.cpp", "Types.cpp" }) do
        table.insert(files, "src/controllers/" .. extra)
    end
    return files
end

local function portableBackendFiles(sdkName)
    local lower = string.lower(sdkName)
    local files = {
        "src/backends/BounceBackend.cpp",
        "src/backends/RuntimeGuard_" .. lower .. ".cpp",
    }
    for _, domain in ipairs({
        "BulletAssist", "Targeting", "Player", "Ped", "Scene",
        "Vehicle", "Weapon", "World", "Visual", "Teleport", "Cheats",
    }) do
        table.insert(files, "src/backends/" .. domain .. "Backend.h")
        table.insert(files, "src/backends/" .. domain .. "Backend_" .. lower .. ".cpp")
    end
    table.insert(files, "src/backends/BulletAssistBackend.h")
    table.insert(files, "src/backends/TargetingBackend.h")
    return files
end

local function saBackendFiles()
    return {
        "src/backends/BounceBackend.cpp",
        "src/backends/BulletAssistBackend_sa.cpp",
        "src/backends/TargetingBackend.h",
        "src/backends/TargetingBackend_sa.cpp",
        "src/backends/RuntimeGuard_sa.cpp",
    }
end

local RUNTIME_ONLY_FILES = {
    "src/controllers/RuntimeExport.cpp",
    "src/plugins/*.cpp",
    "src/runtime/RuntimeDllMain.cpp",
}

local ENTRY_LOADER_SOURCES = {
    "src/loader/AsiLoader.h",
    "src/loader/AsiLoader.cpp",
    "src/loader/SingleDll.h",
    "src/loader/SingleDll.cpp",
    "src/loader/BootLog.h",
    "src/loader/BootLog.cpp",
}

local function add_project_filters()
    filter "configurations:Debug"
        defines { "DEBUG" }
        optimize "Off"
        symbols "On"
    filter "configurations:Release"
        defines { "NDEBUG" }
        optimize "Speed"
        symbols "Off"
    filter {}
end

local function add_game_includes(sdkName, gameName)
    local sdkRoot = path.join(pluginSdkDir, "plugin_" .. sdkName)
    local gameRoot = path.join(sdkRoot, "game_" .. gameName)
    includedirs {
        "include",
        "src/backends",
        "include/imgui",
        "include/kiero",
        sdkRoot,
        gameRoot,
        path.join(gameRoot, "enums"),
        path.join(gameRoot, "rw"),
        path.join(pluginSdkDir, "shared"),
        path.join(pluginSdkDir, "shared", "game"),
        path.join(pluginSdkDir, "shared", "dxsdk"),
        path.join(pluginSdkDir, "stb"),
        "third_party/quickjs",
    }
end

local function add_game_defines(gameDefine, backendDefine)
    defines {
        "XBASE_WITH_PLUGIN_SDK",
        "XBASE_WITH_KIERO",
        backendDefine,
        gameDefine,
        "_GTA_",
        "RW",
        "IS_PLATFORM_WIN",
    }
end

-- Entry libraries are pulled in with WHOLEARCHIVE; Bootstrap needs manifest validation,
-- which depends only on Package + Json + Platform and Win32.
local ENTRY_SUPPORT_SOURCES = {
    "src/controllers/Package.cpp",
    "src/controllers/Json.cpp",
    "src/controllers/Platform.cpp",
    "src/Version.cpp",
    "src/logging/NativeLog.cpp",
    "src/logging/NativeLog.h",
    "include/kiero/minhook/buffer.c",
    "include/kiero/minhook/hook.c",
    "include/kiero/minhook/trampoline.c",
    "include/kiero/minhook/hde/hde32.c",
}

local function add_entry_target(name, sources)
    project(name)
        kind "StaticLib"
        targetname(name)
        files(sources)
        files(ENTRY_SUPPORT_SOURCES)
        includedirs { "include", "include/kiero" }
        add_project_filters()
end

add_entry_target("XBaseBootstrap", {
    "src/Bootstrap.h",
    "src/Bootstrap.cpp",
    "src/BootstrapEntry.cpp",
})

add_entry_target("XBasePayloadEntry", {
    "src/PayloadEntry.cpp",
})

add_entry_target("XBaseModEntry", {
    "src/Bootstrap.h",
    "src/Bootstrap.cpp",
    "src/ModEntry.cpp",
})

local function add_static_backend(name, sdkName, gameName, gameDefine, backendDefine, controllerFiles, backendFiles)
    project(name)
        kind "StaticLib"
        targetname(name)
        files { "include/XBase/**.h", "src/backends/*.h", "src/Version.cpp" }
        files { "src/logging/NativeLog.cpp", "src/logging/NativeLog.h" }
        files(controllerFiles)
        files(backendFiles)
        files(IMGUI_HOOK_FILES)
        add_game_includes(sdkName, gameName)
        add_game_defines(gameDefine, backendDefine)
        add_project_filters()
end

add_static_backend("XBaseSA", "sa", "sa", "GTASA", "XBASE_BACKEND_SA", saControllerFiles(), saBackendFiles())
add_static_backend("XBaseVC", "vc", "vc", "GTAVC", "XBASE_BACKEND_VC", portableControllerFiles(), portableBackendFiles("VC"))
add_static_backend("XBaseIII", "III", "III", "GTA3", "XBASE_BACKEND_III", portableControllerFiles(), portableBackendFiles("III"))

-- Single-file runtime DLL. Intermediate output goes to Runtime/<Tag>/ so the drop-in
-- package assembler can wipe and rebuild XBase-<Tag>/ safely.
local function add_runtime_target(projectName, runtimeTag, sdkName, gameName, gameDefine, backendDefine, portable, sdkLib, opts)
    opts = opts or {}
    project(projectName)
        kind "SharedLib"
        targetname "XBase"
        targetextension ".dll"
        implibname(projectName)
        targetdir("build/bin/%{cfg.buildcfg}/Runtime/" .. runtimeTag)
        implibdir "build/implib/%{cfg.buildcfg}"

        libdirs { path.join(pluginSdkDir, "output", "lib") }
        links { sdkLib, "QuickJS" }
        if opts.extraLinks then links(opts.extraLinks) end

        files { "include/XBase/**.h", "src/backends/*.h", "src/Version.cpp" }
        if portable then
            files(portableControllerFiles())
            files(portableBackendFiles(sdkName))
        else
            files(saControllerFiles())
            files(saBackendFiles())
        end
        files(IMGUI_HOOK_FILES)
        files(RUNTIME_ONLY_FILES)
        files(ENTRY_LOADER_SOURCES)
        files { "src/logging/NativeLog.cpp", "src/logging/NativeLog.h" }
        add_game_includes(sdkName, gameName)
        add_game_defines(gameDefine, backendDefine)
        defines { "XBASE_RUNTIME_DLL", "XBASE_SINGLE_DLL" }
        if opts.extraDefines then defines(opts.extraDefines) end
        add_project_filters()
end

add_runtime_target("XBaseRuntimeSA", "SA", "sa", "sa", "GTASA", "XBASE_BACKEND_SA", false, "Plugin")
add_runtime_target("XBaseRuntimeVC", "VC", "vc", "vc", "GTAVC", "XBASE_BACKEND_VC", true, "Plugin_VC", {
    extraDefines = { "XBASE_SILENTPATCH" },
    extraLinks = { "SilentPatchVC" },
})
add_runtime_target("XBaseRuntimeIII", "III", "III", "III", "GTA3", "XBASE_BACKEND_III", true, "Plugin_III", {
    extraDefines = { "XBASE_SILENTPATCH" },
    extraLinks = { "SilentPatchIII" },
})

-- SilentPatch VC / III built-in patches merged into XBase.dll.
project "SilentPatchVC"
    kind "StaticLib"
    targetname "SilentPatchVC"
    language "C++"
    cppdialect "C++17"
    characterset "Unicode"
    staticruntime "On"
    files {
        "third_party/silentpatch/shared/Common.cpp",
        "third_party/silentpatch/shared/Common_ddraw.cpp",
        "third_party/silentpatch/shared/Desktop.cpp",
        "third_party/silentpatch/shared/ParseUtils.cpp",
        "third_party/silentpatch/shared/RWGTA.cpp",
        "third_party/silentpatch/shared/StoredCar.cpp",
        "third_party/silentpatch/shared/SVF.cpp",
        "third_party/silentpatch/shared/TheFLAUtils.cpp",
        "third_party/silentpatch/shared/Timer.cpp",
        "third_party/silentpatch/Utils/Patterns.cpp",
        "third_party/silentpatch/SilentPatchVC/ModelInfoVC.cpp",
        "third_party/silentpatch/SilentPatchVC/SilentPatchVC.cpp",
        "third_party/silentpatch/SilentPatchVC/StdAfxVC.cpp",
        "third_party/silentpatch/SilentPatchVC/VehicleVC.cpp",
    }
    includedirs {
        "third_party/silentpatch",
        "third_party/silentpatch/shared",
        "third_party/silentpatch/SilentPatchVC",
        "third_party/silentpatch/Utils",
        path.join(pluginSdkDir, "plugin_vc"),
        path.join(pluginSdkDir, "plugin_vc", "game_vc"),
        path.join(pluginSdkDir, "plugin_vc", "game_vc", "rw"),
        path.join(pluginSdkDir, "shared"),
        path.join(pluginSdkDir, "shared", "game"),
        path.join(pluginSdkDir, "shared", "dxsdk"),
    }
    defines { "PATTERNS_USE_HINTS=1", "_HAS_EXCEPTIONS=0", "_GTA_VC", "GTAVC", "_GTA_", "RW", "IS_PLATFORM_WIN", "SILENTPATCH_REVISION_ID=12", "SILENTPATCH_BUILD_ID=1" }
    add_project_filters()

project "SilentPatchIII"
    kind "StaticLib"
    targetname "SilentPatchIII"
    language "C++"
    cppdialect "C++17"
    characterset "Unicode"
    staticruntime "On"
    files {
        "third_party/silentpatch/shared/Common.cpp",
        "third_party/silentpatch/shared/Common_ddraw.cpp",
        "third_party/silentpatch/shared/Desktop.cpp",
        "third_party/silentpatch/shared/ParseUtils.cpp",
        "third_party/silentpatch/shared/RWGTA.cpp",
        "third_party/silentpatch/shared/StoredCar.cpp",
        "third_party/silentpatch/shared/SVF.cpp",
        "third_party/silentpatch/shared/TheFLAUtils.cpp",
        "third_party/silentpatch/shared/Timer.cpp",
        "third_party/silentpatch/Utils/Patterns.cpp",
        "third_party/silentpatch/SilentPatchIII/ModelInfoIII.cpp",
        "third_party/silentpatch/SilentPatchIII/PhysicalIII.cpp",
        "third_party/silentpatch/SilentPatchIII/SilentPatchIII.cpp",
        "third_party/silentpatch/SilentPatchIII/StdAfxIII.cpp",
    }
    includedirs {
        "third_party/silentpatch",
        "third_party/silentpatch/shared",
        "third_party/silentpatch/SilentPatchIII",
        "third_party/silentpatch/Utils",
        path.join(pluginSdkDir, "plugin_III"),
        path.join(pluginSdkDir, "plugin_III", "game_III"),
        path.join(pluginSdkDir, "plugin_III", "game_III", "rw"),
        path.join(pluginSdkDir, "shared"),
        path.join(pluginSdkDir, "shared", "game"),
        path.join(pluginSdkDir, "shared", "dxsdk"),
    }
    defines { "PATTERNS_USE_HINTS=1", "_HAS_EXCEPTIONS=0", "_GTA_III", "GTA3", "_GTA_", "RW", "IS_PLATFORM_WIN", "SILENTPATCH_REVISION_ID=12", "SILENTPATCH_BUILD_ID=1" }
    add_project_filters()

-- Proxy DLL shims that forward to the system DLL and load XBase.dll early.
project "XBaseDInputShim"
    kind "SharedLib"
    targetname "dinput8"
    targetextension ".dll"
    targetdir "build/bin/%{cfg.buildcfg}/Runtime/Shim"
    flags { "NoImportLib" }
    implibdir "build/implib/%{cfg.buildcfg}"
    files { "src/shim/dinput8_shim.cpp", "src/shim/dinput8.def" }
    defines { "WIN32_LEAN_AND_MEAN", "NOMINMAX" }
    add_project_filters()

project "XBaseVorbisShim"
    kind "SharedLib"
    targetname "vorbisFile"
    targetextension ".dll"
    targetdir "build/bin/%{cfg.buildcfg}/Runtime/SA"
    flags { "NoImportLib" }
    implibdir "build/implib/%{cfg.buildcfg}"
    files { "src/shim/vorbisfile_shim.cpp" }
    defines { "WIN32_LEAN_AND_MEAN", "NOMINMAX" }
    add_project_filters()
