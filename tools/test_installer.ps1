# Installs dist\Moth-Link-setup.exe silently for the current user, starts the app, checks it stays up with a
# window, then closes it. Writes the result to shots\installer_test.txt. Run it in a real terminal (not a sandbox).
$ErrorActionPreference = 'Continue'
$root = Split-Path -Parent $PSScriptRoot
New-Item -ItemType Directory -Force "$root\shots" | Out-Null
$out = "$root\shots\installer_test.txt"
$log = @("installer test $(Get-Date -Format s)")
$setup = "$root\dist\Moth-Link-setup.exe"
$p = Start-Process $setup -ArgumentList '/S' -PassThru -Wait
$log += "setup exit code: $($p.ExitCode)"
$keys = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*', 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*'
$entry = Get-ItemProperty $keys -ErrorAction SilentlyContinue | Where-Object { ($_.DisplayName -like 'Moth Link*' -or $_.DisplayName -like 'JANUS*') } | Select-Object -First 1
if ($entry) {
    $log += "installed: $($entry.DisplayName) $($entry.DisplayVersion) at $($entry.InstallLocation)"
    $dir = $entry.InstallLocation.Trim('"')
} else {
    $log += 'no uninstall entry found'
    $dir = Join-Path $env:LOCALAPPDATA 'Moth Link'
}
$exe = Get-ChildItem $dir -Filter *.exe -ErrorAction SilentlyContinue | Where-Object { $_.Name -notlike 'uninstall*' } | Select-Object -First 1
if ($exe) {
    $log += "app exe: $($exe.FullName) ($($exe.Length) bytes)"
    $app = Start-Process $exe.FullName -PassThru
    Start-Sleep -Seconds 8
    $app.Refresh()
    if ($app.HasExited) { $log += "APP EXITED with code $($app.ExitCode)" }
    else {
        $log += "app running after 8 s, window title: '$($app.MainWindowTitle)', memory $([int]($app.WorkingSet64/1MB)) MB"
        $app.CloseMainWindow() | Out-Null
        Start-Sleep -Seconds 2
        if (-not $app.HasExited) { Stop-Process -Id $app.Id -Force }
        $log += 'app closed'
    }
    $lnk = Get-ChildItem "$env:APPDATA\Microsoft\Windows\Start Menu\Programs" -Recurse -Include 'Moth Link*.lnk','JANUS*.lnk' -ErrorAction SilentlyContinue | Select-Object -First 1
    $log += "start menu shortcut: $(if ($lnk) { $lnk.FullName } else { 'none' })"
} else { $log += "no app exe in $dir" }
$log | Set-Content -Encoding utf8 $out
$log
