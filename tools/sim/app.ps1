# Build and run the app simulator for one SCHOOL app:
#   powershell -ExecutionPolicy Bypass -File tools\sim\app.ps1 -App calc -Script tools\sim\scripts\calc_basic.txt
# Each app has its own build folder (build_<app>), so several apps can be built at the same time.
# Screenshots: tools/sim/out/app_<app>_<name>.png
param([Parameter(Mandatory)][string]$App, [string]$Script = '', [switch]$BuildOnly)
$cm = "$env:USERPROFILE\.espressif\tools\cmake\3.30.2\bin\cmake.exe"
if (-not (Test-Path $cm)) { $cm = "cmake" }
Push-Location $PSScriptRoot
New-Item -ItemType Directory -Force out | Out-Null
$b = "build_$App"
& $cm -S . -B $b -G "Visual Studio 17 2022" -A x64 "-DSIM_APPS=$App" | Out-Null
$out = & $cm --build $b --config Release --target app_sim 2>&1
$errs = $out | Select-String -Pattern "error|warning C" | Where-Object { $_.Line -notmatch 'jx_gfx|jx_assets' }
$errs | ForEach-Object { $_.Line }
if ($LASTEXITCODE -ne 0) { Pop-Location; "BUILD FAILED"; exit 1 }
"build OK"
Pop-Location
if (-not $BuildOnly -and $Script) {
    $s = Resolve-Path $Script
    & "$PSScriptRoot\$b\Release\app_sim.exe" $App $s
    exit $LASTEXITCODE
}
