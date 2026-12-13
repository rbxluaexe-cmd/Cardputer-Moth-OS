# Runs idf.py with the ESP-IDF v5.5.6 environment (used by fw.ps1).
# Installed somewhere else? Set IDF_PATH / IDF_TOOLS_PATH before calling.
if (-not $env:IDF_PATH) { $env:IDF_PATH = 'C:\Espressif\esp-idf-v5.5.6' }
if (-not $env:IDF_TOOLS_PATH) { $env:IDF_TOOLS_PATH = Join-Path $env:USERPROFILE '.espressif' }
$env:ESP_IDF_VERSION = '5.5'
$env:IDF_CCACHE_ENABLE = '1'
$env:IDF_PYTHON_ENV_PATH = "$env:IDF_TOOLS_PATH\python_env\idf5.5_py3.11_env"
$t = "$env:IDF_TOOLS_PATH\tools"
$env:ESP_ROM_ELF_DIR = "$t\esp-rom-elfs\20260528\"
$env:OPENOCD_SCRIPTS = "$t\openocd-esp32\v0.12.0-esp32-20260831\openocd-esp32\share\openocd\scripts"
$env:PATH = @(
    "$env:IDF_PATH\components\espcoredump"
    "$env:IDF_PATH\components\partition_table"
    "$env:IDF_PATH\components\app_update"
    "$t\xtensa-esp-elf-gdb\17.1_20260402\xtensa-esp-elf-gdb\bin"
    "$t\xtensa-esp-elf\esp-14.2.0_20260121\xtensa-esp-elf\bin"
    "$t\riscv32-esp-elf\esp-14.2.0_20260121\riscv32-esp-elf\bin"
    "$t\esp32ulp-elf\2.38_20240113\esp32ulp-elf\bin"
    "$t\cmake\3.30.2\bin"
    "$t\openocd-esp32\v0.12.0-esp32-20260831\openocd-esp32\bin"
    "$t\ninja\1.12.1"
    "$t\idf-exe\1.0.3"
    "$t\ccache\4.12.1\ccache-4.12.1-windows-x86_64"
    "$t\dfu-util\0.11\dfu-util-0.11-win64"
    "$env:IDF_PYTHON_ENV_PATH\Scripts"
    "$env:IDF_PATH\tools"
    $env:PATH
) -join ';'
python "$env:IDF_PATH\tools\idf.py" @args
exit $LASTEXITCODE
