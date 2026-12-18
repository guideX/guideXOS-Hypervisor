param(
    [Parameter(Mandatory = $true)][string]$Runner,
    [Parameter(Mandatory = $true)][string]$Checkpoint,
    [Parameter(Mandatory = $true)][string]$OutputDirectory,
    [Parameter(Mandatory = $true)][string]$Initrd
)

$ErrorActionPreference = 'Stop'
$identity = 'R16-q6-ISO-sha256=6B4096B2D41BE1AB60391AB3178BBE8C28CBBED7859175B4A04A6D142A51439E;LINUX.gz=F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C;INITRD.GZ=D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B'
$expected = 'D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B'
if ((Get-FileHash -LiteralPath $Initrd -Algorithm SHA256).Hash -ne $expected) {
    throw 'Host initrd identity mismatch.'
}
if (Test-Path -LiteralPath $OutputDirectory) { throw 'Output directory already exists.' }
New-Item -ItemType Directory -Path $OutputDirectory | Out-Null
$copy = Join-Path $OutputDirectory 'roundtrip.gxcp'
$originalNext = Join-Path $OutputDirectory 'continued-original.gxcp'
$copyNext = Join-Path $OutputDirectory 'continued-copy.gxcp'
$base = @('--memory-mib', '512', '--guest-identity', $identity)

function Invoke-CheckpointReplay([string]$InputPath, [string]$Name, [string]$Steps, [string]$Destination) {
    $arguments = @($InputPath, '--checkpoint-read', $InputPath) + $base +
        @('--post-checkpoint-cycles', $Steps, '--continuation-checkpoint', $Destination,
          '--acpi-state-log', (Join-Path $OutputDirectory "$Name.state.txt"),
          '--dump-memory-range', '0x1f44c000', '0x8a8184', (Join-Path $OutputDirectory "$Name.initrd.bin"))
    & $Runner @arguments *> (Join-Path $OutputDirectory "$Name.log")
    if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $Destination)) {
        throw "Checkpoint replay $Name failed."
    }
}
Invoke-CheckpointReplay $Checkpoint 'zero' '0' $copy
Invoke-CheckpointReplay $Checkpoint 'original' '1000' $originalNext
Invoke-CheckpointReplay $copy 'copy' '1000' $copyNext
$hashes = @{}
foreach ($path in @($Checkpoint, $copy, $originalNext, $copyNext,
    (Join-Path $OutputDirectory 'zero.initrd.bin'),
    (Join-Path $OutputDirectory 'original.initrd.bin'),
    (Join-Path $OutputDirectory 'copy.initrd.bin'))) {
    $hashes[$path] = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
}
$hashes.GetEnumerator() | Sort-Object Name | Format-Table -AutoSize | Out-File (Join-Path $OutputDirectory 'hashes.txt') -Width 300
if ($hashes[$Checkpoint] -ne $hashes[$copy] -or $hashes[$originalNext] -ne $hashes[$copyNext]) {
    throw 'Serialized state differs across round trips.'
}
foreach ($name in @('zero', 'original', 'copy')) {
    if ($hashes[(Join-Path $OutputDirectory "$name.initrd.bin")] -ne $expected) {
        throw "Initrd memory differs in $name."
    }
}
if (Compare-Object (Get-Content -LiteralPath (Join-Path $OutputDirectory 'original.state.txt')) `
                   (Get-Content -LiteralPath (Join-Path $OutputDirectory 'copy.state.txt'))) {
    throw 'Continuation device state differs.'
}
Set-Content -LiteralPath (Join-Path $OutputDirectory 'exit.txt') '0'
