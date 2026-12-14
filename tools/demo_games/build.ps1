# Builds the demo games: scenes (demo_gen), bytecode (luau-compile), game.json with CRC-32s, and the built-in 3D demo
# embedded into the firmware (firmware/apps/studio/main/game_builtin.h). Normally run by tools/sim/games.ps1.
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\demo_games\build.ps1 -DemoGen <path to demo_gen.exe>
# A game folder on the card = <folder>/game.json + the .j3d scenes + the .luac files (the .luau sources are not needed).
param([Parameter(Mandatory)][string]$DemoGen, [int]$Opt = 1)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = Resolve-Path (Join-Path $here '..\..')
$compiler = Join-Path $root 'tools\luau\bin\luau-compile.exe'
if (-not (Test-Path $compiler)) { throw "luau-compile not found: run tools\luau\build.ps1 once" }

# ---- CRC-32 (zlib), the check the device runs on every file listed in game.json ----
Add-Type -TypeDefinition @"
public static class JxCrc32 {
    public static string OfFile(string path) {
        byte[] b = System.IO.File.ReadAllBytes(path);
        uint crc = 0xFFFFFFFFu;
        foreach (byte x in b) {
            crc ^= x;
            for (int k = 0; k < 8; k++) crc = (crc & 1u) != 0 ? 0xEDB88320u ^ (crc >> 1) : crc >> 1;
        }
        return (crc ^ 0xFFFFFFFFu).ToString("x8");
    }
}
"@
function Get-Crc32([string]$path) { return [JxCrc32]::OfFile($path) }

function Compile-Luau([string]$src, [int]$Debug = 1) {
    $out = [IO.Path]::ChangeExtension($src, '.luac')
    cmd /c "`"$compiler`" --binary -O$Opt -g$Debug `"$src`" > `"$out`""   # cmd's '>' keeps the bytes
    $bytes = [IO.File]::ReadAllBytes($out)
    if ($bytes.Length -eq 0 -or $bytes[0] -eq 0) {
        $msg = if ($bytes.Length -gt 1) { [Text.Encoding]::UTF8.GetString($bytes, 1, $bytes.Length - 1) } else { '' }
        throw "compile error in $(Split-Path $src -Leaf): $msg"
    }
    Write-Host ('  {0,-24} {1,6} bytes' -f (Split-Path $out -Leaf), $bytes.Length)
    return $out
}

# ---- 1. scenes ----
& $DemoGen $here
if ($LASTEXITCODE -ne 0) { throw 'demo_gen failed' }

# ---- 2. generated fixtures (micro:bit conversion, sprite sheet): needs node 22.6+ ----
& node (Join-Path $here 'gen_fixtures.ts')
if ($LASTEXITCODE -ne 0) { throw 'gen_fixtures.ts failed' }

# ---- 3. games: bytecode + game.json ----
# tests\*: simulator fixtures (tools/sim/scripts/game_*.txt) on the bench scene, not games for the card.
# builtin\blank.j3d: an empty scene (sky 0x101014), exported by pc/src-tauri j3d.rs (export_file_from_env).
$games = @(
    @{ folder = 'glowmaze'; name = 'Glowmaze'; author = 'Moth OS demo'; start = 'level1'; scenes = @('level1') },
    @{ folder = 'tests\api'; name = 'Test API'; author = 'sim'; start = 'level'; scenes = @('level') },
    @{ folder = 'tests\err'; name = 'Test error'; author = 'sim'; start = 'level'; scenes = @('level') },
    @{ folder = 'tests\loop'; name = 'Test loop'; author = 'sim'; start = 'level'; scenes = @('level') },
    @{ folder = 'tests\microbit'; name = 'Test micro:bit'; author = 'sim'; start = 'level'; scenes = @('level'); extra = '"coroutines": true, "microbit": true, "sensors": true'; nodebug = @('microbit.luau'); scene = 'blank.j3d' },
    @{ folder = 'tests\mbapi'; name = 'Test micro:bit Python'; author = 'sim'; start = 'level'; scenes = @('level'); extra = '"coroutines": true, "microbit": true'; nodebug = @('microbit.luau'); scene = 'blank.j3d' },
    @{ folder = 'tests\mbio'; name = 'Test micro:bit IO'; author = 'sim'; start = 'level'; scenes = @('level'); extra = '"coroutines": true, "microbit": true, "sensors": true'; nodebug = @('microbit.luau'); scene = 'blank.j3d' },
    @{ folder = 'tests\mbrt'; name = 'Test micro:bit runtime'; author = 'sim'; start = 'level'; scenes = @('level'); extra = '"coroutines": true, "microbit": true'; nodebug = @('microbit.luau'); scene = 'blank.j3d' },
    @{ folder = 'tests\scratch'; name = 'Test Scratch'; author = 'sim'; start = 'level'; scenes = @('level'); extra = '"scratch": true, "sprites": "sprites.jsp"'; data = @('sprites.jsp'); scene = 'blank.j3d'; nodebug = @('main.luau') },
    @{ folder = 'tests\scratchrt'; name = 'Test Scratch runtime'; author = 'sim'; start = 'level'; scenes = @('level'); extra = '"scratch": true'; scene = 'blank.j3d' },
    @{ folder = 'tests\sprites'; name = 'Test sprites'; author = 'sim'; start = 'level'; scenes = @('level'); extra = '"sprites": "sprites.jsp"'; data = @('sprites.jsp') }
)
foreach ($g in $games) {
    $dir = Join-Path $here $g.folder
    # micro:bit programs get the blank scene a micro:bit project gets in Moth Link (dark sky, nothing to draw)
    $sceneFile = if ($g.scene) { $g.scene } else { 'demo.j3d' }
    if ($g.folder -like 'tests*') { Copy-Item (Join-Path $here "builtin\$sceneFile") (Join-Path $dir 'level.j3d') -Force }
    "game $($g.folder):"
    $files = [ordered]@{}
    foreach ($src in Get-ChildItem (Join-Path $dir '*.luau') | Sort-Object Name) {
        $luac = Compile-Luau $src.FullName $(if ($g.nodebug -contains $src.Name) { 0 } else { 1 })
        $files[(Split-Path $luac -Leaf)] = Get-Crc32 $luac
    }
    foreach ($s in $g.scenes) { $files["$s.j3d"] = Get-Crc32 (Join-Path $dir "$s.j3d") }
    foreach ($d in @($g.data | Where-Object { $_ })) { $files[$d] = Get-Crc32 (Join-Path $dir $d) }
    $ex = if ($g.extra) { "  $($g.extra),`n" } else { '' }
    $fl = ($files.Keys | ForEach-Object { "    `"$_`": `"$($files[$_])`"" }) -join ",`n"
    $sc = ($g.scenes | ForEach-Object { "`"$_`"" }) -join ', '
    $json = "{`n  `"name`": `"$($g.name)`",`n  `"author`": `"$($g.author)`",`n  `"version`": 1,`n  `"start`": `"$($g.start)`",`n" +
            "  `"script`": `"main.luac`",`n  `"scenes`": [$sc],`n$ex  `"files`": {`n$fl`n  }`n}`n"
    [IO.File]::WriteAllText((Join-Path $dir 'game.json'), $json, (New-Object Text.UTF8Encoding $false))
    foreach ($k in $files.Keys) { '  {0,-24} crc {1}' -f $k, $files[$k] }
}

# ---- 4. Code samples (/janus/code/*.luac) ----
"code:"
foreach ($src in Get-ChildItem (Join-Path $here 'code\*.luau') | Sort-Object Name) { Compile-Luau $src.FullName | Out-Null }

# ---- 5. the built-in 3D demo -> firmware header ----
"builtin:"
$luac = Compile-Luau (Join-Path $here 'builtin\demo.luau')
function To-CArray([byte[]]$b) {
    $sb = New-Object Text.StringBuilder
    for ($i = 0; $i -lt $b.Length; $i++) {
        if ($i % 24 -eq 0) { [void]$sb.Append("`n    ") }
        [void]$sb.Append(('0x{0:x2},' -f $b[$i]))
    }
    return $sb.ToString()
}
$scene = [IO.File]::ReadAllBytes((Join-Path $here 'builtin\demo.j3d'))
$code = [IO.File]::ReadAllBytes($luac)
$h = "// GENERATED by tools/demo_games/build.ps1 - do not edit.`n" +
     "// STUDIO `"3D`": the built-in demo = the bench scene (demo.j3d, $($scene.Length) bytes) + builtin/demo.luau ($($code.Length) bytes of bytecode).`n" +
     "#pragma once`n#include <stdint.h>`n`nnamespace studio::game {`n`n" +
     "static const uint8_t kBuiltinScene[$($scene.Length)] = {$(To-CArray $scene)`n};`n`n" +
     "static const uint8_t kBuiltinCode[$($code.Length)] = {$(To-CArray $code)`n};`n`n}  // namespace studio::game`n"
$hp = Join-Path $root 'firmware\apps\studio\main\game_builtin.h'
[IO.File]::WriteAllText($hp, $h, (New-Object Text.UTF8Encoding $false))
"  game_builtin.h: scene $($scene.Length) B + bytecode $($code.Length) B"
