# Build and run the IR host tests (encoders, the code database, the .ir file reader): tools/ir/ir_test.cpp.
# The CMake project is tools/sim (it needs ref/luau like the other host tests).
$cm = "$env:USERPROFILE\.espressif\tools\cmake\3.30.2\bin\cmake.exe"
if (-not (Test-Path $cm)) { $cm = "cmake" }
$sim = Join-Path $PSScriptRoot "..\sim"
Push-Location $sim
& $cm -S . -B build_ir -A x64 | Out-Null
$out = & $cm --build build_ir --config Release --target ir_test 2>&1
$out | Select-String -Pattern "error|warning C"
if ($LASTEXITCODE -ne 0) { Pop-Location; "BUILD FAILED"; exit 1 }
& .\build_ir\Release\ir_test.exe $env:TEMP
$code = $LASTEXITCODE
Pop-Location
exit $code
