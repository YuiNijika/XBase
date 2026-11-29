param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",
    [switch]$NoPause
)

if ($args -contains "--no-pause" -or $args -contains "-no-pause") {
    $NoPause = $true
}

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
Push-Location $root

function Find-MSBuild {
    $candidates = @(
        "D:\SoftWare\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe",
        "D:\SoftWare\Microsoft Visual Studio\18\Professional\MSBuild\Current\Bin\MSBuild.exe",
        "D:\SoftWare\Microsoft Visual Studio\18\Enterprise\MSBuild\Current\Bin\MSBuild.exe"
    )
    foreach ($candidate in $candidates) {
        if (Test-Path -LiteralPath $candidate) { return $candidate }
    }

    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path -LiteralPath $vswhere) {
        $found = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild `
            -find "MSBuild\**\Bin\MSBuild.exe"
        if ($LASTEXITCODE -eq 0 -and $found) {
            return ($found | Select-Object -First 1)
        }
    }

    foreach ($base in @($env:ProgramFiles, ${env:ProgramFiles(x86)},
            "D:\SoftWare\Microsoft Visual Studio")) {
        if (-not $base) { continue }
        foreach ($year in @("18", "2026", "2025", "2022")) {
            foreach ($edition in @("Community", "Professional", "Enterprise", "BuildTools")) {
                $candidate = Join-Path $base "$year\$edition\MSBuild\Current\Bin\MSBuild.exe"
                if (Test-Path -LiteralPath $candidate) { return $candidate }
            }
        }
    }
    return $null
}

try {
    Write-Host "=========================================="
    Write-Host "   XBaseVI Builder (GTA VI / x64)"
    Write-Host "=========================================="
    Write-Host "Configuration: $Configuration"
    Write-Host "Platform: x64"

    $premake = Join-Path $root "tools\premake5.exe"
    if (-not (Test-Path -LiteralPath $premake)) {
        throw "tools\premake5.exe not found."
    }
    $msbuild = Find-MSBuild
    if (-not $msbuild) {
        throw "MSBuild not found."
    }
    Write-Host "Using MSBuild: $msbuild"

    New-Item -ItemType Directory -Force -Path "build\vi" | Out-Null
    Write-Host "Generating XBaseVI solution..."
    & $premake --file=vi\premake5.lua vs2022
    if ($LASTEXITCODE -ne 0) { throw "premake generation failed." }

    $props = @(
        "/p:Configuration=$Configuration",
        "/p:Platform=x64",
        "/p:PlatformToolset=v145",
        "/verbosity:minimal"
    )

    Write-Host "Building XBaseVI.lib..."
    & $msbuild "build\vi\XBaseVI.sln" /m /t:XBaseVI @props
    if ($LASTEXITCODE -ne 0) { throw "XBaseVI build failed." }

    Write-Host "Building XBaseVITests.exe..."
    & $msbuild "build\vi\XBaseVI.sln" /m /t:XBaseVITests @props
    if ($LASTEXITCODE -ne 0) { throw "XBaseVITests build failed." }

    Write-Host "Running XBaseVI tests..."
    & "build\bin\vi\XBaseVITests.exe"
    if ($LASTEXITCODE -ne 0) { throw "XBaseVI tests failed." }

    New-Item -ItemType Directory -Force -Path "..\XMenu\lib" | Out-Null
    New-Item -ItemType Directory -Force -Path "..\XMenu\include\XBase" | Out-Null
    Copy-Item -Force "build\bin\vi\XBaseVI.lib" "..\XMenu\lib\XBaseVI.lib"
    if (Test-Path -LiteralPath "build\bin\vi\XBaseVI.pdb") {
        Copy-Item -Force "build\bin\vi\XBaseVI.pdb" "..\XMenu\lib\XBaseVI.pdb"
    }
    Copy-Item -Force "include\XBase\*.h" "..\XMenu\include\XBase\"

    Write-Host ""
    Write-Host "XBaseVI build completed successfully."
    Write-Host "  build\bin\vi\XBaseVI.lib"
    Write-Host "  build\bin\vi\XBaseVITests.exe"
    Write-Host "Staged to ..\XMenu\lib and ..\XMenu\include\XBase"
    exit 0
} catch {
    Write-Host "[Error] $($_.Exception.Message)" -ForegroundColor Red
    exit 1
} finally {
    Pop-Location
    if (-not $NoPause) {
        Read-Host "Press Enter to continue"
    }
}
