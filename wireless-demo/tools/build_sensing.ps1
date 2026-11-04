param([switch]$Check, [switch]$Pristine)
$ErrorActionPreference = 'Stop'
$appRoot = Split-Path $PSScriptRoot -Parent
$repoRoot = Split-Path $appRoot -Parent
. (Join-Path $PSScriptRoot 'env.ps1')
$conf = 'wifi.conf;sensing.conf;sensing.local.conf'
$build = Join-Path $appRoot 'build-sensing'
if ($Check) {
    $conf = 'wifi.conf;sensing.conf;sensing.test.conf'
    $build = Join-Path $appRoot 'build-sensing-check'
} elseif (-not (Test-Path -LiteralPath (Join-Path $appRoot 'sensing.local.conf'))) {
    throw 'Run tools/configure_sensing.py first, or use -Check for a dummy-settings compile.'
}
$pristineArgs = @()
if ($Pristine) { $pristineArgs = @('--pristine=always') }
Push-Location $repoRoot
try {
    & west build @pristineArgs -d $build -b 'xiao_esp32s3/esp32s3/procpu/sense' $appRoot -- "-DEXTRA_CONF_FILE=$conf" '-DDTC_OVERLAY_FILE=sensing.overlay'
    if ($LASTEXITCODE -ne 0) { throw 'Zephyr sensing build failed' }
} finally { Pop-Location }
