# Build and run the jx_core host tests (timer, reminders, storage)
$cm = "$env:USERPROFILE\.espressif\tools\cmake\3.30.2\bin\cmake.exe"
if (-not (Test-Path $cm)) { $cm = "cmake" }
Push-Location $PSScriptRoot
& $cm -S . -B build_core -G "Visual Studio 17 2022" -A x64 | Out-Null
& $cm --build build_core --config Release --target core_test 2>&1 | Select-String -Pattern "error|warning C"
& .\build_core\Release\core_test.exe
$code = $LASTEXITCODE
Pop-Location
exit $code
