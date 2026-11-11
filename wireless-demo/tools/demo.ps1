param(
    [Parameter(Mandatory=$true)]
    [ValidateSet('keygen','build','verify','flash','ports','monitor')]
    [string]$Action,
    [string]$Version,
    [string]$Port,
    [switch]$Pristine
)
$ErrorActionPreference = 'Stop'
if (-not $env:ZEPHYR_BASE) {
    $env:ZEPHYR_BASE = Join-Path $env:USERPROFILE 'zephyrproject/zephyr'
}
$workspace = Split-Path $env:ZEPHYR_BASE -Parent
$python = Join-Path $workspace '.venv/Scripts/python.exe'
if (-not (Test-Path -LiteralPath $python)) {
    throw "Workspace Python missing: $python. Set ZEPHYR_BASE first."
}
if (-not $env:ZEPHYR_SDK_INSTALL_DIR) {
    $sdk = Join-Path $env:USERPROFILE 'zephyr-sdk-1.0.1'
    if (Test-Path -LiteralPath $sdk) { $env:ZEPHYR_SDK_INSTALL_DIR = $sdk }
}
$demoArgs = @((Join-Path $PSScriptRoot 'demo.py'), $Action)
if ($Version) { $demoArgs += @('--version', $Version) }
if ($Port) { $demoArgs += @('--port', $Port) }
if ($Pristine) { $demoArgs += '--pristine' }
& $python @demoArgs
exit $LASTEXITCODE
