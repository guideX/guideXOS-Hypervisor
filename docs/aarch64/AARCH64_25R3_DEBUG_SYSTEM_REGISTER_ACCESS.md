# AARCH64-25R3 — Debug system register access

## Baseline and outcome

Starting commit `4d921c11cc67740be8186ca1a221094cac8f1cd7` on
`AARCH64`. The accepted R2 snapshot layout and the shared phase marker are
unchanged. AARCH64-24 remains complete and AARCH64-25 remains open.

Outcome **AARCH64_DEBUG_REGISTER_ACCESS_ACCEPTED** applies to the bounded
register-access profile below. Implementation commit `fcb6e92d208603549f200b4e087a142e8b9eaeb7` and the final report commit
are recorded in `final-git-state.txt` in the evidence directory.

## Architecture and scope

The references are the [Arm A-profile Architecture Reference Manual](https://developer.arm.com/documentation/ddi0487/latest),
the [Arm A-profile Architecture Registers, 2024-06](https://support.arm.com/documentation/ddi0601/2024-06/),
and [Arm AArch64 self-hosted debug](https://documentation-service.arm.com/static/6811efe0bcc5b641dc74898a).
The Arm register descriptions are also available as
[MDSCR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-mdscr_el1.html),
[DBGBVR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-dbgbvrn_el1.html),
[DBGBCR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-dbgbcrn_el1.html),
[DBGWVR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-dbgwvrn_el1.html),
[DBGWCR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-dbgwcrn_el1.html),
[OSLAR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-oslar_el1.html),
[OSLSR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-oslsr_el1.html) and
[OSDLR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-osdlr_el1.html).
The mirrored Arm descriptions were used for field and access pseudocode.
The selected Armv8.0-A profile uses AArch64 execution, two breakpoints,
two watchpoints, one context-capable breakpoint at index 1, OS Lock and
Double Lock. Later optional debug extensions, AArch32, BWE, RME, ABLE and
banking are excluded.

| Register | System encoding | Access at EL1 |
|---|---|---|
| MDSCR_EL1 | S2_0_C0_C2_2 | read/write |
| DBGBVR0/1_EL1 | S2_0_C0_Cn_4 | read/write |
| DBGBCR0/1_EL1 | S2_0_C0_Cn_5 | read/write |
| DBGWVR0/1_EL1 | S2_0_C0_Cn_6 | read/write |
| DBGWCR0/1_EL1 | S2_0_C0_Cn_7 | read/write |
| OSLAR_EL1 | S2_0_C1_C0_4 | write only |
| OSLSR_EL1 | S2_0_C1_C1_4 | read only |
| OSDLR_EL1 | S2_0_C1_C3_4 | read/write |

EL0 accesses are UNDEFINED. Comparator indices 2–15 and the wrong direction
for OSLAR or OSLSR take UNDEFINED at EL1 without changing debug state.
EL2/EL3 execution is outside the CPU profile. Arm specifies MDCR_EL2.TDE/TDA
for debug accesses, TDOSA for OS-related accesses, and corresponding
MDCR_EL3 controls. Fine-grained traps depend on later features. No higher-EL
execution or trap routing is provided here. External halting debug is absent,
so the EDSCR.TDA software-access halt condition is not enabled.

## Field behavior

The R2 state remains the sole backing store. MDSCR implements
SS[0], ERR[6], TDCC[12], KDE[13], HDE[14], MDE[15], TDA[21],
INTdis[23:22], TXU[26], RXO[27], TXfull[29] and RXfull[30].
HDE, ERR, TDA, INTdis and the DCC status fields are writable with OS Lock
set and read-only with it clear. The unlocked save/restore fields are
architecturally UNK/SBZP for software; the emulator returns their stored
values deterministically. Remaining bits read zero and writes are ignored.
The architecture permits UNKNOWN results for inconsistent DCC restore
combinations. This model retains the written supported bits.

BVR/WVR address values retain VA[48:2], clear [1:0] and sign-extend bit 48
into the RESS field as an implementation-defined readback choice. A context
BVR holds the low 32-bit ContextID. BCR BAS[8:5] is RES1 for this
AArch64-only profile, and bit 4 and other unimplemented fields are RES0.
BCR stores E, PMC, BAS, HMC, SSC, LBN and BT. WCR stores E, PAC, LSC,
BAS, HMC, SSC, LBN, WT and MASK. Control fields retain their supported
bits. Reserved combinations of execution conditions and watchpoint masks
require future event matching. BCR types 0–3 are supported, with context
types limited to index 1. Other types or a context type on index 0 stop
before mutation at the explicit bounded-profile boundary.

For eventual matching, WCR.LSC values 1, 2 and 3 select loads, stores
and both. LSC zero disables matching. BAS must be nonzero with contiguous
set bits, and MASK permits zero or 3�31. Reserved MASK values may behave
as a defined mask or disable the watchpoint. HMC, SSC and PMC/PAC must be
interpreted together. This phase stores these fields and leaves matching
and its reserved-value behavior outside the executable profile.

OSLAR bit 0 copies to the OS Lock. OSLSR returns OSLM=0b10 and OSLK at
bit 1, with nTT zero. OSDLR bit 0 holds Double Lock, reset to zero.
Its effective powerdown behavior depends on CORENPDRQ and non-debug state.
Powerdown and external debug are outside this profile. OS Lock does not
block ordinary EL1 comparator access.

Cold OS Lock is set. Architecturally UNKNOWN register reset fields use
the R2 deterministic defaults. New guest activation of MDSCR.SS or MDE
stops with UnsupportedFeature before mutation because software-step and
monitor debug exception delivery are unavailable. Comparator matching,
linked/context matching, DCC transfers and external halting remain deferred.
The existing ID_AA64DFR0_EL1 boundary is preserved. The proposed
0x00101006 profile is unadvertised.

## Qualification

LLVM 22.1.8 assembled representative instructions with
`--target=aarch64-none-elf -march=armv8-a`. Literal words from its
disassembly are checked by the production decoder. This independently
verifies encodings, including the distinct OSLSR and OSDLR encodings.
Field behavior is documentation-derived. No independent hardware or QEMU
behavior comparison was performed.

The focused suite passed 379 checks and R2 passed 98 checks, including
the revised MDSCR expectation. Tests cover EL0 and invalid-index exceptions,
XZR, field masks, locks, rejected writes, PC and retirement, and CPU/RAM
snapshot continuation. The v3 400-byte and v4 488-byte formats are unchanged.
A guest-modified v4 record and execution envelope restore deterministically.
The device clock retains its completed-exception-step behavior while
system-register exception entry leaves the instruction unretired.

### Authentic Linux

The authenticated Debian arm64 Image, DTB, package and historical snapshot
matched the accepted SHA-256 identities in `input-hashes.txt`. No new boot
media was downloaded. Two independent cold invocations each ran two cold
executions. Two independent historical restores produced identical traces.

The previous frontier was 53,952 retirements at PC 0x1D2393C.
At EL1, PSTATE 0x000003C5, instruction 0xD5100241
(`msr mdscr_el1, x1`) wrote 0x1000 to MDSCR from zero with OS Lock set
and Double Lock clear. It retired and advanced to 0x1D23940. The next
instruction, 0xD5380501 (`mrs x1, ID_AA64DFR0_EL1`), stopped with
UnsupportedFeature. The new frontier is 53,953 retirements and 53,954
attempts. Historical replay from the 32-retirement checkpoint retired
53,921 further instructions. The first 53,952 cold records and 53,920
historical replay records matched the prior traces. Repaired replay matched
the cold suffix. RAM FNV-1a64 remained 0x3BCBD55F6CFE6FE5.

The MDSCR blocker is resolved. DFR0 remains a legitimate feature-profile
boundary. No Linux initialization, scheduler, userspace or boot completion
is claimed.

### Regression

Release and Debug each passed 30/30 selected CTest suites with zero
failures or skips, including the prior 29-suite inventory. Both configurations
passed the 379 register checks and 98 foundation checks. The final incremental
Release build logged zero warnings. The fresh Debug build logged 4,187 warning
lines, comprising 91 distinct warning lines from shared sources. No warnings
were attributed to changed AArch64 sources or tests. Earlier qualification
found and corrected OS-register encodings and device-clock accounting before
the final runs.

## Reproduction and evidence

Evidence resides in
`E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25R3`.
The directory contains build and CTest logs, assembler source and
disassembly, input hashes, Linux traces and comparisons, and scripts.

From the repository root in PowerShell, set `$d` to the evidence directory.
The build scripts use MinGW, Ninja and ccache. Configure fresh build
directories with the following commands, using an unused evidence directory
for a repeat run and updating the scripts' output paths accordingly.

```powershell
$d = 'E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25R3'
$env:CCACHE_DIR="$d\ccache"
foreach ($mode in @('Release','Debug')) {
  $options = @("-DCMAKE_BUILD_TYPE=$mode",
    '-DCMAKE_CXX_COMPILER=C:/mingw64/bin/c++.exe',
    '-DCMAKE_CXX_COMPILER_LAUNCHER=C:/mingw64/bin/ccache.exe',
    '-DCMAKE_CXX_COMPILER_FORCED=TRUE', '-DCMAKE_CXX_COMPILER_ID=GNU',
    '-DCMAKE_CXX_COMPILER_VERSION=15.2.0')
  cmake -S . -B "$d\$($mode.ToLower())" -G Ninja @options
}
python "$d\qualify-build.py"
python "$d\qualify-linux-final.py"
```

For the assembler check, run LLVM clang with
`--target=aarch64-none-elf -march=armv8-a -c registers.s -o registers.o`,
then `llvm-objdump -d registers.o`. Linux output directories must be
fresh. The Linux script verifies input hashes before execution.

## Remaining work

AARCH64-25R4 should establish the debug exception and software-step
execution machinery, including priority, routing and return state, and
qualify instruction breakpoint matching. Data watchpoint matching,
context linking, DCC transfers and complete feature advertisement require
their own qualification before DFR0 can expose the proposed profile.
