# Runs idf.py with the ESP-IDF v5.5 environment (used by fw.ps1).
# Installed somewhere else? Set IDF_PATH / IDF_TOOLS_PATH before calling.
# Tool folders are found by globbing, so any v5.5.x tool set installed by the ESP-IDF installer works.
if (-not $env:IDF_PATH) { $env:IDF_PATH = 'C:\Espressif\esp-idf-v5.5.6' }
if (-not $env:IDF_TOOLS_PATH) { $env:IDF_TOOLS_PATH = Join-Path $env:USERPROFILE '.espressif' }
if (-not (Test-Path "$env:IDF_PATH\tools\idf.py")) { Write-Error "ESP-IDF not found at $env:IDF_PATH (set IDF_PATH)"; exit 1 }
$env:ESP_IDF_VERSION = '5.5'
if (-not $env:IDF_CCACHE_ENABLE) { $env:IDF_CCACHE_ENABLE = '1' }
$t = "$env:IDF_TOOLS_PATH\tools"

# Newest installed version folder of a tool, plus an optional sub-path inside it.
function Find-Tool([string]$name, [string]$sub = '') {
    $d = Get-ChildItem -Directory "$t\$name" -ErrorAction SilentlyContinue | Sort-Object Name -Descending | Select-Object -First 1
    if (-not $d) { return $null }
    if ($sub) { return (Join-Path $d.FullName $sub) }
    return $d.FullName
}
# The single sub-folder inside a tool's version folder (ccache, dfu-util name theirs after the version).
function Find-Inner([string]$name) {
    $v = Find-Tool $name
    if (-not $v) { return $null }
    $i = Get-ChildItem -Directory $v -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($i) { return $i.FullName }
    return $v
}

if (-not $env:IDF_PYTHON_ENV_PATH) {
    $py = Get-ChildItem -Directory "$env:IDF_TOOLS_PATH\python_env" -Filter 'idf5.5_py*' -ErrorAction SilentlyContinue |
        Sort-Object Name -Descending | Select-Object -First 1
    if ($py) { $env:IDF_PYTHON_ENV_PATH = $py.FullName }
}
$rom = Find-Tool 'esp-rom-elfs'
if ($rom) { $env:ESP_ROM_ELF_DIR = "$rom\" }
$ocd = Find-Tool 'openocd-esp32' 'openocd-esp32'
if ($ocd) { $env:OPENOCD_SCRIPTS = "$ocd\share\openocd\scripts" }

$env:PATH = (@(
    "$env:IDF_PATH\components\espcoredump"
    "$env:IDF_PATH\components\partition_table"
    "$env:IDF_PATH\components\app_update"
    (Find-Tool 'xtensa-esp-elf-gdb' 'xtensa-esp-elf-gdb\bin')
    (Find-Tool 'xtensa-esp-elf' 'xtensa-esp-elf\bin')
    (Find-Tool 'riscv32-esp-elf' 'riscv32-esp-elf\bin')
    (Find-Tool 'esp32ulp-elf' 'esp32ulp-elf\bin')
    (Find-Tool 'cmake' 'bin')
    $(if ($ocd) { "$ocd\bin" })
    (Find-Tool 'ninja')
    (Find-Tool 'idf-exe')
    (Find-Inner 'ccache')
    (Find-Inner 'dfu-util')
    "$env:IDF_PYTHON_ENV_PATH\Scripts"
    "$env:IDF_PATH\tools"
    $env:PATH
) | Where-Object { $_ }) -join ';'
python "$env:IDF_PATH\tools\idf.py" @args
exit $LASTEXITCODE
