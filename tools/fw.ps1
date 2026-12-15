# JANUS firmware helper (lead only for 'flash').
#   powershell -ExecutionPolicy Bypass -File tools\fw.ps1 build menu school studio
#   powershell -ExecutionPolicy Bypass -File tools\fw.ps1 flash menu school studio
#   powershell -ExecutionPolicy Bypass -File tools\fw.ps1 all          (build + flash all three)
#   powershell -ExecutionPolicy Bypass -File tools\fw.ps1 build moth / flash moth   (Moth OS Lite, one system)
# Serial port: -Port COM5, or set the MOTH_PORT environment variable; COM7 otherwise.
param([Parameter(Position = 0)][string]$Action = 'build',
      [string]$Port = $(if ($env:MOTH_PORT) { $env:MOTH_PORT } else { 'COM7' }),
      [Parameter(ValueFromRemainingArguments)][string[]]$Apps)
$ErrorActionPreference = 'Continue'
# idf.py silently does nothing when it sees Git Bash's MSYSTEM (inherited when called from bash)
Remove-Item Env:MSYSTEM -ErrorAction SilentlyContinue
$root = Split-Path -Parent $PSScriptRoot
$idf = Join-Path $PSScriptRoot 'idf.ps1'
$offsets = @{ school = '0x190000'; studio = '0x390000' }
if ($Action -eq 'all') { $Action = 'buildflash'; $Apps = @('menu', 'school', 'studio') }
if (-not $Apps) { $Apps = @('menu') }

function Build-App($app) {
    $dir = Join-Path $root "firmware\apps\$app"
    $log = Join-Path $env:TEMP "janus_build_$app.log"
    $sw = [Diagnostics.Stopwatch]::StartNew()
    # ESP-IDF reads sdkconfig.common / sdkconfig.defaults only when it creates sdkconfig: an existing sdkconfig
    # silently keeps the old values. Regenerate it when a defaults file changed after it was made.
    $cfg = "$dir\sdkconfig"
    if (Test-Path $cfg) {
        $t = (Get-Item $cfg).LastWriteTimeUtc
        $newer = @("$root\firmware\sdkconfig.common", "$dir\sdkconfig.defaults") | Where-Object { (Test-Path $_) -and (Get-Item $_).LastWriteTimeUtc -gt $t }
        if ($newer) { "  {0}: settings changed ({1}), regenerating sdkconfig" -f $app, (($newer | Split-Path -Leaf) -join ', '); Remove-Item $cfg }
    }
    if (-not (Test-Path "$dir\build\CMakeCache.txt")) {
        & powershell -NoProfile -ExecutionPolicy Bypass -File $idf -C $dir -B "$dir\build" set-target esp32s3 *> $log
    }
    & powershell -NoProfile -ExecutionPolicy Bypass -File $idf -C $dir -B "$dir\build" build *> $log
    $ok = $LASTEXITCODE -eq 0
    Select-String -Path $log -Pattern 'error:|warning: |binary size' | ForEach-Object {
        $l = $_.Line -replace ('^.*?' + [regex]::Escape(($root -replace '\\','/') + '/') + '(firmware/)'), '$1'; '  ' + $l.Substring(0, [Math]::Min(220, $l.Length)) }
    "{0,-7} build {1} in {2}s (log: {3})" -f $app, $(if ($ok) { 'OK' } else { 'FAILED' }), [int]$sw.Elapsed.TotalSeconds, $log
    if (-not $ok) { exit 1 }
}

function Flash-App($app) {
    $b = Join-Path $root "firmware\apps\$app\build"
    $log = Join-Path $env:TEMP "janus_flash_$app.log"
    Push-Location $b
    if ($app -eq 'menu' -or $app -eq 'moth') {
        # menu: bootloader + partition table + boot menu (dual-boot edition). moth: bootloader + partition table + the
        # Lite system. Each replaces the other edition's bootloader and table; /data and settings stay.
        cmd /c "esptool --port $Port --chip esp32s3 --baud 921600 write-flash @flash_args > `"$log`" 2>&1"
    } else {
        cmd /c "esptool --port $Port --chip esp32s3 --baud 921600 write-flash --flash-mode dio --flash-freq 80m --flash-size 8MB $($offsets[$app]) janus_$app.bin > `"$log`" 2>&1"
    }
    $code = $LASTEXITCODE
    Pop-Location
    "{0,-7} flash {1}" -f $app, $(if ($code -eq 0) { 'OK' } else { "FAILED (see $log)" })
    if ($code -ne 0) { exit 1 }
}

foreach ($a in $Apps) { if ($Action -match 'build') { Build-App $a } }
foreach ($a in $Apps) { if ($Action -match 'flash') { Flash-App $a } }
