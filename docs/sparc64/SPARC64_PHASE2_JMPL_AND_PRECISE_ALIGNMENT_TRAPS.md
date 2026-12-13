# SPARC64-2 — JMPL and Precise Alignment Traps

**Date:** 2026-12-13
**Primary outcome:** `SPARC64_JMPL_AND_ALIGNMENT_TRAPS_ACCEPTED`
**Profile:** SPARC V9 instruction semantics, with UltraSPARC-IIi address and trap choices
**Repository:** `D:\dev\guideXOSHypervisor_SPARC64`, branch `SPARC64`

## Result

The production SPARC64 plugin now decodes and executes both JMPL operand forms,
implements the architectural delayed transfer with the PC/nPC pair, writes the
original PC to `rd`, and raises the genuine V9 `mem_address_not_aligned` trap
(`TT=0x34`) for unaligned targets. The tests exercise real `VirtualMachine::step()`
execution, including a link-reading delay slot, a leaf call/return, a JMPL DCTI
couple, all three alignment residues, nested trap entry, trap-handler
execution, and plugin-state restoration before the delay slot.

The new JMPL/alignment target passes in Debug and optimized Release with
assertions enabled. The Phase 1R1 focused baseline also passes in both modes.
Full CTest results and their pre-existing failures are recorded below.

## Repository identity and preservation

At start, the checkout was clean at
`d2953d5c948edb5c755b4a0bc36676857e96987f` on `SPARC64`, exactly equal to
`origin/SPARC64` (zero ahead, zero behind). The accepted Phase 1R1 report,
source fixture, and retained build trees were left intact. `.phase` was not
modified. Phase 2 builds and logs are isolated under
`E:\CodexArtifacts\guideXOS_Hypervisor\SPARC64-phase2-baseline-d2953d5-{debug,release}`.

The implementation was committed locally as
`57605bde457f6676459a818dce1d65484a8b1368`, directly on top of the accepted
starting commit. At closeout, the public HTTPS read endpoint still reported
`origin/SPARC64` at `d2953d5c948edb5c755b4a0bc36676857e96987f`; SSH push access
was rejected for a missing public key, and the credential-backed HTTPS push
did not complete. The commit remains local. The final report/marker closeout
commit is recorded in the Git handoff.

## Reproduced baseline

Before implementation, these six tests passed in fresh Debug and optimized
Release builds: `BasicTests`, `VMCheckpointTests`, `VMIsolationTests`,
`RiscVDecoderSmokeTest`, `SPARC64MinimalExecution`, and `SPARC64TrapEntry`.
The optimized SPARC test target compiles with `-UNDEBUG`; assertions remain
active in Release. The qualification toolchain is CMake 4.3.1, Ninja 1.13.2,
and MinGW-w64 GCC 15.2.0.

The preserved Phase 1R1 full CTest trees were also run unchanged to recheck the
accepted suite shape:

| Baseline configuration | Result | Existing failures or blocks |
|---|---:|---|
| Debug, 14 tests | 11 passed | `SyscallTests` assertion at `test_syscall_dispatcher.cpp:81`; `DebuggerTests` assertion at `test_debugger.cpp:40`; `ELFValidationTests` not run because `test_elf_validation.exe` is absent after its known link failure |
| Release, 14 tests | 12 passed | `DebuggerTests` fails with `No active CPU`; `ELFValidationTests` not run because the executable is absent after its known link failure |

The Phase 1R1 report separately records a pre-existing IA-64 NaT serialization
assertion in `test_isa_plugin` and the Release assertion-side-effect issue. No
unrelated IA-64 fixes were made in this phase.

## Architectural basis

The implementation follows these sources and sections:

- [SPARC V9 Architecture Manual](https://www.cs.utexas.edu/~novak/sparcv9.pdf): §A.24 (JMPL fields, target, link, and exceptions); §§5.1.3.1 and 6.3.4 (PC/nPC and delayed-control transfer); §5.2.1.7 (PSTATE.AM); §2.57 (reserved-field terms).
- [SPARC V9 errata](https://sparc.org/errata-for-v9/): erratum #90 corrects “PC-relative” to “register-indirect” for JMPL. Erratum #77 permits either trapping on nonzero reserved instruction fields or ignoring them and executing as if zero; this profile chooses the latter for JMPL register-form bits 12:5.
- [UltraSPARC-IIi User’s Manual](https://www.oracle.com/technetwork/server-storage/sun-sparc-enterprise/documentation/sparc-2i-usersmanual-2516677.pdf): §§6.1 and 14.1.7 (32-bit address masking and the 44-bit VA hole); §14.1.11 (implementation-dependent high link bits and address-mask behavior); §17.3.2 (RED-state vector).
- [UltraSPARC Architecture 2005 specification](https://www.oracle.com/technetwork/server-storage/sun-sparc-enterprise/documentation/sparc-arch-2005-2516667.pdf): §6.3.4 and Table 6-5 (new PC/nPC values); §6.3.4.7 (DCTI couples are deprecated); JMPL instruction definition (§7.47) for field layout, alignment, and alias forms.

The 2005 UltraSPARC document is used to make the DCTI-couple disposition
explicit. The selected V9 pair semantics are implemented by the architectural
PC/nPC state; the compatibility warning is that software should avoid relying
on DCTI couples in later UltraSPARC implementations.

## Decoder, execution, and retirement

JMPL is decoded as Format 3 (`op=2`, `op3=0x38`) with `rd`, `rs1`, `i`, and
either `rs2` or signed `simm13`. Both sources are captured before `rd` is
written. Unsigned 64-bit addition supplies the specified wraparound. In the
register form, bits 12:5 do not affect execution, following the permitted
reserved-field choice in erratum #77. `rd=%g0` is suppressed by the existing
register file. Tests cover all 32³ combinations of `rd/rs1/rs2` through the
production decoder and handler, plus end-to-end VM cases for register aliases,
window overlap, `%g0`, and multiple CWP values.

The disassembler prints JMPL and its synthetic `jmp`, `ret`, and `retl` aliases.
It does not add separate execution handlers for those aliases.

`SPARC64ISAPlugin::execute()` owns PC/nPC advancement. `CPU::step()` delegates
to the plugin and records its retirement result; neither `CPU::step()` nor
`VirtualMachine::step()` applies an additional sequential PC increment. For a
JMPL at `PC=P`, `nPC=N`, and target `T`, the post-step state is `PC=N`, `nPC=T`.
An ordinary delay-slot instruction then advances to `PC=T`, `nPC=T+4`. The
JMPL handler never executes its delay slot.

| Step | PC | nPC | Result |
|---|---:|---:|---|
| Initial forward fixture | `0` | `4` | `%g1=0x0c` |
| JMPL retires | `4` | `0x0c` | `%g2=0`, original PC link |
| Delay slot reads `%g2` | `0x0c` | `0x10` | `%g3=0` |
| Target instruction | `0x10` | `0x14` | `%g4=2`; sequential address `8` remains skipped |

The leaf fixture calls address `0x10` with `%o7=0`, reads `%o7` in the call
delay slot, and returns with `jmpl %o7+8, %g0`. Its call and return delay slots
each execute once. A backward transfer and an intentionally nonsequential
incoming nPC are also exercised. A JMPL in another JMPL's delay slot produces
the tested couple trace `0/4 -> 4/0x20 -> 0x20/0x30 -> 0x30/0x34`.

## Addressing modes and boundaries

With `PSTATE.AM=0`, the full 64-bit effective address is retained. The tested
VM memory range executes normally; a target in the UltraSPARC-IIi VA hole is
diagnosed before the link or PC/nPC changes. An instruction PC in that hole is
also diagnosed as an unsupported instruction-access boundary. The emulator
does not implement I-MMU translation or architectural instruction-access-fault
delivery.

With `PSTATE.AM=1`, instruction memory accesses use the low 32 bits, while the
architectural target written into nPC retains its high bits. This matches the
V9 behavior that preserves high bits in nPC for a control transfer while
masking instruction addresses at the memory interface. UltraSPARC-IIi link
values and trap-saved TPC/TNPC use low 32 bits. Tests cover a high PC, a
high-valued JMPL target fetched through its low-32-bit address, the link value,
and alignment-trap TPC/TNPC values.

Full MMU/TLB behavior, address protection, disabled-MMU distinctions, and
instruction-access/data-access fault delivery remain outside this phase. When
the modeled 44-bit address-hole boundary is recognized, execution stops with a
diagnostic rather than fabricating success.

## Precise alignment exceptions

The target is checked before the link write. Each target with low bits `01`,
`10`, or `11` raises `TT=0x34` through the accepted common trap-entry path. Both
register and immediate target forms are tested at each residue. The matrix
also includes `rd==rs1`, `rd==rs2`, a windowed destination, CWP 0/3/7, and
recognizable sentinel values. The assertions inspect the interrupted primary
global bank where needed and the original window for windowed destinations.

For a delivered trap, TPC/TNPC are the faulting instruction's original PC/nPC;
the trap stack retains earlier entries; `rd` is unchanged; the delay slot and
target do not execute; and the faulting instruction is not counted as retired.
TL0 vectors to `TBA+0x680`; an already active TL1 trap vectors to
`TBA+0x4680`. A real handler instruction executes after nested alignment entry.
At TL4, the shared trap path records TT in TL5 and enters the existing RED
vector at `RSTVaddr+0x40`. At MAXTL and when already in RED_state, the existing
unsupported-boundary diagnostic leaves the serialized plugin state unchanged.

The tests also retain CCR, ASI, CWP, the destination, and earlier trap frames
across ordinary alignment entry. The TL4 transition follows the existing
accepted RED-state path; continued RED/error-state operation and WDR handling
remain deferred.

## Delay-slot exceptions and serialization

An aligned JMPL retires and commits its link before the delay-slot ILLTRAP
executes. The ILLTRAP saves `TPC=4`, `TNPC=0x20`, and `TT=0x10`; the original
link remains committed, and the target instruction has not executed. A handler
instruction then executes through the VM step path.

Two independently initialized VMs exercise plugin-state restoration just after
JMPL. One continuation uses a normal delay slot and target: after restoration,
the slot observes link `0x100`, the target writes its result, and serialized
ISA state matches the uninterrupted VM after each step. A second restored
continuation raises ILLTRAP in the delay slot and compares trap state and
handler continuation. The test covers PC/nPC, global banks, CWP, CCR, PSTATE,
and trap frames through the existing version 2 plugin-state format; legacy
version 1 compatibility remains covered by the existing Phase 1R1 test.

This is plugin-state serialization only. It does not claim full VM checkpoint
support or restoration of cycle counters, devices, schedulers, and VM control
state.

## Fixtures and provenance

The two fixtures are kept with assembly sources and an independent disassembly:

| Fixture | Bytes | SHA-256 |
|---|---:|---|
| `phase2_jmpl_forward.bin` | 16 | `D84F846E0C9465EE17EA3439DE6081350217DE85FD50C3011E31BF2233F83584` |
| `phase2_jmpl_leaf_call.bin` | 28 | `599EE6E43D4DF194ED7AAE14D8DEA23BC4F6E072640C223E9582775C5D3F105E` |

The binaries were manually encoded from the V9 fields and independently
disassembled with Capstone 6.0.0, Python 3.12.10, `CS_ARCH_SPARC`,
`CS_MODE_V9 | CS_MODE_BIG_ENDIAN`. The full output is
[`phase2_jmpl.disassembly.txt`](../../test_programs/sparc64/phase2_jmpl.disassembly.txt);
assembly and expected initial values are in the corresponding `.s` files. No
SPARC assembler, SPARC objdump, or QEMU SPARC system emulator was present in
the checked tool paths. QEMU differential execution was therefore unavailable.
Filtered console traces emitted by actual fixture execution are retained in
[`phase2_jmpl.execution-traces.txt`](../../test_programs/sparc64/phase2_jmpl.execution-traces.txt).
Each forward and leaf fixture is independently initialized in two VMs; their
serialized ISA states are compared after every instruction step.

## Regression qualification

The focused Debug and optimized Release runs both pass all seven tests:
`BasicTests`, `VMCheckpointTests`, `VMIsolationTests`,
`RiscVDecoderSmokeTest`, `SPARC64MinimalExecution`, `SPARC64TrapEntry`, and
`SPARC64JMPLAndAlignment` (7/7 each). Release assertions are active.

The current fresh Phase 2 CTest inventory has 15 tests because of the new
JMPL/alignment entry. Full current-tree results:

| Current configuration | Result | Failures or blocks |
|---|---:|---|
| Debug, 15 tests | 12 passed | The same `SyscallTests` and `DebuggerTests` assertions as baseline; ELFValidation not run after the same link failure |
| Release, 15 tests | 13 passed | The same `DebuggerTests` `No active CPU` failure as baseline; ELFValidation not run after the same link failure |

The ELF validation linker output contains the same missing IA-64/loader symbols
recorded in Phase 1R1 (including `ComputeIa64EfiAliasBase`, `IA64ISAPlugin`,
`Profiler`, and `InstructionEx`). The new SPARC64 test passes in both full
runs. All other CTest entries pass, and there are no new shared regression
failures relative to the retained Phase 1R1 suite.

## Acceptance gates

| Gate | Status | Evidence |
|---|---|---|
| G0 Repository identity and evidence preserved | PASS | Start SHA and clean/upstream state recorded; retained artifacts and shared `.phase` untouched |
| G1 Phase 1R1 focused baseline | PASS | Six focused tests passed in Debug and Release before implementation; trap/serialization tests repeated |
| G2 Encoding and independent disassembly | PASS | V9 Format 3 words plus Capstone disassembly and hashes retained |
| G3 Both JMPL operand forms | PASS | Register and simm13 VM execution, including signed boundaries |
| G4 Link and aliasing | PASS | Original PC link, link-visible slot, all register-field combinations, window overlaps, `%g0` |
| G5 PC/nPC delayed execution | PASS | Forward, backward, nonsequential nPC, and DCTI-couple VM traces |
| G6 Indirect call and leaf return | PASS | `%o7` call, `%o7+8` return, both delay slots |
| G7 Three alignment residues | PASS | Residues 1/2/3 in register and immediate forms |
| G8 Precise state and no side effects | PASS | TPC/TNPC/TT, destination sentinels, retirement count, skipped slot/target |
| G9 Nested alignment traps | PASS | Active TL1 to TL2, retained prior frame, real handler; TL4 to TL5 RED entry |
| G10 Delay-slot ILLTRAP TNPC | PASS | `TPC=4`, `TNPC=0x20`, `TT=0x10`, retained JMPL link, handler execution |
| G11 Delayed-state serialization | PASS | Normal and trapping delay slots restored and continued in two independent VMs |
| G12 Addressing/couple boundaries | PASS | AM0, AM1, VA-hole diagnostic, errata choice, DCTI-couple trace and deferred MMU boundary |
| G13 Determinism | PASS | Independent VMs serialize identically at each tested continuation boundary |
| G14 Debug and Release focused qualification | PASS | 7/7 in both, assertions enabled |
| G15 Applicable shared regressions | PASS | Shared VM/checkpoint/isolation and RISC smoke tests pass; full baseline failures match prior accepted report |
| G16 Documentation, artifacts, and phase tracking | PASS | This report, fixture README/disassembly, and `.phase-sparc64` closeout |

## Limitations and next phase

This phase does not implement CALL, conditional branches, annul behavior,
SAVE/RESTORE, window rotation, trap return via DONE/RETRY, full RED/error-state
continuation, MMU/TLB translation or architectural access-fault delivery,
interrupts, floating point, firmware, full VM checkpoints, or OS boot. JMPL
does not imply support for other delayed control-transfer instructions.

**Recommended next phase:** SPARC64-3 should establish the privileged-state and
trap-return prerequisites needed to qualify DONE/RETRY, beginning with a narrow
TSTATE/TPC/TNPC restore model and explicit DCTI-couple boundaries. Do not add
general conditional branches until that trap-return path is independently
tested.

## Engineering handoff

1. Supported forms: register and signed-immediate JMPL, plus disassembly aliases.
2. Link value: the original PC, with UltraSPARC-IIi low-32 behavior under AM=1.
3. Delay slot: executes on a later VM step, exactly once in the qualified paths.
4. Leaf call/return: `%o7` call and `%o7+8` return pass.
5. Aliasing and windows: qualified across all register triples and multiple CWP values.
6. Address modes: AM=0/AM=1 fetch and link behavior; full MMU behavior deferred.
7. Alignment: all three nonzero residues trap precisely.
8. Faulting link: unchanged for every delivered alignment trap.
9. Delay exception: saves the pending target to TNPC.
10. Restoration: plugin-state restoration resumes both normal and trapping delayed flows.
11. Regressions: focused current shared gates pass; full suite is compared against retained Phase 1R1 results.
12. Commit/sync: recorded in the final closeout.
13. Unsupported: MMU/TLB/access-fault delivery, trap return, complete RED/error handling, and unrelated ISA features listed above.
14. Next milestone: narrow privileged trap-state restore plus DONE/RETRY qualification.
15. Owner intervention: none expected unless remote synchronization is blocked by authentication or repository policy.
