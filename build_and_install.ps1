# Builds Release|x64 AntiGatekeep.dll locally and copies it to Exile-UI-main.
param(
    [string]$TargetRoot = 'E:\1\Exile-UI-main'
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$msbuild = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
if (-not $msbuild) {
    throw 'MSBuild not found. Install Visual Studio 2022 Build Tools with "Desktop development with C++".'
}

Push-Location $root
try {
    python tools/plugin_i18n/gen.py --gate Plugins/AntiGatekeep
    if ($LASTEXITCODE -ne 0) { throw 'i18n gate failed' }
    & $msbuild 'AntiGatekeep.sln' /p:Configuration=Release /p:Platform=x64 /m /v:minimal
    if ($LASTEXITCODE -ne 0) { throw 'MSBuild failed' }

    $dst = Join-Path $TargetRoot 'Plugins/AntiGatekeep'
    New-Item -ItemType Directory -Force -Path (Join-Path $dst 'lang'), (Join-Path $dst 'resources') | Out-Null
    Copy-Item 'x64/Release/Plugins/AntiGatekeep/AntiGatekeep.dll' $dst -Force
    Copy-Item 'Plugins/AntiGatekeep/lang/*.json' (Join-Path $dst 'lang') -Force
    Copy-Item 'Plugins/AntiGatekeep/resources/*' (Join-Path $dst 'resources') -Force
    Write-Host "Installed updated AntiGatekeep.dll -> $dst" -ForegroundColor Green
} finally {
    Pop-Location
}
