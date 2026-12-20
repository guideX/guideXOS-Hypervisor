# AARCH64-25R4 Instruction breakpoint execution

## Scope and baseline

The starting checkpoint is `35f573d7722696263f864c1c6132a73f52052b7a` on
`AARCH64`. The initial working tree was clean. AARCH64-25 remains open.
The shared `.phase` marker is unchanged.

The qualified implementation commit is
`6ba220e3ddf18e270df1514e18c42b2f7857cb4e`. This report is committed
separately.

Outcome: `AARCH64_INSTRUCTION_BREAKPOINT_DELIVERY_ACCEPTED`.

## Architecture

The reference profile is AArch64 Non-secure EL0/EL1, with two instruction
comparators and no external debugger or higher exception level routing.
The following Arm references informed the implementation.

- [Arm ARM DDI 0487, D2 AArch64 Self-hosted Debug](https://support.arm.com/documentation/ddi0487/mc/-Part-D-The-AArch64-System-Level-Architecture/-Chapter-D2-AArch64-Self-hosted-Debug), including routing, enable controls, powerdown, and D2.8 breakpoint exceptions.
- [D2.8.3 breakpoint types and linking](https://support.arm.com/documentation/ddi0487/mb/-Part-D-The-AArch64-System-Level-Architecture/-Chapter-D2-AArch64-Self-hosted-Debug/-D2-8-Breakpoint-exceptions/-D2-8-3-Breakpoint-types-and-linking-of-breakpoints).
- [Arm self-hosted debug guide](https://documentation-service.arm.com/static/63f75e6c7741343f18b6d44f), sections 6â€“8.
- [Arm register descriptions](https://support.arm.com/documentation/ddi0601/latest/AArch64-Registers/MDSCR-EL1--Monitor-Debug-System-Control-Register), including MDSCR_EL1, DBGBVR<n>_EL1, DBGBCR<n>_EL1, OSLSR_EL1 and OSDLR_EL1.
- [DBGBVR](https://support.arm.com/documentation/ddi0601/2026-03/AArch64-Registers/DBGBVR-n--EL1--Debug-Breakpoint-Value-Registers) and [DBGBCR](https://support.arm.com/documentation/ddi0601/2026-03/AArch64-Registers/DBGBCR-n--EL1--Debug-Breakpoint-Control-Registers?lang=en).
- [ESR_EL1](https://support.arm.com/documentation/ddi0601/2024-06/AArch64-Registers/ESR-EL1--Exception-Syndrome-Register--EL1-?lang=en), including EC, IL and breakpoint IFSC.
- [D1.4.5.6 synchronous exception priorities](https://support.arm.com/documentation/ddi0487/mc/-Part-D-The-AArch64-System-Level-Architecture/-Chapter-D1-The-AArch64-System-Level-Programmers--Model/-D1-4-Exceptions/-D1-4-5-Synchronous-exception-types?lang=en).

Relevant architectural pseudocode includes AArch64_GenerateDebugExceptionsFrom,
AArch64_CheckBreakpoint, AArch64_BreakpointMatch, AArch64_StateMatch,
AArch64_BreakpointValueMatch, AArch64_BreakpointException and
AArch64_FaultSyndrome. The Arm-generated pseudocode excerpts consulted are
recorded in the evidence directory.

## Matching and enablement

The existing R3 debug state remains the sole comparator storage. An enabled
unlinked address comparator compares the aligned virtual instruction address
against DBGBVR. A64 uses BAS 1111, which is RES1 for this AArch64-only
profile. The PMC bits select EL0 and EL1 respectively. SSC and HMC qualify
the Non-secure perspective. Address matches are combined with OR and produce
one exception even when both comparators match.

MDSCR.MDE enables monitor breakpoint events. OS lock and effective double
lock suppress debug exceptions. At EL1, KDE must be set and PSTATE.D clear.
At EL0, the target is EL1, so KDE and the originating PSTATE.D do not mask
the event. The model has no powerdown or external debug state, and treats
double lock as effective in non-debug state with CORENPDRQ clear.

Linked address and unlinked context execution stop at an explicit unsupported
boundary when needed. A linking-enabled context comparator cannot generate a
standalone event. Register storage remains available. Range matching,
AArch32, secure state, EL2/EL3 routing and external halting are outside this
profile. The model does not advertise the proposed DFR0 profile.

## Exception and return

The shared execution path checks after fetch and before instruction effects.
Fetch and translation faults take precedence. An address match enters EL1
with EC 0x30 from EL0 or 0x31 from EL1, IL 1 and IFSC 0x22. ELR records the
matched PC and SPSR records the original PSTATE. The existing synchronous
entry selects the appropriate EL1 vector and masks DAIF. The matched
instruction does not retire. Existing BRK handling remains unchanged.
Vector offsets are 0x000 for EL1t, 0x200 for EL1h and 0x400 for EL0
AArch64. ERET restores the saved PSTATE and resumes at ELR. The VM has no
HCR_EL2.TGE or MDCR_EL2.TDE routing implementation. Debug exceptions are
supported only in the modeled EL0/EL1 regime.

Guest fixtures program the comparator and MDSCR with MSR, read ESR, ELR and
SPSR in the handler, disable the comparator and return with ERET. The
previously blocked instruction then executes. A second fixture returns
without disabling the comparator and verifies repeated entry.

## Snapshot qualification

No new architectural state or snapshot format is required. Tests capture
before the match, after entry, inside the handler and before ERET, then
compare restored and uninterrupted CPU/RAM serialization and retirement.
Historical 400-byte v3 and 488-byte v4 records are restored and round-tripped.

## Independent reference

LLVM 22.1.8 assembled and disassembled the guest instructions with
`--target=aarch64-none-elf -march=armv8-a`. The resulting words are used in
the tests. Exception behavior is documentation-derived. No independent
hardware or QEMU execution comparison was performed.

## Authentic Linux

The authenticated image, DTB, package and historical snapshot retain their
accepted SHA-256 identities. The frontier remains 53,953 retirements at
PC 0x1D23940, instruction 0xD5380501 (MRS X1, ID_AA64DFR0_EL1).
The instruction stops with UnsupportedFeature before retirement. PSTATE is
0x000003C5, ESR_EL1 and FAR_EL1 are zero, and the prior ELR_EL1 and
SPSR_EL1 are 0x1D23150 and 0x3C5. No breakpoint event occurs in the default
debug state. The preceding MSR writes MDSCR 0x1000 with OS lock set.
Four cold traces agree, two historical replays agree, and the prior R3
prefixes and replay suffix match. RAM FNV-1a64 is 0x3BCBD55F6CFE6FE5.

## Qualification and reproduction

Debug and Release each passed 31/31 selected CTest suites, with zero
failures or skips. This includes the previous 30-suite inventory. Both
configurations passed 1,163 instruction breakpoint checks, 382 debug
register checks and 98 debug-state checks. The historical snapshot run
passed 1,171 checks including both historical records.

The fresh Release build logged 4,223 warning lines with 92 distinct lines.
The fresh Debug build logged 4,195 warning lines with 91 distinct lines.
These warnings came from shared sources. No warning lines were attributed
to changed AArch64 sources or tests. Both final confirmation builds logged
zero warnings.

Evidence is under `E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25R4`.
The directory contains configure and build logs, CTest logs, assembler
disassembly, historical snapshot results, input hashes and Linux traces.
The focused suite includes production CPU and ISA plugin execution,
comparator combinations, masking, exception entry and return.

From the repository root, use a fresh evidence directory for a repeat run.
Configure Debug and Release with Ninja, MinGW C++ 15.2.0 and ccache.
The qualification scripts in the evidence directory show the selected
targets, CTest filter, authenticated inputs and trace comparisons.
For a repeat run, update their output-directory constants to the fresh
evidence directory. The scripts refer to the preserved R1–R3 inputs.

```powershell
$d = 'E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25R4'
$env:CCACHE_DIR = "$d\ccache"
foreach ($mode in @('Release','Debug')) {
  cmake -S . -B "$d\$($mode.ToLower())" -G Ninja `
    "-DCMAKE_BUILD_TYPE=$mode" `
    '-DCMAKE_CXX_COMPILER=C:/mingw64/bin/c++.exe' `
    '-DCMAKE_CXX_COMPILER_LAUNCHER=C:/mingw64/bin/ccache.exe' `
    '-DCMAKE_CXX_COMPILER_FORCED=TRUE' '-DCMAKE_CXX_COMPILER_ID=GNU' `
    '-DCMAKE_CXX_COMPILER_VERSION=15.2.0'
}
python "$d\qualify-build.py"
python "$d\qualify-linux-verified.py"
& "$d\release\bin\test_aarch64_instruction_breakpoints.exe" `
  'E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25R2\linux-replay\checkpoint-cpu-state.bin' `
  'E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25R3\linux-final-replay\checkpoint-cpu-state.bin'
```

The independent encoding check can be repeated with
`clang --target=aarch64-none-elf -march=armv8-a -c breakpoint.s -o breakpoint.o`
and `llvm-objdump -d breakpoint.o`. The source and disassembly are in the
evidence directory. The final confirmation logs are
`release-confirm-ctest.log`, `debug-confirm-ctest.log` and the corresponding
`*-confirm-focused.log` files. `linux-verified-comparison.txt` records the
final replay comparison. `final-git-state.txt` records the report commit
and final repository integrity check.

## Deferred work

Data watchpoint delivery, software step, complete context linking, external
debug, higher-EL routing and full debug feature advertisement remain open.
The recommended next subphase is data watchpoint matching and synchronous
delivery, with separate qualification of access ordering and syndrome fields.
