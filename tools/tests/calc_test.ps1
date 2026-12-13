# Builds and runs the calculator engine unit tests with MSVC (cl found through vswhere).
#   powershell -ExecutionPolicy Bypass -File tools\tests\calc_test.ps1
$ErrorActionPreference = 'Stop'
$root = Resolve-Path (Join-Path $PSScriptRoot '..\..')
$app = Join-Path $root 'firmware\apps\school\main'
$out = Join-Path $PSScriptRoot 'build_calc'
New-Item -ItemType Directory -Force $out | Out-Null
$vsw = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vsw -latest -products * -property installationPath
if (-not $vs) { Write-Host 'Visual Studio not found'; exit 2 }
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$exe = Join-Path $out 'calc_engine_test.exe'
$cmd = "set `"PATH=%PATH%;C:\Program Files (x86)\Microsoft Visual Studio\Installer`" && `"$vcvars`" >nul && cl /nologo /W4 /O2 /EHsc /D_CRT_SECURE_NO_WARNINGS /I`"$app`" /Fo`"$out\\`" /Fe`"$exe`" `"$PSScriptRoot\calc_engine_test.cpp`" `"$app\calc_engine.cpp`""
cmd /c $cmd
if ($LASTEXITCODE -ne 0) { Write-Host 'BUILD FAILED'; exit 1 }
& $exe
exit $LASTEXITCODE
