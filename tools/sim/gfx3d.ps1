# Build and run the jx_3d simulator tests: powershell -ExecutionPolicy Bypass -File tools/sim/gfx3d.ps1 [-Args ...]
#   (own build folder build_3d, so it never races the other simulator builds)
param([string[]]$Args3d)
$cm = "$env:USERPROFILE\.espressif\tools\cmake\3.30.2\bin\cmake.exe"
if (-not (Test-Path $cm)) { $cm = "cmake" }
Push-Location $PSScriptRoot
New-Item -ItemType Directory -Force out | Out-Null
& $cm -S . -B build_3d -G "Visual Studio 17 2022" -A x64 | Out-Null
& $cm --build build_3d --config Release --target gfx3d_demo 2>&1 | Select-String -Pattern "error|warning"
& .\build_3d\Release\gfx3d_demo.exe @Args3d
$code = $LASTEXITCODE
Pop-Location
exit $code
