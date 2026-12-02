param(
    [Parameter(Mandatory)]
    [string] $Flash,
    [string] $McuRom
)

$ErrorActionPreference = 'Stop'
$flashPath = (Resolve-Path -LiteralPath $Flash).ProviderPath
$data = [IO.File]::ReadAllBytes($flashPath)
if ($data.Length -ne 0x800000) {
    throw 'Nature Spirits requires an 8 MiB raw SPI flash dump.'
}

# Reference region SHA-256 values from GMMan/DmcHashCheck.
$regions = @(
    @{ Name = 'Code'; Offset = 0; Length = 0x400000; Hash = 'cd4a52885447e8d48e38a447b26a3d0888fa088148625abe5cd09dae55b693d1' },
    @{ Name = 'Graphics'; Offset = 0x400000; Length = 0x3fd000; Hash = '4f3e03755cbf0063006996565836524efb46b93750d0ffda1bb0dd199d87be70' },
    @{ Name = 'Last sector'; Offset = 0x7ff000; Length = 0x1000; Hash = 'e24b41cce4f70ce66d0fd3abe3fff55072ad6a9c7d23655204f3bca3d7e8e493' }
)

$sha = [Security.Cryptography.SHA256]::Create()
try {
    $results = foreach ($region in $regions) {
        $digest = [BitConverter]::ToString($sha.ComputeHash($data, $region.Offset, $region.Length)).Replace('-', '')
        [pscustomobject]@{ Region = $region.Name; SHA256 = $digest; ReferenceMatch = $digest -eq $region.Hash }
    }
} finally {
    $sha.Dispose()
}

$results | Format-Table -AutoSize
if (!$results[0].ReferenceMatch) {
    throw 'The code region does not match the documented Pendulum Color 1 Nature Spirits revision.'
}
if ($results.ReferenceMatch -contains $false) {
    Write-Warning 'The code matches Nature Spirits. Some other flash regions differ from the reference.'
}

if ($McuRom) {
    $mcuPath = (Resolve-Path -LiteralPath $McuRom).ProviderPath
    if ($mcuPath -eq $flashPath) { throw 'Supply the MCU ROM as a separate file.' }
    $mcu = Get-Item -LiteralPath $mcuPath
    if ($mcu.Length -eq 0) { throw 'The MCU ROM file is empty.' }
    $hash = Get-FileHash -LiteralPath $mcuPath -Algorithm SHA256
    Write-Output "MCU ROM fingerprint only, no verified reference available: $($mcu.Length) bytes, $($hash.Hash)"
} else {
    Write-Output 'SPI flash checked. The separate MCU ROM is still needed for a native MAME boot test.'
}
