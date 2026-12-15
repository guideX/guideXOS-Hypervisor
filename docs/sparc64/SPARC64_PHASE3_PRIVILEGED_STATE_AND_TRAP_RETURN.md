# SPARC64-3 — Privileged State and Trap Return

**Date:** 2026-12-14  
**Primary outcome:** `SPARC64_PRIVILEGED_TRAP_RETURN_ACCEPTED`  
**Profile:** SPARC V9 integer trap subset with UltraSPARC-IIi/sun4u choices  
**Repository:** `D:\dev\guideXOSHypervisor_SPARC64`, branch `SPARC64`

## Result

The production SPARC64 plugin now executes a narrow privileged-register
subset, raises the V9 privileged-opcode trap, and performs genuine guest
`DONE` and `RETRY` returns. The return instruction snapshots the active trap
frame before restoring CCR, ASI, PSTATE, CWP, PC/nPC and TL. It does not restore
handler GPRs or window contents. Guest fixtures run through
`VirtualMachine::step()` and compare serialized ISA state between two
independently initialized VMs at each step.

Guest `RETRY` repairs a real unaligned JMPL in its handler and successfully
reexecutes it. A separate bounded fixture repeats the unchanged fault. Delay
slot coverage includes both `DONE` resuming a pending target and `RETRY`
restoring the nonsequential PC/nPC pair before the same slot exception recurs.
Nested fixtures qualify inner `DONE` and inner corrected `RETRY`, followed by
the outer `DONE`.

## Repository and preserved state

The starting checkout was the `SPARC64` branch at
`5a1bf76bf0726b939bf2ebcfa167c0bd35e5fc53`, clean and equal to its configured
`origin/SPARC64` tracking ref. No other user's work was present. The accepted
Phase 2 report and artifacts were read and retained. The shared `.phase` file
remains unchanged. The implementation and fresh baseline build trees are
outside each other's source snapshots; all qualification outputs are under
`E:\CodexArtifacts\guideXOS_Hypervisor`.

The repository's `core.sshCommand` is Windows OpenSSH. `ssh-agent` has the
owner's existing `github_leon2` key loaded. TortoiseGit is configured to use
its installed `TortoiseGitPlink.exe`, and an existing `.ppk` file is present;
no Pageant process was running. The remote is the SSH URL for
`guideX/guideXOS-Hypervisor`, with `SPARC64` tracking `origin/SPARC64`. A
bounded OpenSSH `git ls-remote` returned `Permission denied (publickey)`; a
batch TortoiseGitPlink probe using the existing `.ppk` stalled without a
result and was stopped. No global authentication setting was changed and no
HTTPS fallback was attempted. The current remote SHA is therefore unverified.

## Reproduced Phase 2 baseline

The clean source snapshot is exactly the starting commit. The seven focused
Phase 2 CTest entries passed in Debug and optimized Release; the SPARC test
target uses `-UNDEBUG` in Release. The toolchain is CMake 4.3.1, Ninja 1.13.2,
and MinGW-w64 GCC 15.2.0. CMake's exact baseline inventory is 15
registered tests. `test_isa_plugin` is a separate executable and is not part
of CTest.

| Baseline run | Result | Detail |
|---|---:|---|
| Phase 2 focused, Debug | 7/7 passed | `BasicTests`, `VMCheckpointTests`, `VMIsolationTests`, `RiscVDecoderSmokeTest`, `SPARC64MinimalExecution`, `SPARC64TrapEntry`, `SPARC64JMPLAndAlignment` |
| Phase 2 focused, Release | 7/7 passed | Same seven; assertions enabled |
| Full CTest, Debug | 12/15 passed | `SyscallTests` assertion at `test_syscall_dispatcher.cpp:81`; `DebuggerTests` assertion at `test_debugger.cpp:40`; `ELFValidationTests` executable unavailable after the known link failure |
| Full CTest, Release | 13/15 passed | `DebuggerTests` fails with `No active CPU`; `ELFValidationTests` executable unavailable after the known link failure |
| Separate `test_isa_plugin`, Debug and Release | failed in both | Existing IA-64 NaT serialization assertion at `test_isa_plugin.cpp:1551`; not registered with CTest |

An all-target Ninja build also encounters unrelated MinGW Winsock link errors
in `test_bootstrap`. Registered CTest targets were built directly to run the
suite. The `test_elf_validation` target independently reproduces unresolved
IA-64/loader symbols. These failures match the accepted Phase 2 report; no
shared architecture code was changed to address them.

## Architectural basis and profile choices

- [SPARC V9 Architecture Manual](https://www.cs.utexas.edu/~novak/sparcv9.pdf): §A.11 (`DONE`/`RETRY`), §A.43 (`RDPR`), §A.62 (`WRPR`), privileged register definitions, trap priority and PSTATE/TSTATE fields.
- [Official SPARC V9 errata](https://sparc.org/errata-for-v9/): erratum 77 permits either trapping on reserved instruction fields or ignoring them and executing as zero; this profile ignores the reserved bits in `RDPR` and `DONE`/`RETRY` encodings.
- [UltraSPARC-IIi User's Manual](https://www.oracle.com/technetwork/server-storage/sun-sparc-enterprise/documentation/sparc-2i-usersmanual-2516677.pdf): §§14.1.5 and 14.1.7 (MAXTL/RED, address masking and 44-bit VA range), §14.5.9 (global bank selection and TSTATE restoration).
- Supplementary emulator cross-check: [QEMU SPARC translator at pinned revision `34e8182053c065e5e99017f798fb79259e26f583`](https://fuchsia.googlesource.com/third_party/qemu/%2B/34e8182053c065e5e99017f798fb79259e26f583/target/sparc/translate.c). It is corroborating implementation evidence, not the authority for IIi-specific behavior.

Standard V9 defines the privileged-opcode trap as TT `0x11` and the
illegal-instruction trap as TT `0x10`. Exception priority gives the
privileged-opcode trap precedence when privilege and encoding/TL checks fail
together. For this IIi profile, trap-stack register access at TL0 and reserved
register/function selectors deliver TT `0x10`; nonprivileged execution
delivers TT `0x11` first. Reserved instruction bits are ignored following the
erratum's permitted choice. A valid but unimplemented selector reports a
profile diagnostic and does not fabricate a zero value.

## Implemented register and return behavior

| Instruction | Supported behavior |
|---|---|
| `RDPR` | `%tpc`, `%tnpc`, `%tstate`, `%tt` from the active TL frame; `%pstate`, `%tl`, `%cwp` from live state. Full-width destination writes and `%g0` suppression apply. TSTATE reserved bits read as zero. |
| `RDPR` valid but deferred | Diagnosed as unsupported; no fabricated destination value. |
| `RDPR` reserved selector 16–30 | Illegal-instruction trap TT `0x10`. |
| `WRPR` | `%tpc`, `%tnpc`, `%tstate`; register and signed `simm13` forms calculate `rs1 XOR operand`. TPC/TNPC low alignment bits are cleared. TSTATE writes only supported CCR/ASI/PSTATE/CWP fields and do not modify live state. |
| `WRPR` valid but deferred | Diagnosed as unsupported. Reserved selector 15–31 traps TT `0x10`. |
| `DONE` | PC=TNPC, nPC=TNPC+4, restore saved state, decrement TL once. It is non-delayed. |
| `RETRY` | PC=TPC, nPC=TNPC, restore saved state, decrement TL once. It preserves nonsequential pairs and permits the original exception to recur. |

On UltraSPARC IIi, the writable TSTATE subset represented here includes all
eight CCR bits, all ASI bits, the twelve implemented PSTATE bits including
AG/IG/MG, and the three-bit CWP used by its eight windows. Reserved TSTATE bits,
reserved PSTATE bits, mutually exclusive bank selections, MM=3, RED in an
ordinary saved frame, invalid addresses and misaligned return addresses are
rejected before any live state changes. The historical trap-stack entry is
left stored after return; its accessibility is controlled by current TL and
the architecture does not promise its post-return contents.

The return path first copies the active frame at the original TL. It validates
the whole selected return pair and saved TSTATE, then restores CCR, ASI, PSTATE,
CWP, PC/nPC and TL. Register banks are reselected through restored PSTATE;
handler changes to GPRs and register-window contents are not rolled back. DONE
uses TNPC and ignores TPC. RETRY does not synthesize TNPC as TPC+4. The VM's
ordinary retirement interface counts a successful return once; traps do not
retire the faulting instruction and no generic PC advance overwrites return
state.

## Guest execution evidence

The complete, human-readable assembly and reproducible manual encoders are
[`phase3_trap_return.s`](../../test_programs/sparc64/phase3_trap_return.s) and
[`generate_phase3_fixtures.py`](../../test_programs/sparc64/generate_phase3_fixtures.py).
Nine compact big-endian images are generated. Their hashes are in
[`phase3_trap_return.sha256.txt`](../../test_programs/sparc64/phase3_trap_return.sha256.txt),
their independent disassembly is in
[`phase3_trap_return.disassembly.txt`](../../test_programs/sparc64/phase3_trap_return.disassembly.txt),
and actual captured guest execution output is in
[`phase3_trap_return.execution-traces.txt`](../../test_programs/sparc64/phase3_trap_return.execution-traces.txt).

Capstone Python package 5.0.9 in SPARC V9 big-endian mode decoded integer,
JMPL and ILLTRAP words. Capstone does not emit RDPR/WRPR/DONE/RETRY; their raw
words are retained and their Format 3 fields are decoded by the artifact script
against the manual's instruction definitions. Capstone prints ILLTRAP's
historical `unimp` alias. No SPARC cross-assembler, SPARC-enabled objdump, or
QEMU SPARC system emulator was found in the checked tool paths.

| Fixture | Result observed in guest execution |
|---|---|
| `phase3_done.bin` | ILLTRAP enters TL1 at PC/nPC `0x200/0x204`, TT `0x10`; handler RDPR reads saved TPC/TNPC/TSTATE/TT/TL; DONE resumes at `4/8`, restores CCR/ASI/PSTATE/CWP, skips handler successor, and subsequent guest instructions execute. |
| `phase3_retry_repair.bin` | Unaligned JMPL raises TT `0x34`; link and slot are unchanged. Guest handler increments windowed `%l0` from `0x301` to `0x304`; RETRY returns to `0/4`; JMPL retires with link 0, its slot runs once and target executes. |
| `phase3_retry_repeat.bin` | Three bounded unchanged JMPL faults each return to `0/4`; each raises TT `0x34` again without link/slot side effects or TL leakage. |
| `phase3_delay_done.bin` | Slot ILLTRAP saves TPC/TNPC `4/0x20`; DONE resumes at `0x20/0x24`, skips its handler successor, preserves the committed JMPL link and executes the pending target once. |
| `phase3_delay_retry.bin` | RETRY restores `4/0x20`; the same slot ILLTRAP raises TT `0x10` again with identical saved pair and TSTATE. The original jump is not replayed, its link remains committed, and no slot side effect occurs. No guest correction of this ILLTRAP is claimed. |
| `phase3_modify_context.bin` | Guest reads and edits saved TPC, TNPC and TSTATE with WRPR, reads them back, proves live trap state is unchanged until DONE, then resumes using modified TNPC, CWP and interrupt globals. |
| `phase3_nested_done.bin` | TL1 trap nests at TL2; inner DONE resumes the outer handler at `0x208/0x20c`; outer DONE resumes TL0 at `4/8`. Both frames remain intact and both handler successors are skipped. |
| `phase3_nested_retry.bin` | TL2 handler repairs the outer handler's unaligned JMPL and RETRY resumes at `0x200/0x204`; the corrected jump, delay slot and target execute once before outer DONE returns to TL0. |
| `phase3_state_restore.bin` | DONE restores every CWP 0–7, all four valid global banks, full CCR, ASI and valid PSTATE combinations, including AM=0/1 and privileged/nonprivileged states; resumed guest instructions exercise selected banks/windows. |

Major guest fixtures use paired VMs. The helper steps both VMs, checks
retirement status, and compares serialized ISA state after every instruction
and trap boundary. In the active-frame, modified-context, nested and
delay-slot cases, plugin state is deserialized into the paired VM before and
after DONE/RETRY, then both VMs continue and are compared step by step. This
checks resumed execution against the continuously executed VM. It is plugin
state continuation, not a full VM checkpoint.

## Addressing, TL boundaries, RED and undefined cases

AM=1 traps save low-32-bit interrupted PC/nPC as already qualified in Phase 2.
The Phase 3 return pair retains valid 44-bit saved PCs; instruction fetch
continues to apply the existing AM low-32-bit mask. DONE's TNPC+4 wraps as
unsigned 64-bit arithmetic and the resulting pair is validated before commit.
The return tests cover a high 44-bit AM=1 PC pair, wrap from TNPC
`0xfffffffffffffffc` to nPC `0`, and an ordinary return from TL4 to TL3.

At TL0, privileged DONE/RETRY and trap-stack accesses raise TT `0x10`; the same
instructions without privilege raise TT `0x11` first. Reserved function and
selector encodings do not underflow TL. At TL4 a normal trap can return. A
trap from TL4 enters TL5 RED state at the accepted IIi reset vector. This VM
uses flat low memory and has no reset-vector alias or firmware, so the next
fetch is rejected with a specific RED-state continuation diagnostic and no
partial state mutation. TL5/error-state continuation and WDR remain deferred.

V9 defines DONE/RETRY in a delayed control-transfer slot as undefined. The
current execution state does not track every pending DCTI-slot condition, and
no new architectural flag was added solely for it. If such an instruction is
executed, the emulator applies the same deterministic DONE/RETRY state
transition as elsewhere; this is an emulator policy for undefined input, not
an architectural correctness claim.

## Regression qualification

The current CTest inventory contains 16 registered tests: the 15-test Phase 2
inventory plus `SPARC64PrivilegedTrapReturn`. `test_isa_plugin` remains a
separate executable and is reported separately. Debug and Release all-target
builds are not used as the test gate because the repository's unrelated
`test_bootstrap` target has a MinGW Winsock link failure; the registered test
targets were built directly. The ELFValidation target still has the baseline
unresolved IA-64/loader symbols.

| Current configuration | Focused set | Full CTest | New Phase 3 test |
|---|---:|---:|---:|
| Debug | 8/8 passed | 13/16 passed | Passed |
| Optimized Release (`-UNDEBUG`) | 8/8 passed | 14/16 passed | Passed |

In both full runs the same baseline tests failed: Debug `SyscallTests`
(`dispatcher.IsSyscallInstruction` at line 81) and `DebuggerTests`
(`controlFlow.currentSlot` at line 40); Release `DebuggerTests` (`No active
CPU`). `ELFValidationTests` was not run because its executable remains blocked
by the pre-existing link failure. All other registered tests passed. The new
SPARC64 Phase 3 CTest entry passes in both configurations.

The Release SPARC target explicitly enables assertions with `-UNDEBUG`.
Full-suite failures are compared with the isolated Phase 2 results above so
that pre-existing failures are not attributed to this change.

## Acceptance gates

| Gate | Status | Evidence |
|---|---|---|
| G0 Repository identity and accepted evidence | PASS | Starting SHA/branch/upstream recorded; accepted reports, artifacts and `.phase` preserved |
| G1 Phase 2 qualification reproduced | PASS | Seven focused tests pass in Debug and Release from a clean source snapshot |
| G2 Exact shared baseline reconciled | PASS | 15 CTest entries; `test_isa_plugin` separate; Debug 12/15, Release 13/15 with same failures/ELF block |
| G3 References and IIi profile choices | PASS | V9 manual, errata, IIi manual and pinned supplementary QEMU reference documented |
| G4 Applicable RDPR behavior | PASS | Active-TL TPC/TNPC/TSTATE/TT; live PSTATE/TL/CWP; width, reserved selector, privilege and TL0 tests |
| G5 Applicable WRPR behavior | PASS | TPC/TNPC/TSTATE, both operand forms, XOR, signed simm13, masks, TL0 and no live-state side effects |
| G6 Privileged-opcode exception | PASS | TT `0x11`, priority over TT `0x10`, precise state, non-retirement and guest vector execution |
| G7 Genuine DONE and resumed guest | PASS | Memory-backed handler reads RDPR, executes DONE and resumes original guest |
| G8 Corrected-instruction RETRY | PASS | Guest fixes unaligned JMPL operand; RETRY reexecutes successfully with link/slot/target verified |
| G9 Uncorrected RETRY | PASS | Three bounded repeated JMPL exceptions with no side effect or TL leak |
| G10 DONE after delayed-slot exception | PASS | TPC/TNPC `4/0x20` resumes pending target at `0x20/0x24` exactly once |
| G11 RETRY preserves nonsequential pair | PASS | RETRY restores `4/0x20` and reproduces the slot exception; no successful correction is claimed |
| G12 Guest-modified return frame | PASS | Guest WRPR edits TPC/TNPC/TSTATE; RDPR reads back; DONE applies it |
| G13 Nested return | PASS | Inner DONE and corrected RETRY return TL2 to TL1; outer DONE returns TL1 to TL0 |
| G14 Complete applicable TSTATE and banks | PASS | Eight CWPs, all four valid banks, full CCR, ASI and supported PSTATE bits exercised |
| G15 Privilege/TL0/reserved boundaries | PASS | TT precedence, reserved fields/selectors/functions, TL0 restrictions and safe return validation |
| G16 Addressing/RED/MAXTL disposition | PASS | AM=0/1, high saved address, wrap, TL4 return and explicit unmapped RED limitation tested/documented |
| G17 Serialization and continuation | PASS | Active ordinary/nested frames and edited contexts round-trip immediately before and after returns; restored VM continuation matches the uninterrupted VM |
| G18 Independent VM determinism | PASS | Paired major fixtures compare serialized architectural state at each step |
| G19 Focused Debug/Release tests | PASS | Eight focused entries pass in Debug and optimized Release; Phase 3 guest fixtures also pass when run directly |
| G20 No new shared regression failure | PASS | Current full results retain the same baseline failures/ELF block; the added Phase 3 entry passes in both modes |
| G21 Docs, artifacts, commits and phase tracking | PASS | Report, source, binaries, hashes, disassembly, traces and phase marker committed |

## Limitations and next milestone

This phase does not add broad privileged-register access, arbitrary PSTATE/TL
writes, window counters, MMU/interrupt delivery, memory operations, CALL or
conditional branches, SAVE/RESTORE, full VM checkpoints, firmware, or OS boot.
Valid but unimplemented privileged selectors stop with a diagnostic. RED-state
entry is preserved, but execution at the reset vector is blocked by absent
high-address memory mapping/firmware. Instruction-access and MMU exceptions
remain outside this trap subset.

The next precise milestone is SPARC64-4: implement the minimum CALL and
conditional-branch control-flow semantics needed for ordinary sun4u firmware
paths, preserving the existing PC/nPC and precise trap model. Keep full MMU,
firmware and OS boot as separately gated work.

## Git closeout

The implementation and fixture commit is
`f1d5d39020b2f8586acf7e63354d73f6840f4e8a`. The report and updated
`.phase-sparc64` are committed together as the local phase closeout. The final
local branch is `SPARC64`; relative to the last locally fetched
`origin/SPARC64` ref (`5a1bf76bf0726b939bf2ebcfa167c0bd35e5fc53`), it is two
commits ahead and zero behind. The current remote SHA could not be verified,
so that tracking ref must not be treated as the live GitHub head. The tracked
worktree is clean, and the shared `.phase` file was not modified.

GitHub publication is blocked by the configured SSH authentication returning
`Permission denied (publickey)`. The local commits are complete; no push or
HTTPS fallback was attempted. Owner intervention is needed only to restore or
select an SSH identity that GitHub authorizes before synchronization.
