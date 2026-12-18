param(
    [Parameter(Mandatory = $true)][string]$Runner,
    [string]$Checkpoint = 'E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY4\evidence\ia64-recovery4-authentic-post-ebs-heartbeat.gxcp',
    [string]$EvidenceParent = 'E:\CodexArtifacts\guideXOS_Hypervisor\recovery\IA64_RECOVERY8',
    [long]$Steps = 80000000,
    [switch]$CaptureTaskCopies
)

$ErrorActionPreference = 'Stop'
if ($Steps -le 0) { throw 'Steps must be positive.' }
$expected = 'F3233FA4DB2067720FBD91627BCB677DB696D8957D945F7A369440615DF6B592'
if ((Get-FileHash -LiteralPath $Checkpoint -Algorithm SHA256).Hash -ne $expected) {
    throw 'The input is not the accepted RECOVERY4 checkpoint.'
}
$output = Join-Path $EvidenceParent ('replay-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fffffff'))
New-Item -ItemType Directory -Path $output | Out-Null
$identity = 'R16-q6-ISO-sha256=6B4096B2D41BE1AB60391AB3178BBE8C28CBBED7859175B4A04A6D142A51439E;LINUX.gz=F16B5547BF5944F2E8BC2A41FABC3047D921B4C3B94572792F5002A7087CDD2C;INITRD.GZ=D88848D0A834DAE69223126710BEEA8FA5B1F4FEAAFFBF27D7A32F928D8EC52B'
$ips = @(
    '0xa00000010000a500','0xa000000100588ca0','0xa0000001000929a0','0xa0000001000d1320',
    '0xa000000100616a30','0xa0000001000bc220','0xa0000001000bba70','0xa000000100a55a30',
    '0xa000000100a1f5d0','0xa000000100a3d710','0xa000000100a3dfa0','0xa000000100a3f3d0',
    '0xa000000100580ea0','0xa000000100580f10','0xa000000100240380','0xa00000010023ed20',
    '0xa0000001003e8de0','0xa0000001004a4e70','0xa0000001004bfa80','0xa0000001004be1b0',
    '0xa0000001004bdb70','0xa0000001004bd890','0xa00000010057e440','0xa00000010057e4d0',
    '0xa00000010004e900','0xa00000010004ea80','0xa0000001000508f0','0xa0000001007ff6f0',
    '0xa000000100483900','0xa000000100133d50','0xa000000100133440','0xa0000001004a6cb0',
    '0xa00000010057f2b0','0xa00000010048d1c0','0xa000000100013240','0xa000000100084fb0',
    '0xa000000100825930','0xa00000010081a1f0','0xa00000010048d220','0xa000000100a3e000',
    '0xa000000100a3dc60','0xa00000010000a620','0xa000000100a01220','0xa00000010000b8a0',
    '0xa000000100015040','0xa0000001002072e0','0xa0000001007f8310'
)
$arguments = @($Checkpoint, '--memory-mib','512','--checkpoint-read',$Checkpoint,
    '--guest-identity',$identity,'--post-checkpoint-cycles',"$Steps",'--upgrade-acpi-fixed-hardware',
    '--acpi-state-log',"$output\state.txt",'--acpi-access-log',"$output\access.txt",
    '--continuation-checkpoint',"$output\continuation.gxcp",'--progress-log',"$output\progress.txt",
    '--probe-event-log',"$output\events.txt")
foreach ($ip in $ips) { $arguments += @('--probe-ip-all', $ip) }
foreach ($range in @(@('0x04cfa870','0x20000','printk.bin'), @('0x04c6ce30','0x100','bus.bin'),
                     @('0x04c6d300','0x100','driver.bin'), @('0x1fdb3000','0x1000','acpi.bin'),
                     @('0x04d58654','0x200','fadt-globals.bin'))) {
    $arguments += @('--dump-memory-range', $range[0], $range[1], (Join-Path $output $range[2]))
}
if ($CaptureTaskCopies) { $arguments += @('--capture-task-copy', "$output\capture.txt") }
$previous = $env:GUIDEXOS_EFI_DIAG_ELILO_ADDRESS_COMPAT
try {
    $env:GUIDEXOS_EFI_DIAG_ELILO_ADDRESS_COMPAT = '1'
    & $Runner @arguments *> "$output\runner.log"
    $code = $LASTEXITCODE
    Set-Content -LiteralPath "$output\exit.txt" $code
    Write-Output "Evidence directory $output"
    if ($code -ne 0) { throw "Runner exited with code $code" }
} finally {
    $env:GUIDEXOS_EFI_DIAG_ELILO_ADDRESS_COMPAT = $previous
}
