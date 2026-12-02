param(
    [Parameter(Mandatory)][string] $Mame,
    [Parameter(Mandatory)][string] $Flash,
    [Parameter(Mandatory)][string] $McuRom,
    [switch] $DmcControl,
    [switch] $Trace
)

$ErrorActionPreference = 'Stop'
$mamePath = (Resolve-Path -LiteralPath $Mame).ProviderPath
$flashPath = (Resolve-Path -LiteralPath $Flash).ProviderPath
$mcuPath = (Resolve-Path -LiteralPath $McuRom).ProviderPath
if ($flashPath -eq $mcuPath) { throw 'Supply separate SPI flash and MCU ROM files.' }
if ((Get-Item -LiteralPath $flashPath).Length -ne 0x800000 -or
    (Get-Item -LiteralPath $mcuPath).Length -ne 0x10000) {
    throw 'The current GPCE4 probe requires an 8 MiB SPI flash and a 64 KiB MCU ROM.'
}
if ($DmcControl) {
    if ((Get-FileHash -LiteralPath $flashPath -Algorithm SHA1).Hash -ne 'ebae139f708d36151efcaf2db7c329c6614d7e68' -or
        (Get-FileHash -LiteralPath $mcuPath -Algorithm SHA1).Hash -ne '78c11913e8ebd89a64b575d85bfe9b37aafb3bc0') {
        throw 'The control run requires the original Digital Monster Color Ver. 1 ROM pair.'
    }
} else {
    & (Join-Path $PSScriptRoot 'penc1-firmware-check.ps1') -Flash $flashPath -McuRom $mcuPath
}

$workspace = Split-Path -Parent $PSScriptRoot
$run = Join-Path $workspace ('build-digimon/gpce4-boot-' + [Guid]::NewGuid().ToString('N'))
$roms = Join-Path $run 'roms'
$set = Join-Path $roms 'digicolr'
New-Item -ItemType Directory -Path $set -Force | Out-Null
Copy-Item -LiteralPath $flashPath -Destination (Join-Path $set 'dmc_v1_base.bin')
Copy-Item -LiteralPath $mcuPath -Destination (Join-Path $set 'internal_rom_221017a.bin')

$probe = Join-Path $PSScriptRoot 'digicolr-mame-probe.lua'
if ($Trace) {
    Copy-Item -LiteralPath $probe -Destination (Join-Path $run 'lcd-probe.lua')
    $probe = Join-Path $PSScriptRoot 'gpce4-register-trace.lua'
}
$log = Join-Path $run 'boot.log'
Push-Location $run
try {
    & $mamePath digicolr -rompath $roms -noreadconfig -skip_gameinfo -video none -sound none `
        -seconds_to_run 12 -nothrottle -autoboot_delay 0 -autoboot_script $probe *> $log
    $code = $LASTEXITCODE
} finally {
    Pop-Location
}

$content = Get-Content -LiteralPath $log
$checkpoints = @($content | Where-Object { $_ -match '^LCD frame=\d+ 96x96 samples=9216 differing=[1-9]\d* changed=true$' })
$checkpoints
Write-Output "MAME exit $code. Local log: $log"
if ($Trace) {
    if ($content -notcontains 'BUS_TRACE_COMPLETE') { throw 'The GPCE4 bus trace did not complete.' }
    $content | Where-Object { $_ -like 'BUS_TOTAL *' }
}
if ($code -ne 0 -or $checkpoints.Count -lt 2) {
    throw 'The probe did not produce two different nonuniform LCD checkpoints.'
}
if (!$DmcControl) {
    Write-Output 'The candidate produced LCD output with the DMC driver. Inspect the snapshots before drawing compatibility conclusions.'
}
