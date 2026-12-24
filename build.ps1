param(
    [string]$ZigPath = "zig"
)
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$BuildDir = Join-Path $Root "build"
New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null

& $ZigPath cc -target x86_64-windows-gnu -O2 -c (Join-Path $Root "src\qrcodegen.c") -o (Join-Path $BuildDir "qrcodegen.o")
if ($LASTEXITCODE -ne 0) { throw "Failed to compile qrcodegen.c" }

& $ZigPath c++ -target x86_64-windows-gnu -std=c++17 -O2 -shared -Wall -Wextra `
    -o (Join-Path $BuildDir "obs-bili-live.dll") `
    (Join-Path $Root "src\plugin_main.cpp") `
    (Join-Path $Root "src\bili_api.cpp") `
    (Join-Path $BuildDir "qrcodegen.o") `
    -lcrypt32 -lwinhttp -lshell32 -luser32
if ($LASTEXITCODE -ne 0) { throw "Failed to compile obs-bili-live.dll" }

Write-Host "Built: $(Join-Path $BuildDir 'obs-bili-live.dll')"
