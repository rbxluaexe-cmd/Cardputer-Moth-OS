# Build and run the jx_core host tests (timer, reminders, storage, moth.conf parser, status light colour editor).
# CMake picks the newest Visual Studio it knows (VS 2022 with the ESP-IDF cmake 3.30, VS 2026 with a newer cmake).
$cm = "$env:USERPROFILE\.espressif\tools\cmake\3.30.2\bin\cmake.exe"
if (-not (Test-Path $cm)) { $cm = "cmake" }
Push-Location $PSScriptRoot
& $cm -S . -B build_core -A x64 | Out-Null
$out = & $cm --build build_core --config Release --target core_test userconf_test led_preview 2>&1
$out | Select-String -Pattern "error|warning C"
if ($LASTEXITCODE -ne 0) { Pop-Location; "BUILD FAILED"; exit 1 }
& .\build_core\Release\core_test.exe
$code = $LASTEXITCODE
& .\build_core\Release\userconf_test.exe
if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE }
New-Item -ItemType Directory -Force out | Out-Null
& .\build_core\Release\led_preview.exe
if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE }
Pop-Location
exit $code
