# SPARC64-1R1 — Foundation Qualification Closure and Precise Trap Entry

**Date:** 2026-12-11
**Primary outcome:** `SPARC64_FOUNDATION_AND_TRAP_ENTRY_ACCEPTED`
**Repository:** `D:\dev\guideXOSHypervisor_SPARC64`, branch `SPARC64`

## Result

SPARC64-1's integer subset was reproduced in fresh Debug and optimized Release
builds. The implementation now delivers a precise V9 `ILLTRAP` through the real
VM step path, executes handler instructions, records nested trap frames, and
enters the UltraSPARC-IIi TL5 RED-state vector when a trap arrives at TL4. Two
independent VMs agree at the tested boundaries, including after plugin-state
serialization and restoration.

The accepted scope is the original integer subset plus synchronous
`ILLTRAP`/`illegal_instruction` entry at ordinary levels, nested entry through
TL4, and the TL4-to-TL5 RED-state entry transition. The following remain outside
the accepted scope: JMPL-generated alignment traps, continued RED-state trap
processing, the TL5 `error_state`/WDR transition, full VM snapshots, interrupts,
MMU trap delivery, and operating-system boot.

## Repository identity and preservation

At the start of this continuation, the actual checkout was clean at
`c2ca3af2c9061b0fe83571e83517545e20bcd74b`
(`sparc64: add phase 1 integer execution foundation`). The branch tracked
`origin/SPARC64`; `origin/main` was an ancestor. The expected prior report said
the branch was one commit ahead, but the checkout's actual upstream comparison
was zero ahead and zero behind. No reset, rebase, branch switch, merge, or force
push was used.

The prior report
[`SPARC64_PHASE1_ARCHITECTURE_AND_EXECUTION_FOUNDATION.md`](SPARC64_PHASE1_ARCHITECTURE_AND_EXECUTION_FOUNDATION.md)
and the original 64-byte integer fixture were left intact. The original fixture
still hashes to
`BF742CAAFF32802CE2021463A1AADF2B37EA6BFAB60511B25944E2DF3FFBE16B`. The
shared `.phase` remains at `IA64-POST-MADT-6`. The final code and this report
were committed together on `SPARC64`; the commit hash and final upstream
divergence are recorded in the engineering handoff.

Builds and run logs are isolated under
`E:\CodexArtifacts\guideXOS_Hypervisor\SPARC64-phase1r1-*`; no generated
build tree or guest image was added to the repository.

## Foundation reproduction and baseline investigations

Before changing the implementation, fresh isolated Debug and Release builds
reproduced `SPARC64MinimalExecution`, `BasicTests`, and
`RiscVDecoderSmokeTest` (3/3 in each configuration). The SPARC test target
undefines `NDEBUG`, and its source has a compile-time error if assertions are
disabled. The original 64-byte binary hash matched the prior report.

The outstanding IA-64 plugin assertion was tested in an isolated detached
checkout of the pre-SPARC parent (`93eed2369b295eb8b67dd654e667f16be11573de`).
That checkout fails at the same assertion as the current branch:

```text
tests/test_isa_plugin.cpp:1551
state2.getCPUState().GetGRNaTPhysical(NUM_GENERAL_REGISTERS)
```

Current Debug and Release `test_isa_plugin` runs both stop at that assertion.
Release assertions are explicitly active for this target. This is a
pre-existing IA-64 NaT serialization failure, not a SPARC regression; it was
not repaired as part of this bounded SPARC phase.

The original Release noncompletion was an optimization-sensitive test-harness
defect. `testIA64PluginInitialEfiImageAllocation()` has side-effecting calls
inside `assert`, including `loadInitialEfiImage()` and `plugin.step()`. With
`NDEBUG`, those calls disappear; the descriptor size stays zero and the loop
near lines 4971–4975 increments by zero. A bounded Release run became CPU-bound
there, and a debugger showed the process in that test. `test_isa_plugin` now
builds with assertions enabled in Release, so it reaches the pre-existing NaT
assertion promptly instead of spinning. The run is reported as failed, not
passed.

Several Windows test targets omitted `ws2_32` even though their sources include
the REST/WebUI server and link Winsock functions. The dependency was added to
`test_vm_isolation`, `test_syscall_dispatcher`, `test_debugger`, `test_profiler`,
and `test_fuzzer`, allowing those CTest entries to build. No AArch64, PPC64, or
MIPS64 test suite is present in this checkout's `tests/` directory or CMake
targets; those suites were not imported from other branches.

## CPU profile and architectural decisions

The ISA is SPARC V9. The implementation profile is UltraSPARC-IIi-compatible,
with a future system target of `sun4u`. The long-term machine direction follows
the QEMU documentation's distinction between its more complete `sun4u` model
and work-in-progress `sun4v` model. QEMU itself was not run in this phase, and
no boot was attempted.

The primary references are the SPARC V9 Architecture Manual R1.4.5 and its
official errata, plus the Oracle-hosted UltraSPARC-IIi User's Manual. Relevant
material includes V9 §§5.2.4–5.2.8 (TPC, TNPC, TSTATE, TT, and TBA), §7.6.1
(normal trap processing), §7.6.2.1 (traps at `MAXTL-1`), and §7.45 of the
2005 V9 instruction reference (`ILLTRAP`). The IIi manual references are
§§14.1.3, 14.2.4, 14.5.9, 17.3.2, and 17.4. Erratum #65 makes PSTATE.TLE
undefined on a RED-state transition.

There is an inconsistency in the IIi manual: overview Table 1-1 prints
`MAXTL=4` alongside five trap levels, while detailed §14.1.3 says the IIi
supports five trap levels (`MAXTL=5`) and §14.2.4 defines `VER.maxtl=5`. The
implementation follows the detailed trap chapter and Version Register
definition. Here `MAXTL` is the greatest valid TL value, so normal execution is
TL0 and trap-stack entries are indexed 1 through 5. The backing array has six
slots because slot 0 is intentionally unused. This preserves both the five
usable nested levels and architectural indexing.

Implemented architectural widths and fields:

| State | Representation and policy |
|---|---|
| TL / MAXTL | 3-bit architectural value represented as `uint8_t`, range 0–5 |
| TPC, TNPC | 64-bit values in each trap entry at indices 1–5 |
| TSTATE | 64-bit encoded value: CCR at bits 39:32, ASI at 31:24, PSTATE at 19:8, CWP at 4:0; reserved fields zero |
| TT | Nine-bit architectural value stored in `uint16_t`, values above `0x1ff` rejected |
| TBA | 64-bit address with bits 14:0 cleared on write/load |
| PSTATE | 12 implemented bits; reserved bits and multiple simultaneous AG/IG/MG selections rejected |
| ASI / CCR / CWP | 8-bit ASI, 8-bit CCR, CWP range 0–7 for the configured eight-window profile |

`SPARC64ISAState::reset()` creates deterministic fixture state (`TL=0`,
`PC=0`, `nPC=4`, and zeroed registers); it is not a claim to implement
UltraSPARC-IIi power-on reset. The configured profile has eight register
windows and no FPU.

## Global registers and trap-entry semantics

The state has four isolated banks of eight global registers: primary, alternate,
interrupt, and MMU. `%g0` reads as zero and ignores writes in every bank.
PSTATE.AG, IG, and MG select the applicable bank; reserved multiple-bit
selections are rejected. Direct selection of all four banks and their isolation
are tested. Ordinary exception entry selects alternate globals by setting AG
and clearing IG/MG. Interrupt and MMU delivery are not implemented.

The only delivered source in this phase is the deliberate V9 `ILLTRAP`
encoding. For `op=00`, `op2=000`, `const22` is ignored and the instruction
causes `illegal_instruction` (`TT=0x10`). Capstone prints the historical
`unimp` alias for these words; the preserved disassembly calls out the V9
meaning explicitly. Other valid-but-unsupported instructions remain distinct
from `ILLTRAP`; this change does not turn them into guest illegal-instruction
traps.

For an ordinary synchronous trap from old TL less than 4, the plugin captures
the current PC and nPC before any sequential advance, writes TPC/TNPC/TSTATE/TT
at `newTL = oldTL + 1`, and preserves CWP for this non-window trap. It then
sets PSTATE.PRIV and AG, clears IE/RED/PEF/AM and IG/MG, preserves MM and TLE,
and sets CLE from the prior TLE. The new handler address is:

```text
TBA[63:15] | (oldTL > 0 ? 1<<14 : 0) | (TT << 5)
nPC = PC + 4
```

With TBA zero and TT `0x10`, the first trap vector is `0x200`; nested trap
vectors use `0x4200`. The CPU returns a distinct `TRAP` result. `CPU::step()`
reports that control transferred successfully while marking the faulting
instruction unretired. The VM counts the trap cycle but not an instruction
retirement, and it does not route this path through IA-64 state or vectors.

When a trap arrives with old TL4 (`MAXTL-1`), the implementation saves entry 5,
enters RED state, and transfers to the IIi RED-state trap vector
`RSTVaddr + 0x40` (`0xFFFFFFFFF0000040`) with nPC four bytes later. PSTATE.RED
and PRIV are set, AG is selected, IE/PEF/AM are clear, MM is `00`, and CLE is
copied from the prior TLE. Because erratum #65 leaves TLE undefined, the
implementation chooses zero for deterministic state. This qualifies RED-state
entry and its vector only. A later trap at TL5 should enter error_state and
request WDR, but that transition is not simulated: the plugin reports the
unsupported boundary without changing SPARC state and the VM stops in ERROR.
A subsequent trap while already in RED state is also diagnosed without
fabricated delivery.

An out-of-band misaligned PC is not proof of an architectural alignment
exception. A misaligned externally initialized PC is rejected before fetch,
leaves state unchanged, does not retire, and is reported as invalid VM state.
SPARC `mem_address_not_aligned` (`TT=0x34`) can be raised by a misaligned
control-transfer target, but JMPL and its delayed control-transfer semantics
are not implemented here. No guest alignment trap is claimed.

## Serialization, VM interfaces, and fixture evidence

SPARC plugin serialization uses magic `S9ST` and version 2 (1,476 bytes).
It includes TL, all five active trap records plus unused slot 0, TBA, PSTATE,
ASI, CCR, CWP, PC/nPC, all four global banks, and all configured windows in
big-endian form. Version 1 (1,116 bytes) remains accepted: its old globals map
to primary, while new banks and trap/control state are initialized to zero.
Invalid reserved fields, TL/TT ranges, TBA low bits, nonzero `%g0` storage, and
nonzero slot 0 are rejected. Round trips and continued execution are tested at
TL0, TL1, and nested TL2.

This is ISA-plugin state serialization, not full VM checkpoint support. The
legacy VM snapshot path still stores IA-64 `CPUState`: debugger boundary
snapshots are skipped for SPARC, `captureVMSnapshot()` throws an explicit
unsupported error, restore returns false, and `getCPUState()` throws rather
than returning IA-64 state. These limits are covered and documented.

The nested fixture is `test_programs/sparc64/phase1r1_nested_traps.s` and its
16,904-byte binary. SHA-256:
`6B45FCE2D107DE0607B9DC64694CA38B98270DD44006190087F1619E74053B0F`.
No SPARC assembler was available. Capstone 6.0.0 in SPARC V9 big-endian mode
independently decoded the new fixture; its disassembly is preserved at
[`phase1r1_nested_traps.disassembly.txt`](../../test_programs/sparc64/phase1r1_nested_traps.disassembly.txt).
The source, binary and run instructions are in
[`test_programs/sparc64/README.md`](../../test_programs/sparc64/README.md).

Both VMs execute the fixture through `VirtualMachine::step()`. One path restores
serialized state into the other at TL0, TL1, and TL2 after deliberately
perturbing the destination state; both continue to execute the same handlers
and match at trap boundaries. The tested trace is:

| Boundary | Operation | Architectural result |
|---|---|---|
| TL0, PC `0x0` | `nop` | Retires; PC/nPC become `0x4/0x8` |
| TL0, PC `0x4` | `illtrap 1` | Does not retire; TL1, TPC/TNPC=`0x4/0x8`, TT=`0x10`, vector `0x200/0x204` |
| TL1, PC `0x200` | `nop` | Handler instruction retires; PC/nPC=`0x204/0x208` |
| TL1, PC `0x204` | `illtrap 2` | Does not retire; TL2, TPC/TNPC=`0x204/0x208`, TT=`0x10`, vector `0x4200/0x4204` |
| TL2, PC `0x4200` | `sethi 0x48d14,%g1` | Handler executes; alternate `%g1` becomes `0x12345000`; primary `%g1` stays `0xaabbccdd` |
| TL2–TL4 | `illtrap 3` and handler `sethi` | Separate entries 3 and 4 are saved; vectors and states match in both VMs |
| TL4, PC `0x4204` | `illtrap 3` | Does not retire; TL5/RED, entry 5 saved, PC/nPC=`0xFFFFFFFFF0000040/0xFFFFFFFFF0000044` |
| TL5 | Another `ILLTRAP` attempt | Explicit unsupported error_state/WDR boundary; no state mutation and no retirement |

## Build and regression results

Fresh isolated Debug and Release configurations used GNU C++ 15.2.0 and
Ninja. The SPARC qualification target compiles with assertions enabled in both
configurations (`NDEBUG` is undefined and guarded at compile time). Each
configuration passed all six focused CTest entries:

| Test | Debug | Release |
|---|---:|---:|
| `BasicTests` | PASS | PASS |
| `VMCheckpointTests` | PASS | PASS |
| `VMIsolationTests` | PASS | PASS |
| `RiscVDecoderSmokeTest` | PASS | PASS |
| `SPARC64MinimalExecution` | PASS | PASS |
| `SPARC64TrapEntry` | PASS | PASS |
| **Focused CTest total** | **6/6** | **6/6** |

The complete registered CTest list has 14 entries. Debug passed 11, reproduced
the pre-existing `SyscallTests` and `DebuggerTests` failures, and could not run
`ELFValidationTests` because that target does not link the IA-64 plugin,
profiler, and other required implementation sources. Release passed 12,
reproduced the pre-existing `DebuggerTests` failure, and had the same ELF
validation link failure. A detached clean worktree at the pre-SPARC commit
`c2ca3af2c9061b0fe83571e83517545e20bcd74b` reproduced the Debug syscall
assertion, Debug debugger slot assertion, Release debugger `No active CPU`
failure, and ELF validation link failure. In Release, the debugger test's
`assert(vm.init())` side effect is removed by `NDEBUG`, which explains its
baseline `No active CPU` outcome. These failures are not SPARC regressions.

The standalone RISC-V guest-memory fetch/decode harness also built and exited
successfully in Debug and Release. `test_isa_plugin` is the one available
plugin-suite failure: both configurations fail at the same NaT assertion,
which was reproduced in the pre-SPARC parent. The bounded original Release run
was a nonterminating NDEBUG test-harness path and is now a prompt assertion
failure with test assertions enabled. No result is represented as passing when
it failed or did not complete.

## Acceptance gate matrix

| Gate | Status | Evidence |
|---|---|---|
| G0 — Repository identity and prior evidence | PASS | Actual branch/base/upstream recorded; initial worktree clean; prior report and integer fixture preserved; shared `.phase` untouched |
| G1 — Original integer foundation reproduced | PASS | Fresh Debug/Release before implementation, original fixture hash, SPARC test, BasicTests and RISC-V decoder smoke all reproduced |
| G2 — Baseline build/shared issues investigated | PASS | IA-64 NaT failure reproduced in pre-SPARC parent; Release hang root cause found and assertion-enabled path now bounded; missing suites identified |
| G3 — UltraSPARC-IIi trap profile documented | PASS | V9/IIi rules, manual table inconsistency, MAXTL choice, PSTATE/TBA/vector/RED rules recorded |
| G4 — Trap-stack state implemented and qualified | PASS | TL0–5 model, five indexed entries, TPC/TNPC/TSTATE/TT save and boundary checks |
| G5 — Global banks and selection | PASS | Primary, alternate, interrupt, MMU banks; PSTATE selection, isolation, `%g0`, trap alternate-bank entry tested |
| G6 — Precise illegal-instruction trap | PASS | V9 `ILLTRAP`, TT `0x10`, pre-advance PC/nPC capture, correct TSTATE/PSTATE/vector, no retirement |
| G7 — Genuine handler execution | PASS | Handler NOP and SETHI execute through VM stepping after delivery |
| G8 — Nested ordinary trap | PASS | Separate TL1–TL4 trap entries and TL>0 vector construction through VM execution |
| G9 — Alignment behavior classification | PARTIAL | Malformed external PC is safely diagnosed; architectural JMPL target trap (`TT=0x34`) is deferred with JMPL |
| G10 — MAXTL and RED boundaries | PARTIAL | TL4-to-TL5 RED entry and vector qualify; TL5 error_state/WDR and further RED trap processing are diagnosed but not modeled |
| G11 — Serialization and restoration | PASS | Version 2 plugin state plus v1 compatibility; state perturb/restore and continued execution at TL0/1/2; full VM checkpoint is explicitly deferred |
| G12 — Independent VM agreement | PASS | Two separately initialized VMs match serialized architectural state at significant boundaries |
| G13 — Debug and optimized Release | PASS | Six focused tests pass in each configuration; SPARC assertions active in Release |
| G14 — Applicable shared regressions | PASS | Full CTest results recorded; focused/shared execution tests pass; IA-64 syscall/debugger failures and ELF link failure reproduced on clean pre-SPARC commit; plugin failure independently shown pre-existing; absent architecture suites separately recorded |
| G15 — Documentation and phase tracking | PASS | This report, fixture README/disassembly, and `.phase-sparc64` closeout; `.phase` unchanged |

## Outcome, deferred work, and next milestone

**Outcome A — `SPARC64_FOUNDATION_AND_TRAP_ENTRY_ACCEPTED`.** The integer
foundation is reproduced, ordinary precise and nested traps are genuinely
qualified, and the outstanding shared failure is independently established as
pre-existing. G9 and G10 are partial only for behavior explicitly excluded from
this acceptance scope; the qualified TL4-to-TL5 RED-state entry is included.

Deferred functionality includes JMPL and delayed control transfer, authentic
alignment faults, RED-state handler execution and subsequent RED traps,
error_state/WDR reset processing, trap return (`DONE`/`RETRY`), interrupts, MMU
and TLB behavior, SAVE/RESTORE and spill/fill, broader instruction coverage,
full VM checkpoints, firmware, sun4u devices, floating point/VIS, and Linux
boot. No sun4v behavior is introduced.

The next precise milestone is **SPARC64-2: implement and qualify aligned JMPL
with its link-register and delay-slot semantics, then verify an unaligned JMPL
target raises `mem_address_not_aligned` (`TT=0x34`) precisely with no link
write or delay-slot execution**. Keep the VM state architecture-specific and
continue to test at least two independent VMs.

No owner intervention is required. The separate IA-64 NaT assertion remains a
known baseline defect for its own workstream.

## Architectural references

- [SPARC International — V9 architecture manual and specifications](https://sparc.org/technical-documents/specifications/) — V9 manual R1.4.5, §§5.2.4–5.2.8, §§7.6.1 and 7.6.2.1.
- [SPARC International — V9 errata](https://sparc.org/errata-for-v9/) — erratum #65 (TLE may be undefined on RED-state transitions); also checked for trap semantics.
- [Oracle — UltraSPARC-IIi User's Manual](https://www.oracle.com/technetwork/server-storage/sun-sparc-enterprise/documentation/sparc-2i-usersmanual-2516677.pdf) — §§14.1.3, 14.2.4, 14.5.9, 17.3.2, 17.4.
- [Oracle — SPARC Architecture 2005 instruction reference](https://www.oracle.com/technetwork/server-storage/sun-sparc-enterprise/documentation/sparc-arch-2005-2516667.pdf) — §7.45, ILLTRAP encoding and exception.
- [QEMU — SPARC64 system emulation](https://www.qemu.org/docs/master/system/target-sparc64.html) — `sun4u` and `sun4v` platform distinction; no QEMU execution evidence is claimed.
