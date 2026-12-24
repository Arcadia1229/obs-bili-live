param([string]$ZigPath = "zig", [string]$ObsBin)
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$ZigPath = (Get-Command $ZigPath).Source
$Work = Join-Path $Root ("build\test-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $Work | Out-Null
Push-Location $Work
try {
    # Isolate the profile path before compiling the test executable.
    $Source = Get-Content (Join-Path $Root "src\bili_api.cpp") -Raw -Encoding UTF8
    $Start = $Source.IndexOf("std::string BiliApi::GetConfigPath()")
    $End = $Source.IndexOf("bool BiliApi::LoadCredentials")
    if ($Start -lt 0 -or $End -le $Start) { throw "Cannot isolate test credentials" }
    $Source.Substring(0, $Start) + 'std::string BiliApi::GetConfigPath() { return "fixture.ini"; }' +
        $Source.Substring($End) | Set-Content api.cpp -Encoding UTF8
    & $ZigPath cc -target x86_64-windows-gnu -c "$Root\src\qrcodegen.c" -o qrcodegen.o
    if ($LASTEXITCODE) { throw "QR code build failed" }
    & $ZigPath c++ -target x86_64-windows-gnu -std=c++17 -O1 "-I$Root\src" api.cpp "$PSScriptRoot\check.cpp" qrcodegen.o -lcrypt32 -lwinhttp -lshell32 -luser32 -o check.exe
    if ($LASTEXITCODE) { throw "Test build failed" }
    & .\check.exe
    if ($LASTEXITCODE) { throw "Checks failed" }
    if ($ObsBin) {
        & $ZigPath c++ -target x86_64-windows-gnu -std=c++17 -O1 "-I$Root\src" api.cpp "$PSScriptRoot\qr.cpp" qrcodegen.o -lcrypt32 -lwinhttp -lshell32 -luser32 -o qr.exe
        if ($LASTEXITCODE) { throw "QR test build failed" }
        $oldPath, $oldPlatform, $oldPlugins = $env:PATH, $env:QT_QPA_PLATFORM, $env:QT_QPA_PLATFORM_PLUGIN_PATH
        try {
            $env:PATH = "$ObsBin;$oldPath"
            $env:QT_QPA_PLATFORM = "minimal"
            $env:QT_QPA_PLATFORM_PLUGIN_PATH = Join-Path $ObsBin "platforms"
            & .\qr.exe
            if ($LASTEXITCODE) { throw "QR repaint failed" }
        } finally {
            $env:PATH, $env:QT_QPA_PLATFORM, $env:QT_QPA_PLATFORM_PLUGIN_PATH = $oldPath, $oldPlatform, $oldPlugins
        }
    }
} finally {
    Pop-Location
}
