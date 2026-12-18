param(
    [Parameter(Mandatory = $true)][string]$Runner,
    [Parameter(Mandatory = $true)][string]$OutputDirectory,
    [string]$Checkpoint = 'E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY8\fixed10-continuation.gxcp',
    [long]$Steps = 4000000,
    [string]$StopAtIp,
    [switch]$SaveCheckpoint
)

$ErrorActionPreference = 'Stop'
if ($Steps -le 0) { throw 'Steps must be positive.' }
if ((Get-FileHash -LiteralPath $Checkpoint -Algorithm SHA256).Hash -ne
    '1E3675C42C153B14F5AB8E3D191CF1E5837D7B0D388FA6A9AD63DDBDBDDD4A8C') {
    throw 'Checkpoint identity mismatch.'
}
if (Test-Path -LiteralPath $OutputDirectory) { throw 'Output directory already exists.' }
New-Item -ItemType Directory -Path $OutputDirectory | Out-Null
$identity = 'R16-q6-ISO-sha256=6B4096B2D41BE1AB60391AB3178BBE8C28CBBED7859175B4A04A6D142A51439E;LINUX.gz=F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C;INITRD.GZ=D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B'
$arguments = @($Checkpoint, '--memory-mib', '512', '--checkpoint-read', $Checkpoint,
    '--guest-identity', $identity, '--post-checkpoint-cycles', "$Steps",
    '--progress-log', "$OutputDirectory\progress.txt",
    '--probe-event-log', "$OutputDirectory\events.txt")
if ($StopAtIp) { $arguments += @('--stop-at-ip', $StopAtIp) }
foreach ($address in @('0xa000000100a02810', '0xa000000100a33260',
    '0xa000000100a04370', '0xa000000100a04440', '0xa00000010081a190', '0xa00000010081a1f0',
    '0xa0000001002072e0')) {
    $arguments += @('--probe-ip-all', $address)
}
foreach ($range in @(
    @('0x1fd35000', '0x50', 'boot-parameters.bin'),
    @('0x1fd33000', '0x3e8', 'efi-map.bin'),
    @('0x04acde38', '0x200', 'embedded.bin'),
    @('0x1f44c000', '0x8a8184', 'initrd.bin'),
    @('0x04cfa870', '0x20000', 'printk.bin')
)) {
    $arguments += @('--dump-memory-range', $range[0], $range[1],
        (Join-Path $OutputDirectory $range[2]))
}
if ($SaveCheckpoint) {
    $arguments += @('--continuation-checkpoint', (Join-Path $OutputDirectory 'continuation.gxcp'))
}
$previous = $env:GUIDEXOS_EFI_DIAG_ELILO_ADDRESS_COMPAT
try {
    $env:GUIDEXOS_EFI_DIAG_ELILO_ADDRESS_COMPAT = '1'
    & $Runner @arguments *> (Join-Path $OutputDirectory 'runner.log')
    $code = $LASTEXITCODE
    Set-Content -LiteralPath (Join-Path $OutputDirectory 'exit.txt') $code
    if ($code -ne 0) { throw "Runner exited with code $code." }
    if ($StopAtIp -and -not (Select-String -LiteralPath (Join-Path $OutputDirectory 'runner.log') -SimpleMatch '[IA64-CHECKPOINT] stopped-at-ip=' -Quiet)) {
        throw 'Requested frontier was not reached. Any checkpoint in this directory is unqualified.'
    }
} finally {
    $env:GUIDEXOS_EFI_DIAG_ELILO_ADDRESS_COMPAT = $previous
}
