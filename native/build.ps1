# Builds DotaHelper v2.0 (Pure C++20) using MSVC + CMake + Ninja
param(
    [ValidateSet('Release', 'Debug')][string]$Config = 'Release',
    [switch]$Clean
)
$ErrorActionPreference = 'Stop'
$env:VSLANG = '1033'
Set-Location $PSScriptRoot
$msvc = Join-Path $PSScriptRoot 'tools\msvc.cmd'
$build = "build\$Config"
if ($Clean -and (Test-Path $build)) { Remove-Item $build -Recurse -Force }
& $msvc cmake -S . -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$Config"
if ($LASTEXITCODE -ne 0) { throw 'cmake configure failed' }
& $msvc cmake --build $build
if ($LASTEXITCODE -ne 0) { throw 'build failed' }
$exe = Join-Path $PSScriptRoot "build\$Config\DotaHelper.exe"
Write-Host ("Built {0} ({1:N2} MB / {2} bytes)" -f $exe, ((Get-Item $exe).Length / 1MB), (Get-Item $exe).Length)
