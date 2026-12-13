# Luau on the PC side.
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\luau\build.ps1            build luau-compile (once) + compile tests
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\luau\build.ps1 -Test      ... + build luau_sim (32-bit) and run the tests
#   -Rebuild   rebuild luau-compile even if tools\luau\bin\luau-compile.exe exists
#   -Opt N     luau-compile optimisation level (default 1, the luau-compile default; 2 inlines more, bigger bytecode)
#
# luau-compile comes from ref\luau (the SAME commit as the device VM, so the bytecode version always matches).
# Only its own target and dependencies are built (Luau.Compile.CLI), with CMake + MSVC (Visual Studio 2022 Build Tools).
# Tests: tools\luau\tests\*.luau -> *.luac next to them (luau-compile --binary -O<Opt> -g1: line numbers in errors).
param([switch]$Test, [switch]$Rebuild, [int]$Opt = 1)
$ErrorActionPreference = 'Stop'

$here = $PSScriptRoot
$root = Resolve-Path (Join-Path $here '..\..')
$luauSrc = Join-Path $root 'ref\luau'
$bin = Join-Path $here 'bin'
$compiler = Join-Path $bin 'luau-compile.exe'

$cmake = "$env:USERPROFILE\.espressif\tools\cmake\3.30.2\bin\cmake.exe"
if (-not (Test-Path $cmake)) {
    $c = Get-Command cmake -ErrorAction SilentlyContinue
    if (-not $c) { throw 'cmake not found (expected the ESP-IDF one at %USERPROFILE%\.espressif\tools\cmake\3.30.2)' }
    $cmake = $c.Source
}
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if ((Test-Path $vswhere) -and -not (& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath)) {
    throw 'MSVC (Visual Studio 2022 C++ build tools) not found'
}

if ($Rebuild -or -not (Test-Path $compiler)) {
    $bdir = Join-Path $here 'build_compiler'
    & $cmake -S $luauSrc -B $bdir -G 'Visual Studio 17 2022' -A x64 -DLUAU_BUILD_TESTS=OFF -DLUAU_BUILD_CLI=ON | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'cmake configure of ref\luau failed' }
    & $cmake --build $bdir --config Release --target Luau.Compile.CLI --parallel 8 | Select-String -Pattern 'error|warning C' | ForEach-Object { $_.Line }
    if ($LASTEXITCODE -ne 0) { throw 'luau-compile build failed' }
    New-Item -ItemType Directory -Force $bin | Out-Null
    Copy-Item (Join-Path $bdir 'Release\luau-compile.exe') $compiler -Force
    "luau-compile built: $compiler"
}

# compile the tests (cmd's '>' keeps the bytes; PowerShell's would re-encode them as text)
$tests = Join-Path $here 'tests'
$luacs = @()
foreach ($f in Get-ChildItem (Join-Path $tests '*.luau') | Sort-Object Name) {
    $out = [IO.Path]::ChangeExtension($f.FullName, '.luac')
    cmd /c "`"$compiler`" --binary -O$Opt -g1 `"$($f.FullName)`" > `"$out`""
    $bytes = [IO.File]::ReadAllBytes($out)
    if ($LASTEXITCODE -ne 0 -or $bytes.Length -eq 0 -or $bytes[0] -eq 0) {
        $msg = if ($bytes.Length -gt 1) { [Text.Encoding]::UTF8.GetString($bytes, 1, $bytes.Length - 1) } else { '' }
        throw "compile error in $($f.Name): $msg"
    }
    '{0,-30} {1,6} bytes (bytecode v{2})' -f $f.Name, $bytes.Length, $bytes[0]
    $luacs += $out
}

if ($Test) {
    $sdir = Join-Path $here 'build_sim32'
    & $cmake -S (Join-Path $here 'sim') -B $sdir -G 'Visual Studio 17 2022' -A Win32 | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'cmake configure of luau_sim failed' }
    & $cmake --build $sdir --config Release --target luau_sim --parallel 8 | Select-String -Pattern 'error|warning C' | ForEach-Object { $_.Line }
    if ($LASTEXITCODE -ne 0) { throw 'luau_sim build failed' }
    $sim = Join-Path $sdir 'Release\luau_sim.exe'
    & $sim --libs --check @luacs
    exit $LASTEXITCODE
}
