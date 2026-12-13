# STUDIO Games / Code / 3D in the simulator (phase 6 task C). 32-bit build (build_game32) so the object sizes and the
# memory numbers match the ESP32-S3. Builds demo_gen, rebuilds the demo games (tools/demo_games/build.ps1), builds
# app_sim with SIM_APPS=game;media, then runs every tools/sim/scripts/game_*.txt (or the one given).
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\sim\games.ps1 [-Script tools\sim\scripts\game_play.txt]
# Screenshots: tools/sim/out/app_game_<name>.png
param([string]$Script = '', [switch]$BuildOnly)
$cm = "$env:USERPROFILE\.espressif\tools\cmake\3.30.2\bin\cmake.exe"
if (-not (Test-Path $cm)) { $cm = "cmake" }
Push-Location $PSScriptRoot
New-Item -ItemType Directory -Force out | Out-Null
$b = "build_game32"
& $cm -S . -B $b -G "Visual Studio 17 2022" -A Win32 "-DSIM_APPS=game;media" | Out-Null
$out = & $cm --build $b --config Release --target demo_gen 2>&1
if ($LASTEXITCODE -ne 0) { $out | Select-String -Pattern "error" | ForEach-Object { $_.Line }; Pop-Location; "BUILD FAILED (demo_gen)"; exit 1 }
& powershell -NoProfile -ExecutionPolicy Bypass -File ..\demo_games\build.ps1 -DemoGen "$PSScriptRoot\$b\Release\demo_gen.exe"
if ($LASTEXITCODE -ne 0) { Pop-Location; "DEMO GAMES FAILED"; exit 1 }
$out = & $cm --build $b --config Release --target app_sim 2>&1
$errs = $out | Select-String -Pattern "error|warning C" | Where-Object { $_.Line -notmatch 'jx_gfx|jx_assets|jx_ui|jx_luau\\|ref\\luau' }
$errs | ForEach-Object { $_.Line }
if ($LASTEXITCODE -ne 0) { Pop-Location; "BUILD FAILED"; exit 1 }
"build OK"
Pop-Location
if ($BuildOnly) { exit 0 }
$scripts = if ($Script) { @(Resolve-Path $Script) } else { Get-ChildItem "$PSScriptRoot\scripts\game_*.txt" | Sort-Object Name | ForEach-Object { $_.FullName } }
$fail = 0
foreach ($s in $scripts) {
    "==== $(Split-Path $s -Leaf)"
    & "$PSScriptRoot\$b\Release\app_sim.exe" game $s
    if ($LASTEXITCODE -ne 0) { $fail++ }
}
if ($fail) { "$fail script(s) FAILED"; exit 1 }
"all game scripts passed"
