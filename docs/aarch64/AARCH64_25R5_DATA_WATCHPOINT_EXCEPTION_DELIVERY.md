# AARCH64-25R5 Data watchpoint execution and exception delivery

## Scope

Starting commit `8b6fcdfd873420f4db82714f372d66a09c48906b`, branch
`AARCH64`. The initial working tree was clean and cached upstream divergence was 0/0.
The shared `.phase` marker is unchanged and AARCH64-25 remains
open. This profile models Non-secure AArch64 EL0 and EL1, with two independent
address watchpoint comparators. DFR0 remains unsupported.

## Architectural basis

- [Arm ARM DDI 0487, D2 AArch64 self-hosted debug](https://support.arm.com/documentation/ddi0487/mb/-Part-D-The-AArch64-System-Level-Architecture/-Chapter-D2-AArch64-Self-hosted-Debug), especially D2.9 watchpoint exceptions, D2.8 breakpoints, and debug exception enablement.
- [Arm register descriptions, DBGWCR](https://support.arm.com/documentation/ddi0601/2022-06/AArch64-Registers/DBGWCR-n--EL1--Debug-Watchpoint-Control-Registers), DBGWVR, MDSCR, OSLSR and OSDLR.
- [ESR_EL1](https://support.arm.com/documentation/ddi0601/2024-06/AArch64-Registers/ESR-EL1--Exception-Syndrome-Register--EL1-?lang=en), watchpoint ISS fields, and the FAR_EL1 description.
- [Arm ARM D1 synchronous exception priorities](https://support.arm.com/documentation/ddi0487/mc/-Part-D-The-AArch64-System-Level-Architecture/-Chapter-D1-The-AArch64-System-Level-Programmers--Model/-D1-4-Exceptions/-D1-4-5-Synchronous-exception-types), including the watchpoint position and final physical access faults.
- [Arm self-hosted debug guide](https://developer.arm.com/-/media/Arm%20Developer%20Community/PDF/Learn%20the%20Architecture/V8A%20Self-hosted%20debug.pdf), sections 6.3 and 7.
- [Arm shared watchpoint pseudocode](https://support.arm.com/documentation/111108/2026-09/Shared-Pseudocode/aarch64-debug-watchpoint), including AArch64_WatchpointByteMatch and AArch64_WatchpointMatch. Also consult AArch64_CheckWatchpoint, AArch64_StateMatch, AArch64_GenerateDebugExceptionsFrom, AArch64_TranslateAddress, AArch64_Abort and WatchpointRelatedSyndrome in the ARM pseudocode. The preserved Arm pseudocode from R4 was used for the implementation.

The profile uses the Armv8.0 address-match model. FEAT_BWE2 mismatch,
Debugv8p2/p9 syndrome extensions, RME, external halting and higher-EL routing
are outside the model. Linked context matching requires additional execution
support. No complete debug feature advertisement is made.

## Matching and enablement

DBGWVR holds a guest virtual address with bits [1:0] clear. Bit 2 selects a
word or doubleword comparison. DBGWCR.E enables the unit, LSC selects reads,
writes or both, and PAC selects EL1 with bit 0 and EL0 with bit 1 of the
two-bit field. SSC and HMC qualify the Non-secure state. BAS selects bytes
within the addressed block. The supported BAS values are nonzero contiguous
runs, with the upper four bits excluded for the word form. MASK values 3–31
are supported with BAS all ones and zero masked value bits. Reserved or
constrained-unpredictable combinations are reported as unsupported when
relevant. A linked address match stops at the unsupported boundary. Multiple
ordinary matches produce one exception. Matching uses the original virtual
address and all accessed bytes, including accesses spanning comparator blocks.

MDSCR.MDE and an unlocked OS lock are required. Effective double lock also
suppresses events in this model. At EL1, KDE must be set and PSTATE.D clear.
At EL0 the event targets EL1 and the originating D and KDE do not mask it.
Reset leaves the comparators disabled and the OS lock set. The existing R4
state and exception routing are reused.

## Memory ordering and exception entry

Scalar byte, halfword, word and doubleword loads and stores support immediate,
unscaled, pre-indexed, post-indexed and register-offset addressing. Signed
scalar loads support byte, halfword and word sign extension. Literal loads
and integer register pairs also pass through the memory checks. Address
calculation precedes access; writeback and destination updates follow a
successful access. Fetch and instruction breakpoint checks precede data
access. Translation and permissions are checked before watchpoint matching.
Device alignment is checked before a match. Normal unaligned accesses remain
permitted in the existing SCTLR profile. Pair transfers preflight the full
range before committing RAM effects. The model chooses a whole-range
preflight for pairs and does not model partial device transactions.

A watchpoint takes EC 0x34 from EL0 or 0x35 from EL1, IL=1, DFSC=0x22,
and WnR in bit 6 for stores. Other syndrome bits are zero for this baseline
profile. FAR reports a virtual address in the naturally aligned 64-byte
block containing the match. ELR points to the interrupted instruction,
SPSR saves the original PSTATE, and the existing synchronous entry chooses
the EL1 vector for the originating EL and stack selection. DAIF is masked on
entry. The interrupted instruction does not retire. ERET restores PSTATE and
retries the instruction. A handler that leaves the comparator enabled can
enter again.

Guest fixtures program the registers with MSR and read ESR, FAR, ELR and
SPSR with MRS. They disable the comparator and return with ERET. Tests cover
both load and store, EL0 and EL1, comparator selection, byte overlap,
masking, unsupported controls, translation and permission faults, page
crossing, alignment, writeback, paired RAM and counted device transactions.

## Boundaries

Exclusive accesses retain their existing alignment and translation handling.
A matching exclusive access stops as unsupported; a failed store-exclusive
that performs no memory access does not generate a watchpoint in this model.
Atomic operations, unprivileged loads and stores, SIMD, cache maintenance
watchpoints, paired Device accesses, linked/context-aware execution, software
single-step, external debug, higher-EL routing and complete debug feature
advertisement remain deferred. Device accesses that reach delivery are
interrupted before the physical transaction. The VM does not model external
abort side effects or device replay. SCTLR.A and SP alignment remain outside
the existing profile.

## Snapshots and reference

No new architectural state or snapshot format is required. The focused suite
compares deterministic CPU and RAM snapshots before a watched access, after
entry, inside the handler and immediately before ERET. It compares restored
and uninterrupted execution and retirement. Historical v3 and v4 records
are tested separately with the command below.

LLVM 22.1.8 assembled and disassembled the fixture instructions for
`aarch64-none-elf -march=armv8-a`. The source and disassembly are in the
evidence directory. Exception behavior is derived from Arm documentation.
No independent hardware or QEMU execution comparison was performed. No QEMU
reservation or process was used.

## Qualification and evidence

Evidence is in `E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25R5`.
The original complete-inventory build exposed pre-existing missing Windows
socket links in legacy test targets and missing shared sources in the ELF
validation target. The evidence-only `legacy-test-links.cmake` overlay
supplies those dependencies for qualification. It leaves test assertions and
the repository's legacy targets unchanged. The initial build log is retained
as `release-overlay-initial-build.log`.

Outcome `AARCH64_DATA_WATCHPOINT_DELIVERY_PARTIAL`.

Implementation commit `86d575614292e21ea01478c71d29a8cf977ad81e`. The
ending report commit is the commit containing this report.

Both configurations pass 6,847 R5 checks, 1,163 R4 checks, 382 R3 checks
and 98 R2 checks. The historical v3 and v4 records also pass in both
configurations. With these records supplied, R5 runs 6,855 checks and R4
runs 1,171 checks. All focused checks report zero failures.

The full Release CTest inventory passes 40/41 with zero skips. Debug passes
39/41 with zero skips. All 29 AArch64 suites pass in both configurations.
Release fails the legacy shared DebuggerTests assertion at
`test_debugger.cpp:40`, which expects the current slot to equal 1. Debug
also fails SyscallTests at `test_syscall_dispatcher.cpp:81`. That fixture
returns the unshifted value 0x100000 while the dispatcher extracts the
immediate from bits [26:6]. These tests and their shared implementation
sources are unchanged from the starting commit and their targets do not
include the AArch64 CPU. The failures remain open. Release normally removes
assertions, including initialization in DebuggerTests. The qualification
overlay enables assertions for that test, exposing the same slot failure
as Debug. Other legacy Release tests retain the project's default NDEBUG.

A detached worktree at the starting commit reproduced both failures in a
fresh Debug build. The baseline run passed 0/2 and failed at the same
assertions, with CTest exit 8. See `baseline-configure.log`,
`baseline-build.log` and `baseline-ctest.log`. The temporary worktree was
removed after the run. The baseline source remains available at the
starting commit.

The final incremental builds log zero warnings in each configuration.
The initial full Debug build logged 5,478 warning lines, 92 distinct, with
none attributed to AArch64 sources. The initial full Release build log was
overwritten during retries, so its complete warning count is unavailable.
The retained initial overlay build log contains 127 warning lines and
64 distinct lines, and the focused initial build contains 9 warning lines
and 2 distinct lines. These are separate logs, not a complete Release
warning total.

The authenticated Linux image stops at DFR0, PC `0x1D23940`, after
53,953 retirements and 53,954 attempts. The instruction remains unsupported
before retirement. Both cold runs and their four traces agree, both
historical replays agree, the historical cold and replay prefixes match,
and the replay equals the cold suffix after retirement 32. Final RAM
FNV-1a64 is `0x3BCBD55F6CFE6FE5`. The cold trace SHA-256 is
`7B7581BB7F00453A47D2583408815D297A77D54A00891D156C5CDAC070ED9B6F`.
The replay trace SHA-256 is
`9FD0295020942757D2B1978D3ABBF69C2209EBF8F26EA347B06739B884337162`.
Reset debug state produced no watchpoint events.

The evidence includes `release-final-ctest.log`, `debug-final-ctest.log`,
`release-final-build.log`, `debug-final-build.log`, the focused historical
logs, `architectural-excerpts.txt`, `watchpoint.s`, its disassembly and
assembler version, and `linux-final/linux-verified-comparison.txt`.
The Linux input hashes and traces are under `linux-final`.

## Reproduction

Run from the repository root in PowerShell with CMake, Ninja, MinGW 15.2.0
and ccache available. The evidence directory contains the build, Linux
qualification and overlay scripts used for this run. The Linux script requires
a fresh `linux-final` output directory because the harness refuses to overwrite
evidence.

```powershell
$d = 'E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25R5'
$env:CCACHE_DIR = "$d\ccache"
foreach ($mode in @('Release','Debug')) {
  cmake -S . -B "$d\$($mode.ToLower())" -G Ninja `
    "-DCMAKE_BUILD_TYPE=$mode" '-DCMAKE_CXX_COMPILER=C:/mingw64/bin/c++.exe' `
    '-DCMAKE_CXX_COMPILER_LAUNCHER=C:/mingw64/bin/ccache.exe' `
    '-DCMAKE_CXX_COMPILER_FORCED=TRUE' '-DCMAKE_CXX_COMPILER_ID=GNU' `
    '-DCMAKE_CXX_COMPILER_VERSION=15.2.0' "-DCMAKE_PROJECT_INCLUDE=$d\legacy-test-links.cmake"
}
python "$d\qualify-release-final.py"
python "$d\qualify-debug-final.py"
python "$d\qualify-linux-final.py"
# The scripts print CTest exit codes. Both full CTest runs returned 8.
ctest --test-dir "$d\release" --output-on-failure
ctest --test-dir "$d\debug" --output-on-failure
foreach ($mode in @('release','debug')) {
  & "$d\$mode\bin\test_aarch64_data_watchpoints.exe" `
    'E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25R2\linux-replay\checkpoint-cpu-state.bin' `
    'E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25R3\linux-final-replay\checkpoint-cpu-state.bin'
}
```

## Next subphase

Qualify linked/context-aware debug execution and the remaining special memory
accesses before advertising a complete debug profile. Keep AARCH64-25 open.
