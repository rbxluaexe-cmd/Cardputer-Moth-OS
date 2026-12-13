# Build linksim (the JXL1 link protocol simulator).  Run:  tools\sim\linksim\build\Release\linksim.exe [--help]
$cm = "$env:USERPROFILE\.espressif\tools\cmake\3.30.2\bin\cmake.exe"
if (-not (Test-Path $cm)) { $cm = "cmake" }
Push-Location $PSScriptRoot
& $cm -S . -B build -G "Visual Studio 17 2022" -A x64 | Out-Null
& $cm --build build --config Release 2>&1 | Select-String -Pattern "error|warning C"
$code = $LASTEXITCODE
Pop-Location
exit $code
