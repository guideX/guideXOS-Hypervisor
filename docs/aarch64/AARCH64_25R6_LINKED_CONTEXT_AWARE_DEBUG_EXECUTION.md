# AARCH64-25R6 — Linked and Context-Aware Debug Execution

**Outcome:** `AARCH64_LINKED_CONTEXT_DEBUG_ACCEPTED_WITH_BASELINE_EXCEPTIONS`
(**Outcome A-Baseline**).

This report records the R5 reconciliation and the R6 implementation boundary.
R6 implements linked address breakpoints and linked data watchpoints using the
architectural `CONTEXTIDR_EL1.PROCID` value. It does not advertise debug through
`ID_AA64DFR0_EL1`.

## Baseline and R5 reconciliation

- Starting branch: `AARCH64`.
- Starting HEAD: `139631d6f3b2a847d46b96a295ab05a6f9aa2ccc`.
- Starting tree: clean; branch was three commits ahead of its cached upstream.
- R6 implementation commit: `5ce8e3e` (`Add linked AArch64 context debug execution`).
- AARCH64-25 remains open; this commit accepts the bounded R6 feature only.
- Historical R5 outcome remains `AARCH64_DATA_WATCHPOINT_DELIVERY_PARTIAL`.
- R5 report: [AARCH64_25R5_DATA_WATCHPOINT_EXCEPTION_DELIVERY.md](AARCH64_25R5_DATA_WATCHPOINT_EXCEPTION_DELIVERY.md).
- R5 evidence: `E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25R5`.

| R5 acceptance item | Reconciliation | Evidence / boundary |
|---|---|---|
| Scalar load/store watch delivery and access ordering | PASS | R5 production CPU paths; guest lifecycle, ESR/FAR, register and memory side-effect checks. |
| Literal and integer pair access paths | PASS for the enumerated supported forms | R5 focused tests and recorded allowlist. |
| Guest handler and ERET lifecycle | PASS | R5 exception-entry, handler, disable, return and retry cases. |
| Invalid watchpoint controls | PASS within the defined constrained-profile behavior | R5 tests reject unsupported combinations before they alter comparator state. |
| Exclusive accesses and unlisted atomic, unprivileged, SIMD, cache-maintenance, and multi-access families | DEFERRED WITH EXPLICIT ARCHITECTURAL BOUNDARY | Those families are not broadened by R6. A memory mismatch does not create a new supported family. |
| Linked/context-aware execution | DEFERRED WITH EXPLICIT ARCHITECTURAL BOUNDARY | R5 had no linking or context comparator matching; this is the primary R6 addition. |
| Software single-step and external/higher-EL debug | DEFERRED WITH EXPLICIT ARCHITECTURAL BOUNDARY | Not implemented in R6; no higher-EL event is routed to EL1. |
| Historical snapshots | PASS for the R5 v3/v4 CPU records tested in R5 | R6 again migrates the preserved 400-byte v3 and 488-byte v4 CPU records. |
| Independent behavior reference | NOT QUALIFIED | R5 had no QEMU/QAC or hardware comparison. R6 independently checks assembly encoding and Arm-documented rules; no reference execution was available. |
| Release CTest `DebuggerTests` | AUTHENTICATED BASELINE EXCEPTION | Assertion `tests/test_debugger.cpp:40`, `controlFlow.currentSlot == 1`. Reproduced at the exact R5 starting commit in the same Release configuration using the retained legacy-test-links overlay. |
| Debug CTest `DebuggerTests` | AUTHENTICATED BASELINE EXCEPTION | Same assertion and line; reproduced in the detached exact R5 baseline Debug build. |
| Debug CTest `SyscallTests` | AUTHENTICATED BASELINE EXCEPTION | Assertion `tests/test_syscall_dispatcher.cpp:81`; reproduced in the detached exact R5 baseline Debug build. It passes in Release because the assertion is compiled out. |
| Other R5 acceptance requirements | PASS or DEFERRED as above; no watchpoint-specific correctness defect was found | R5's partial outcome was not caused solely by the inherited CTest failures. The linked/context feature and other explicit scope omissions remained incomplete. |

The Release `DebuggerTests` reproduction was additionally built and run at the
exact R5 baseline commit `8b6fcdfd873420f4db82714f372d66a09c48906b` for R6;
logs are retained as `baseline-release-configure.log`,
`baseline-release-build.log`, and `baseline-release-ctest.log`. The detached
baseline worktree was clean at that commit. The inherited failures therefore
remain classified individually and do not silently upgrade the R5 outcome.

R5 remains `AARCH64_DATA_WATCHPOINT_DELIVERY_PARTIAL`: the inherited failures
were not the only open items. R6 closes its linked/context-aware execution
dependency for the tested bounded profile; R5's deferred access families and
other full-profile limitations remain explicit.

## Architectural contract

Arm's A-profile architecture reference defines linked breakpoint type values,
link-number use, context comparator allocation, and watchpoint linking. The
selected Armv8.0 profile has two breakpoint comparators and one context-capable
comparator. With `CTX_CMPs == 0` (count minus one), the context-capable unit is
the highest-numbered breakpoint comparator: index 1. Comparator 0 remains an
address comparator. A linked address comparator uses `BT=01`; the target
context comparator must be enabled with `BT=11`. A linked watchpoint uses
`WT=1` and its `LBN` selects that same context-capable breakpoint. A context
comparator programmed as `BT=11` participates in linked matches and does not
generate a standalone event. `BT=10` is the independently matching context
breakpoint mode.

`CONTEXTIDR_EL1.PROCID` is the 32-bit architectural context identifier used by
the debug comparison. Bits [63:32] are RES0. This state is separate from ASIDs
in `TTBR0_EL1`/`TTBR1_EL1`; it is not a VMID, host process ID, or emulator
identifier. This implementation chooses reset value zero. Context is read
directly from canonical CPU state for each debug comparison, so guest MSR,
reset, exception execution, and snapshot restoration cannot leave a stale
host-side context cache.

For the valid linked modes, the address comparator or watchpoint supplies its
own execution qualification. In a linked breakpoint pair, the context
comparator's execution-condition fields are ignored. For a linked watchpoint,
the watchpoint's PAC, LSC, BAS, SSC and address conditions remain active.
MDE gates debug events, KDE and PSTATE.D gate EL1-target events, and OS Lock or
Double Lock suppress event delivery. EL0 events route to the EL1 lower-EL
vectors. EL2/EL3 debug routing is outside this CPU profile and is not promoted
to EL1.

The architectural and register references used for the design are:

- [Arm A-profile Architecture Reference Manual, DDI 0487](https://developer.arm.com/documentation/ddi0487/latest)
- [Arm CONTEXTIDR_EL1 register, DDI 0601](https://support.arm.com/documentation/ddi0601/2026-06/AArch64-Registers/CONTEXTIDR-EL1--Context-ID-Register--EL1-)
- [Arm ID_AA64DFR0_EL1 register, DDI 0601](https://support.arm.com/documentation/ddi0601/2025-06/AArch64-Registers/ID-AA64DFR0-EL1--AArch64-Debug-Feature-Register-0?lang=en)
- [Arm DBGBCR_EL1 register family, DDI 0601](https://support.arm.com/documentation/ddi0601/2026-03/AArch64-Registers/DBGBCR-n--EL1--Debug-Breakpoint-Control-Registers?lang=en)
- [Arm DBGWCR_EL1 register family, DDI 0601](https://support.arm.com/documentation/ddi0601/2022-06/AArch64-Registers/DBGWCR-n--EL1--Debug-Watchpoint-Control-Registers)
- [Linux arm64 KVM debug-exceptions self-test](https://gbmc.googlesource.com/linux/%2B/23c39cb598977f10909a2387c5e5f34afc1d6933/tools/testing/selftests/kvm/arm64/debug-exceptions.c), which places ISB after CONTEXTIDR and comparator programming.

## Implementation and invalid configurations

`CONTEXTIDR_EL1` now has canonical 32-bit CPU storage, genuine MRS/MSR
execution, zero-extended MRS, low-32-bit MSR behavior, reset/copy/move support,
and v5 checkpoint serialization. EL0 access takes the existing Undefined
instruction path. EL2/EL3 routing remains unsupported. No duplicate context
state was added to the debug comparator object.

Valid BT=1 linked address breakpoints and WT=1 linked watchpoints match only
when address/access controls and the enabled BT=3 context comparator all
match. An unlinked BT=2 comparator can independently generate a context event;
an unlinked BT=3 comparator cannot. Multiple linked watchpoints may share the
context comparator.

Comparator index 0 cannot be programmed as a context comparator, BT values
above 3 are rejected, and context comparator values wider than 32 bits are
rejected. Context comparison uses the full 32-bit CONTEXTIDR/DBGBVR value when
`MASK=0`. The selected profile has no breakpoint mask extension, so BCR MASK
bits are RES0: guest writes ignore them and direct debug-state injection
rejects them. Context matching therefore always uses `MASK=0`. For an invalid
WT/LBN link, the implementation chooses the constrained-unpredictable
disabled behavior, preserving the underlying memory access. It does not fall
back to address-only matching. Valid BT=1 / WT=1 links cannot self-link into a
context target because only index 1 with BT=3 is recognized as the context
unit.

R5's access-family boundary and pre-access event ordering remain in force.
On a matching watchpoint, the access does not commit before exception entry:
the tested base-register pre-index update, load destination, store bytes and
retirement count remain uncommitted until the handler disables the watchpoint
and ERET retries the instruction. A context mismatch retires the ordinary
access once without a debug exception. No MMIO or unsupported multi-access
family is added to the R6 allowlist.

## Production guest and focused qualification

The R6 fixture is independently assembled as Armv8-A with LLVM 22.1.8. Its
source, object, tool version, and disassembly are in
`E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25R6\linked-context.s`,
`linked-context.o`, `assembler-version.txt`, and
`linked-context-disassembly.txt`. The fixture contains real MRS/MSR operations
for CONTEXTIDR, DBGBCR/DBGBVR, MDSCR and exception registers, plus linked
address, load, and store instructions. The dedicated suite uses those
architectural encodings through the production AArch64 CPU and ISA plugin
execution path with production `ia64::Memory`; it does not invoke a matching
helper directly. The repository's shared `ia64::VirtualMachine` wrapper is
IA-64-specific and is not the AArch64 execution path, so the fixture drives
the production AArch64 ISA plugin and CPU directly rather than claiming
coverage through that wrapper.

The guest fixture places ISB after CONTEXTIDR changes and debug comparator
programming before the matching instruction or access, following the same
synchronization sequence used by the Arm64 Linux KVM debug self-test.

The guest breakpoint lifecycle establishes context A, programs BT=3 at index
1 and a BT=1 address breakpoint at index 0, receives EC `0x31`, inspects
ESR/ELR/SPSR/context in the handler, changes to context B, and returns with
ERET. The same address then retires without a linked event. Restoring A and
re-enabling the breakpoint delivers again. An unchanged matching configuration
also re-delivers on retry as expected.

Linked loads and stores cover matching and nonmatching contexts, LSC read and
write selection, BAS partial-byte overlap, multiple watchpoints sharing the
context comparator, EL0 and EL1 vectors, and the effects of MDE, KDE,
PSTATE.D, OS Lock, Double Lock, and PAC. The focused test also covers context
changes between successive instructions and between two memory accesses,
disabled and invalid links, independent BT=2 behavior, BT=3 non-standalone
behavior, zero and boundary context IDs, and unchanged R4/R5 cases through the
regression targets.

Focused results are identical in Debug and Release: linked/context **1,352**,
data watchpoints **6,855**, instruction breakpoints **1,171**, debug registers
**382**, and debug state **98** checks; each executable reports zero failures.
The linked/context executable includes the retained historical v3/v4 CPU
records.

## Snapshot compatibility

Historical v3 (400-byte) and v4 (488-byte) CPU checkpoint formats are
unchanged. They migrate CONTEXTIDR to zero. When the context ID is nonzero, the
CPU plugin writes checkpoint v5 (496 bytes), embedding the prior debug-state
record and appending a zero-extended 64-bit CONTEXTIDR field. Snapshot envelope
validation and restore accept all three versions. The fixed envelope bound
increases from 640 to 648 bytes.

R6 checks deterministic v5 serialization and snapshot replay before/after a
guest CONTEXTIDR write, immediately before linked watchpoint delivery, after
exception entry, inside the handler, and immediately before ERET and retry.
Restored and uninterrupted runs are compared for serialized CPU state,
retirement counts and RAM contents. Historical R2/R3 records were copied to
the R6 evidence directory without modifying their source artifacts.

## Independent reference and Linux regression

LLVM's Arm assembler and disassembler independently qualify fixture bytes and
instruction decoding. A behavioral AArch64 reference run was not available:
QEMU was absent from PATH, and no QAC reservation or hardware run was made.
Expected linked/context behavior is therefore documentation-derived and
production-tested, not independently observed against QEMU or hardware.

The authentic Linux inputs are reused from the retained R5 qualification; no
kernel or disk image was downloaded or modified. R6 reran two cold frontier
runs and two historical checkpoint replays with the R5 trace-prefix, suffix
and hash comparisons. Both cold runs stopped at **53,953 retirements / 53,954
attempts**, PC **`0x1D23940`**, on the unimplemented DFR0 read. Their four trace
hashes are identical. Both checkpoint replays are byte-identical; the
historical cold prefix (53,953 rows), historical replay prefix (53,921 rows),
and repaired replay suffix comparisons pass. Reset context and debug state
created no earlier event. See `linux-final/linux-verified-comparison.txt` and
the four run logs in the R6 evidence directory.

## DFR0 readiness audit

The proposed `ID_AA64DFR0_EL1 = 0x00101006` decodes as follows:

| Field | Value | Meaning / status |
|---|---:|---|
| DebugVer [3:0] | 6 | Armv8.0 debug architecture; mandatory behavior is broader than R6. |
| TraceVer [7:4] | 0 | Trace absent. |
| PMUVer [11:8] | 0 | PMU absent. |
| BRPs [15:12] | 1 | Two breakpoint comparators, count minus one. |
| WRPs [23:20] | 1 | Two watchpoint comparators, count minus one. |
| CTX_CMPs [31:28] | 0 | One context-capable breakpoint, allocated at highest index 1. |
| DoubleLock [39:36] | 0 | Double Lock present as required by this baseline. |
| Other extension fields | 0 | Candidate profile claims no later debug/trace/profiling extensions; revision-specific fields must remain zero/absent. |

The comparator counts and context allocation match the implemented R6 state.
The value is **not advertisement-eligible**. `ID_AA64DFR0_EL1` and DFR1 remain
unimplemented and are not read back as zero. DebugVer 6 would also imply
behavior not implemented here:

| Requirement | Implementation and evidence | Independent reference | Remaining limitation / advertisement |
|---|---|---|---|
| Two breakpoint comparators and BT modes | R2/R3/R4 tests plus R6 linked lifecycle; LLVM-assembled fixture | No behavioral reference | Context linking is production-tested; full Armv8.0 profile remains unadvertised. |
| Two watchpoints and address masks | R5 supported scalar/pair paths; R6 linked LSC/BAS paths | No behavioral reference | Unsupported access families and some architectural boundaries remain. |
| One context comparator and linked execution | R6 BT=1/2/3, WT/LBN and guest context-switch tests | Arm manual only | Implemented in bounded EL0/EL1 profile; DFR0 still withheld. |
| BRK exception class | Corrected to AArch64 EC `0x3C` at EL0 and EL1; exception-level regression | Arm manual only | Covered for this instruction path; not proof of full debug conformance. |
| Software single-step | Not implemented | None | Mandatory blocker for DebugVer 6. |
| Debug exception routing | EL0/EL1 and vectors qualified | Arm manual only | Higher-EL controls/routing unsupported and must not be advertised. |
| OS Lock / Double Lock | Event suppression and existing lock-state register paths tested | Arm manual only | Full reset, save/restore, OSDLR and powerdown contract is not qualified. |
| Authentication and claims | No complete DBGAUTHSTATUS / DBGCLAIM architectural contract | None | Mandatory profile readiness work remains. |
| Debug communication / DCC and MDSCR save/restore | Existing bounded state only | None | Full MDSCR, DCC, EDSCR save/restore semantics remain incomplete. |
| Reset and complete feature identification | CONTEXTIDR reset is implementation-defined zero; DFR0/DFR1 withheld | None | Do not expose the proposed DFR0 value. |

R6 therefore does not claim complete Armv8.0 debug architecture conformance.
Before any R7 feature-ID advertisement, follow-up work must close the
single-step, full lock/reset/save-restore, authentication/claim, DCC and
higher-EL/feature-identification blockers, or select an architecture profile
whose mandatory contract can be implemented truthfully.

## Regression commands and retained evidence

Configurations use MinGW 15.2.0, Ninja, the preserved
`legacy-test-links.cmake` overlay, and separate Release/Debug CMake trees.
The qualification script builds all CTest targets, runs the complete inventory,
authenticates the known baseline exceptions, then runs the R2/R3/R4/R5/R6
focused executables:

```powershell
python E:/CodexArtifacts/guideXOS_Hypervisor/phase-AARCH64-25R6/qualify-ctest-targets.py debug
python E:/CodexArtifacts/guideXOS_Hypervisor/phase-AARCH64-25R6/qualify-ctest-targets.py release
```

The R6 suite also accepts the copied historical CPU records as arguments:

```powershell
test_aarch64_linked_context_debug.exe historical-v3-cpu-state.bin historical-v4-cpu-state.bin
```

The complete R6 CTest inventory has 42 tests. Debug passed **40/42**; the only
failures were the authenticated baseline `SyscallTests` and `DebuggerTests`.
Release passed **41/42**; only the authenticated baseline `DebuggerTests`
failed. All R2/R3/R4/R5/R6 focused executables passed in each configuration.
The R6 target build and CTest logs are retained as `debug-ctest-targets-build.log`,
`debug-ctest.log`, `release-ctest-targets-build.log`, and `release-ctest.log`.

The first full Release CTest-target build emitted 5,564 compiler warning
diagnostic lines across 69 distinct warning texts, mostly repeated diagnostics
from shared source files compiled into many standalone test targets. None of
the changed AArch64 or R6 test translation units emitted a warning. The Debug
CTest-target build was incremental and emitted no warning lines. Warning
counts and samples are retained in `warnings-summary.txt`.

The all-target Debug build also encountered existing link errors in the
non-CTest legacy targets `test_watchpoint` and `debug_harness`; its log is
retained as `debug-all-targets-build.log`. The CTest target builds use the
preserved R5 overlay and completed successfully.

R6 closes the bounded linked/context execution phase while leaving the
proposed DFR0 value withheld. The recommended next subphase is
`AARCH64-25R7 Debug Architecture Readiness`: implement and qualify mandatory
DebugVer 6 behavior including software single-step, full lock/reset and
save/restore semantics, authentication/claim and DCC state, and supported
higher-EL routing before reconsidering any feature-ID advertisement.
