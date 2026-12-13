# Build and run the simulator:  powershell tools/sim/build.ps1 [-Gfx]
#   default: builds everything and renders the UI gallery (tools/sim/out/gallery_*.png)
#   -Gfx   : also runs the renderer self-test / benchmark (gfx_demo)
param([switch]$Gfx)
$cm = "$env:USERPROFILE\.espressif\tools\cmake\3.30.2\bin\cmake.exe"
if (-not (Test-Path $cm)) { $cm = "cmake" }
Push-Location $PSScriptRoot
New-Item -ItemType Directory -Force out | Out-Null
& $cm -S . -B build -G "Visual Studio 17 2022" -A x64 | Out-Null
& $cm --build build --config Release 2>&1 | Select-String -Pattern "error|warning"
if ($Gfx) { & .\build\Release\gfx_demo.exe }
& .\build\Release\ui_gallery.exe
Pop-Location
