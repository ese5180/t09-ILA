# Dot-source once in a PowerShell terminal, then use normal west commands.
param([string]$Port)
$ErrorActionPreference = 'Stop'
if (-not $env:ZEPHYR_BASE) {
    $env:ZEPHYR_BASE = Join-Path $env:USERPROFILE 'zephyrproject/zephyr'
}
$workspace = Split-Path $env:ZEPHYR_BASE -Parent
$scripts = Join-Path $workspace '.venv/Scripts'
$python = Join-Path $scripts 'python.exe'
if (-not (Test-Path -LiteralPath $python)) { throw "Missing workspace Python: $python" }
$env:PATH = "$scripts;$env:PATH"
if (-not $env:ZEPHYR_SDK_INSTALL_DIR) {
    $env:ZEPHYR_SDK_INSTALL_DIR = Join-Path $env:USERPROFILE 'zephyr-sdk-1.0.1'
}
# A per-terminal local-config copy avoids changing defaults for other projects.
$configDirectory = Join-Path (Split-Path $PSScriptRoot -Parent) 'artifacts'
New-Item -ItemType Directory -Path $configDirectory -Force | Out-Null
$env:WEST_CONFIG_LOCAL = Join-Path $configDirectory 'west-terminal.ini'
Copy-Item -LiteralPath (Join-Path $workspace '.west/config') -Destination $env:WEST_CONFIG_LOCAL -Force
& $python -m west config --local build.sysbuild true
if ($LASTEXITCODE -ne 0) { throw 'Could not set the terminal sysbuild default' }
if ($Port) {
    $env:ESPTOOL_PORT = $Port
} else {
    $ports = & $python -c "from serial.tools.list_ports import comports; print('\n'.join(p.device for p in comports() if p.vid == 0x303a))"
    if (@($ports).Count -eq 1 -and $ports) { $env:ESPTOOL_PORT = $ports.Trim() }
    else { Write-Warning 'Specify -Port COMxx if more than one board is attached or none is detected.' }
}
Write-Host "Zephyr: $env:ZEPHYR_BASE"
Write-Host "USB port: $env:ESPTOOL_PORT; sysbuild enabled for this terminal"
