# AARCH64-25R1 — Minimum architectural debug profile

**Outcome: AARCH64_DEBUG_ARCHITECTURE_SCOPE_BLOCKED**

The Armv8.0 debug baseline requires working breakpoint, watchpoint, software-step,
communication and OS-lock behavior. The hosted CPU has no such state or execution
hooks. This phase establishes the implementation plan and reproduces the frontier.
No guest debug support was added. AARCH64-25 remains open.

## Baseline and evidence

The checkout is `D:\dev\guideXOSHypervisor_AARCH64`, on `AARCH64` at
`38bef75f89a778f49e0d4c8fde93b372aa176ff8`. The clean worktree is one
commit ahead and zero behind `origin/AARCH64`, with origin
`git@github.com:guideX/guideXOS-Hypervisor.git`. These counts use the local
tracking ref. The worktree list contains this checkout only. The previous
[conflict report](AARCH64_25_MDSCR_LINUX.md) and
[24R1 closure](AARCH64_24R1_UNDEFINED_EXCEPTION_CLOSURE.md) remain intact.
The architecture marker stays at 24 complete, 25 next. The root IA-64 marker
is unchanged.

Evidence lives under `E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25R1`.
The kernel is Debian 6.12.115-2, 37,730,816 bytes, SHA-256
`5DA0930FB7A9D7F4E020FDD90AF4BF51769509795693B1773A6598BE748E5A2E`.
The package hash is
`9DAD85F0DC4861FCADE208D22ABDA477A7F3DD9417F9DD3E94BC1285562611CD`.
The generated DTB hash is
`B57D96EBB26571A2844F2E25489A28106D65104090D55B2A4816AF20BD910EBA`.
The historical 134,220,186-byte checkpoint hash is
`7A9A19C49BE4EA19DBB03D3504EA372DB2901AB668AB28079AB8CC48A510157C`.
No historical files were modified or copied. Entry remains 128 MiB at zero,
PC zero, DTB at 0x06000000, EL1h, PSTATE 0x3C5, MMU off, DAIF masked,
X0=DTB and X1–X3 zero.

Two production cold runs stopped on attempt 53,953 after 53,952 retirements.
PC=0x1D2393C, word=0xD5100241, X1=0x1000, EL1, PSTATE=0x3C5,
SP_EL1=0x24F6000, X30=0x1D23158. ELR_EL1=0x1D23150,
SPSR_EL1=0x3C5, ESR_EL1=FAR_EL1=0. Timer=53,952, GIC
pending/active/enabled=0/0/0, IRQ low, UART output and queues empty.
RAM FNV-1a64=0x3BCBD55F6CFE6FE5. PFR0=0x01FF0011 and PFR1=0;
DFR0, DFR1 and MDSCR are unmodeled. The decoder returns an unclassified
invalid instruction with host UnsupportedFeature for MDSCR. It does not
retire. Both trace hashes are
`6C445C1170E547ACE304880D58639B2D85F3018BB85B37B975126D386306E73E`.
Independent restoration of the original v3 checkpoint at PC=0x36A54,
timer=32, produced 53,920 further retirements and 53,921 attempts to the
same frontier and RAM fingerprint. Its trace hash is
`C21B90C285FDE809A16F4CA2A9B4BE93E1DA06436460605DFFB0C6E79C70DD30`.

## Binary path

The following words come from the verified Image at physical-zero offsets.
The production decoder was run independently on each word by the external
decode-audit utility. Execution stops before the first unimplemented write.
The successor sequence is a static fall-through analysis conditional on a
successful MDSCR implementation.

| PC | Word | Instruction | Current decoder |
|---|---|---|---|
| 1D23934 | D518105F | MSR CPACR_EL1, XZR | valid |
| 1D23938 | D2820001 | MOVZ X1, #0x1000 | valid |
| 1D2393C | D5100241 | MSR MDSCR_EL1, X1 | invalid, UnsupportedFeature |
| 1D23940 | D5380501 | MRS X1, ID_AA64DFR0_EL1 | valid MRS, execution unsupported |
| 1D23944 | D3482C21 | UBFX X1, X1, #8, #4 | valid UBFM |
| 1D23948 | F100003F | CMP X1, #0 | valid |
| 1D2394C | FA4F1824 | CCMP X1, #15, #4, NE | valid |
| 1D23950 | 54000040 | B.EQ 0x1D23958 | valid |
| 1D23954 | D51B9E1F | MSR PMUSERENR_EL0, XZR | valid MRS/MSR form |
| 1D23958 | D5380401 | MRS X1, ID_AA64PFR0_EL1 | valid |
| 1D2395C | D36CBC21 | UBFX X1, X1, #44, #4 | valid |
| 1D23960 | B4000041 | CBZ X1, 0x1D23968 | valid |
| 1D23964 | D51BD27F | MSR AMUSERENR_EL0, XZR | valid MRS/MSR form |

DFR0.PMUVer is extracted at bits 11:8. Zero or 15 skips the PMUSERENR
write. With the proposed absent-PMU field, the branch is taken. PFR0.AMU
is then tested and zero skips AMUSERENR. The Linux v6.12.115
[`proc.S`](https://raw.githubusercontent.com/gregkh/linux/v6.12.115/arch/arm64/mm/proc.S)
and [assembler macros](https://raw.githubusercontent.com/gregkh/linux/v6.12.115/arch/arm64/include/asm/assembler.h)
agree with the binary. No instruction beyond MDSCR was retired in this run.

## Architecture decision

The source explicitly names the selected profile Armv8.0 in
`include/aarch64/AArch64Cpu.h`. Platform profile 1 has AArch64 EL0/EL1,
no EL2/EL3, GICv3 interface, 4 KiB stage-1 MMU subset and no FP/SIMD,
SVE or SME. The ID and MMU subsets do not establish full Armv8.0 conformance.
The existing identity has no DFR readback. Treat Armv8.0 as the intended
baseline for this design and audit the remaining CPU feature claims before
any full architectural acceptance.

Candidate A is the Armv8.0 debug architecture with two breakpoint and two
watchpoint units, one context-aware breakpoint, OS Lock and Double Lock.
Candidate B can omit optional trace, PMU, profiling and later debug extensions,
but cannot reduce the baseline comparator counts to zero or one. Candidate C,
host-only debug, has no legal DebugVer encoding for absent debug. It cannot
represent a conforming Armv8.0 guest. Candidate A is a design target only.
No feature register value is exposed by the current implementation.

### DFR field contract

| Field | Permitted baseline / relevant encoding | Target | Dependency, effect and qualification |
|---|---|---:|---|
| DebugVer [3:0] | 6 for v8.0, 7 adds VHE, 8/9/A/B identify later debug revisions subject to architecture restrictions, other values reserved | 6 | Full v8.0 debug behavior, read through MRS and independently check |
| TraceVer [7:4] | 0 absent, 1 present | 0 | No trace register interface, absent-feature access tests |
| PMUVer [11:8] | 0 absent, 1 or 4 and later defined versions present, 15 implementation-defined | 0 | No PMU, Linux skips PMUSERENR |
| BRPs [15:12] | 1..15 count minus one, 0 reserved | 1 | Two DBGBVR/BCR pairs, address/context matches |
| WRPs [23:20] | 1..15 count minus one, 0 reserved | 1 | Two DBGWVR/WCR pairs, memory matches |
| CTX_CMPs [31:28] | count minus one, at most BRPs | 0 | One context-aware breakpoint, including context matching/linking |
| DoubleLock [39:36] | 0 present, 15 absent, v8.0 requires 0 | 0 | OSDLR and OS lock interaction |
| Remaining extension fields | zero for absent SEBEP, SPE, PMU extensions, trace buffer/filter, BRBE, MTPMU and later extensions, check revision-specific rules | 0 | No extension state, independently decode fields |

For this design the candidate DFR0 is `0x0000000000101006`.
DFR1 is `0x0000000000000000` for the baseline fields, with zero
BRPs/WRPs/CTX_CMPs in DFR1 selecting the DFR0 counts and absent extensions
zero. These are proposed values conditional on implementing the contract.
DFR0/DFR1 are read-only, with EL0 access following the selected IDST
contract. Audit IDST and the full feature identification contract before
exposing either value. DFR1 is not a second independent count in this profile.

## Register and execution dependencies

| Interface | Baseline contract | Current status |
|---|---|---|
| MDSCR_EL1 | EL1 read/write, EL0 UNDEFINED, SS[0], ERR[6], TDCC[12], KDE[13], HDE[14], MDE[15], debug-state save/restore fields | absent |
| DBGBVR/BCR 0–1 | Mutable address/control, one context-capable comparator, enable, privilege, byte selection, linking and context controls | absent |
| DBGWVR/WCR 0–1 | Mutable address/control, byte selection, load/store, privilege, linking and enable | absent |
| OSLAR, OSLSR | Mutable lock via OSLAR bit 0, OSLSR OSLM=10 and OSLK status, locked on cold reset | absent |
| OSDLR | Double Lock present for v8.0, cold/warm and powerdown interactions with DBGPRCR | absent |
| DBGCLAIMSET/CLR | Eight mandatory claim tag bits, set/clear by writing ones. CLR reads current bits, SET reads implemented tags | absent |
| DBGAUTHSTATUS | Read-only implementation-defined authentication status, consistent with enabled debug domains | absent |
| DBGPRCR | Audit powerdown behavior and feature-dependent CORENPDRQ alongside Double Lock | absent |
| MDCCSR | Read-only RXfull[30], TXfull[29], views of debug communication state | absent |
| DBGDTR | Half-duplex transfer, reads consume RX, writes update TX and full state | absent |
| DBGDTRRX / DBGDTRTX | Same encoding with direction selecting receive read or transmit write, full/empty semantics | absent |
| DFR0/DFR1 | Read-only identification with truthful resource counts | absent |
| ESR/ELR/SPSR/FAR/VBAR | Existing synchronous entry, ERET and banks, debug syndromes, FAR and priority need extension | partial |

MDSCR TDCC=1 traps eligible EL0 MDCCSR accesses and, outside Debug state,
DTR accesses to EL1 with EC=0x18 and instruction-specific ISS. EL1 accesses
do not trap via TDCC. TDCC=0 permits the architectural DCC operation, including
full/empty status and UNKNOWN cases. No host transport is assumed. Preserve
the data and status model without inventing an external debugger. DTR accesses
must not change state on a trap. MDSCR MDE and KDE gate comparator events;
SS and saved PSTATE.SS govern software step. PSTATE.D, privilege, OS lock,
debug authentication and debug state affect eligibility. Reserved and
RAZ/WI fields require their specified behavior. OS-lock-dependent save/restore
fields cannot be treated as arbitrary writable bits.

### MDSCR and DCC access audit

| Bits | Field | Armv8.0 treatment and test |
|---|---|---|
| 0 | SS | Software-step control, test ERET, retirement and next exception |
| 5:1, 11:7 | Reserved | RES0, check readback |
| 6 | ERR | EDSCR save/restore, write permitted with OS lock set |
| 12 | TDCC | EL0 DCC trap, test both values and all access directions |
| 13 | KDE | Same-debug-EL exception enable, test with PSTATE.D |
| 14 | HDE | EDSCR save/restore conditional on OS lock |
| 15 | MDE | Enables breakpoint/watchpoint events |
| 18:16 | RAZ/WI | Read zero and ignore writes |
| 19 | SC2 | Absent extension in baseline, RES0 |
| 20, 25:24, 28 | Reserved | RES0 |
| 21, 23:22, 26, 27, 29, 30 | TDA, INTdis, TXU, RXO, TXfull, RXfull | EDSCR save/restore fields, obey individual OS lock rules and DCC state |
| 31 and above | Extension fields | Absent in this baseline, check each field's feature condition |

MDSCR uses key (2,0,0,2,2). An MSR with XZR supplies zero and an MRS
to XZR discards the result. Its reset values for several controls are UNKNOWN.
choose a documented deterministic permitted reset. MDCCSR uses
(2,3,0,1,0), DBGDTR uses (2,3,0,4,0), and RX-read/TX-write use
(2,3,0,5,0). MDCCSR is read-only. For an EL0 TDCC trap, construct
ISS from Op0[21:20], Op2[19:17], Op1[16:14], CRn[13:10],
Rt[9:5], CRm[4:1] and direction[0]. Read is 1, write is 0.
The existing `systemRegisterSyndrome` helper uses the opposite direction
bit, so qualify and correct it with independent syndrome fixtures before
using it for DCC traps. Check existing trap callers for impact.

Breakpoint exceptions use EC 0x30/0x31 for lower/current EL, software
step 0x32/0x33, watchpoints 0x34/0x35. BRK uses EC 0x3C in AArch64;
the current BRK implementation selects 0x3D at EL1, which requires a
separate correction and regression test. Exception entry must preserve the
appropriate return address, saved PSTATE, syndrome, vector and FAR where
defined. Qualify exception priority using the Arm pseudocode, including
instruction fetch/translation, access faults and watchpoints. Faulting memory
operations must not commit forbidden RAM or MMIO effects. Software step
requires retirement and exception-return integration.
For self-hosted events, clear OS Lock and Double Lock, and apply the
appropriate KDE and PSTATE.D conditions. BRK is always enabled.

## Feasibility and staged plan

The decoder currently accepts MRS/MSR op0=3 and rejects op0=2, which covers
MDSCR and DCC. The system-register execution table lacks all debug registers.
The CPU has no comparator state, memory watchpoint hooks, debug step state,
OS lock or DCC state. The existing synchronous exception helper handles
EL0/EL1 vectors and ERET, but its PSTATE mask and exception selection need
debug-specific qualification. The CPU checkpoint is v3/400 bytes. The execution
envelope pins both version and size. Device and platform snapshot coordination
wrap that envelope.

The required work spans fetch, every memory path, exception priority, stepping,
register access and snapshot schema. This is a substantial subsystem. No
MDSCR-only handler or feature-ID readback was added. The following bounded
subphases are proposed, with the first safe milestone limited to state and
register contracts behind an incomplete-profile gate.

1. **25R2 — state and register contracts.** Define reset policy, access
   pseudocode, masks and OS lock/Double Lock state. Decode exact op0=2 keys
   without treating unrelated SYS encodings as registers. Build independent
   encoding, privilege, XZR, reset and readback tests. Keep the profile
   unadvertised until all behavior is integrated.
2. **25R3 — instruction debug.** Implement address/context comparator types,
   privilege and linking, effective MDSCR controls and software step.
   Hook instruction fetch and retirement. Qualify matching, nonmatching,
   priority, EL0/EL1, handler and ERET, and BRK syndrome.
3. **25R4 — data debug.** Apply address, byte mask, read/write and privilege
   checks to all architectural memory accesses, including pairs, exclusives,
   atomics and MMIO. Establish translation and fault priority and prevent
   disallowed side effects. Test FAR, WnR, multiple comparators and recovery.
4. **25R5 — DCC and integration.** Model architectural transfer/full state and
   TDCC traps, instruction-specific ISS and direction. Test TDCC clear/set,
   EL0 and EL1, no side effects on traps, MDSCR masks and synchronization.
   Expose DFR values only after the entire advertised contract works.
5. **25R6 — persistence and acceptance.** Add a versioned CPU record and
   update envelope size/version checks and limits. Serialize comparator,
   lock, DCC, step and effective control state. Define deterministic migration
   from v3 with a documented legacy debug reset state, preserving old bytes.
   Test pre/post trap, enabled/disabled TDCC, configured comparators and
   independent restores. Run a real guest handler/ERET program, both cold
   Linux runs and the historical replay, compare traces and device state,
   and run the full selected regression gate. Advance the marker only on
   full acceptance.

Risks include previously masked debug events, altered exception priority,
translation aliases, MMIO side effects, legacy snapshot initialization and
Linux branching on PMUVer. Preserve the current frontier until the complete
profile is qualified. No new Linux retirement, debug trap, comparator,
integrated guest or new-state snapshot result is claimed.

## References

- [Arm A-profile Architecture Reference Manual](https://developer.arm.com/documentation/ddi0487/latest)
- [Arm AArch64 self-hosted debug guide](https://documentation-service.arm.com/static/6811efe0bcc5b641dc74898a)
- [DFR0 register definitions](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-id_aa64dfr0_el1.html)
- [DFR1 register definitions](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-id_aa64dfr1_el1.html)
- [MDSCR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-mdscr_el1.html),
  [MDCCSR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-mdccsr_el0.html),
  [DTR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-dbgdtr_el0.html)
- [OSLSR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-oslsr_el1.html),
  [OSLAR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-oslar_el1.html),
  [OSDLR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-osdlr_el1.html)
- [ESR](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-esr_el1.html),
  [breakpoint control](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-dbgbcrn_el1.html),
  [watchpoint control](https://www.df.lth.se/~getz/ARM/SysReg/AArch64-dbgwcrn_el1.html)

## Qualification record

Release build using CMake, Ninja and GNU 15.2.0. Commands use the evidence
directory `E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-25R1` as
`$o`. The historical checkpoint is
`E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-16\linux-run-64\snapshots\linux-live.snapshot`.

```powershell
cmake -S . -B "$o\build" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$o\build" --target test_aarch64_linux_boot -j 6
& "$o\build\bin\test_aarch64_linux_boot.exe" --frontier-no-snapshot 'E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-14\Image' "$o\linux-baseline" 131072
& "$o\build\bin\test_aarch64_linux_boot.exe" --resume 'E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-14\Image' 'E:\CodexArtifacts\guideXOS_Hypervisor\phase-AARCH64-16\linux-run-64\snapshots\linux-live.snapshot' "$o\linux-checkpoint" 131072
cmake --build "$o\build" --target @targets -j 6
ctest --test-dir "$o\build" --output-on-failure -R $regex
git diff --check
```

The selected targets and CTest output are recorded in the evidence directory.
The clean Release build succeeded. All 28 selected CTest suites passed,
with zero failures or skips. The checkpoint trace matches the cold trace
after the first 32 records across all 53,921 remaining records. Both cold
trace hashes and the checkpoint trace hash match the previous phase.
The generated DTB, Image, package and historical checkpoint hashes were
recomputed. The independent checkpoint restore passed.
The baseline CPU record remains version 3 and 400 bytes. No new debug-state
snapshot, guest trap or comparator test was attempted because the profile
remains unimplemented.
Shared non-AArch64 code emits existing compiler warnings during the clean
build. No AArch64 source was changed. The build log records warnings.
The documentation commit is recorded in `final-git-state.txt` alongside
the evidence hashes. No push, QEMU or QAC was used.
