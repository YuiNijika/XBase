-- XBaseVI：GTA VI 的 x64 静态后端。
--
-- 与 SA/VC/III 不同，VI 没有 plugin-sdk：这里只编译 Win32/PE/Native 相关源码，
-- 不链接 ImGui、D3D、ASI 入口或任何游戏 SDK。

workspace "XBaseVI"
    configurations { "Debug", "Release" }
    platforms { "x64" }
    architecture "x64"
    language "C++"
    cppdialect "C++20"
    characterset "MBCS"
    staticruntime "On"
    toolset "msc"
    buildoptions { "/utf-8", "/FS" }
    location "../build/vi"
    targetdir "../build/bin/vi"
    objdir "../build/vi/obj/%{prj.name}/%{cfg.buildcfg}"

    defines {
        "XBASE_BACKEND_VI",
        "IS_PLATFORM_WIN",
        "_CRT_SECURE_NO_WARNINGS",
        "_CRT_NON_CONFORMING_SWPRINTFS",
        "WIN32_LEAN_AND_MEAN",
        "NOMINMAX"
    }

    filter "configurations:Debug"
        defines { "DEBUG" }
        optimize "Off"
        symbols "On"
    filter "configurations:Release"
        defines { "NDEBUG" }
        optimize "Speed"
        symbols "On"
    filter {}

project "XBaseVI"
    kind "StaticLib"
    targetname "XBaseVI"
    language "C++"

    files {
        "../include/XBase/**.h",
        "../src/Version.cpp",
        "../src/controllers/Log.cpp",
        "../src/controllers/Platform.cpp",
        "../src/controllers/Json.cpp",
        "../src/controllers/I18n.cpp",
        "../src/controllers/Capabilities.cpp",
        "../src/controllers/Runtime.cpp",
        "../src/vi/Pattern.h",
        "../src/vi/Pattern.cpp",
        "../src/vi/Profile.h",
        "../src/vi/Profile.cpp",
        "../src/vi/NativeInvoker.h",
        "../src/vi/NativeInvoker.cpp",
        "../src/vi/VI.cpp",
        "../src/vi/VIWebView.cpp",
        "../src/vi/VIWebBridge.cpp",
        "third_party/minhook/include/MinHook.h",
        "third_party/minhook/src/buffer.c",
        "third_party/minhook/src/hook.c",
        "third_party/minhook/src/trampoline.c",
        "third_party/minhook/src/hde/hde64.c",
        "third_party/minhook/src/hde/hde32.c"
    }

    includedirs {
        "../include",
        "../src",
        "third_party/minhook/include",
        "third_party/minhook/src"
    }

project "XBaseVITests"
    kind "ConsoleApp"
    targetname "XBaseVITests"
    language "C++"

    files {
        "tests/vi_core_tests.cpp"
    }

    includedirs {
        "../include",
        "../src"
    }

    links {
        "XBaseVI",
        "ole32",
        "ole" .. "aut32",
        "user32",
        "shell32",
        "gdi32"
    }
