# LOONGARCH-8 qualification report

## Outcome and repository identity

**LOONGARCH-8_PARTIAL.** The four instruction implementations and focused
Debug/Release qualification pass. Independent GNU assembly and QEMU runtime
agreement, plus the requested fresh LOONGARCH-1 through LOONGARCH-7 and full
regression reruns, remain open gates.

The repository was on branch `LOONGARCH64` at
`d7cf04f66c7e65ea9ed85d46222dacd8d74fbb4f`, with a clean worktree. That HEAD
matched `origin/LOONGARCH64` (0 commits ahead and 0 behind), rather than the
two-commits-ahead state described in the request. Implementation, tests and
fixtures are committed locally as `447dc8f1d3b88e121d20e799042d88c0db3e0e2a`.
The existing marker and LOONGARCH-7 accepted report were retained. The marker
remains at `LOONGARCH-7_ACCEPTED`; this partial result does not advance it.

## Instructions and semantic decisions

The [LoongArch Reference Manual, Volume 1](https://loongson.github.io/LoongArch-Documentation/LoongArch-Vol1-EN.html)
sections 2.2.3.1 and 2.2.3.3 define the extension and byte selection
operations. The [QEMU 8.2.2 instruction decoder](https://github.com/qemu/qemu/blob/v8.2.2/target/loongarch/insns.decode)
and [translator](https://github.com/qemu/qemu/blob/v8.2.2/target/loongarch/insn_trans/trans_bit.c.inc)
were inspected for independent encoding and operation-order checks.

| Instruction | Match value | Mask | Operand fields |
|---|---:|---:|---|
| EXT.W.H | `0x00005800` | `0xfffffc00` | `rd[4:0]`, `rj[9:5]` |
| EXT.W.B | `0x00005c00` | `0xfffffc00` | `rd[4:0]`, `rj[9:5]` |
| BYTEPICK.W | `0x00080000` | `0xfffe0000` | selector `[16:15]`, `rk[14:10]`, `rj[9:5]`, `rd[4:0]` |
| BYTEPICK.D | `0x000c0000` | `0xfffc0000` | selector `[17:15]`, `rk[14:10]`, `rj[9:5]`, `rd[4:0]` |

EXT.W.B and EXT.W.H take the low 8 or 16 bits of `rj` and sign-extend them
to the 64-bit result. BYTEPICK.W forms a byte sequence from the low 32 bits
of `rk`, followed by the low 32 bits of `rj`; BYTEPICK.D uses all 64 bits
of `rk`, followed by all 64 bits of `rj`. The selector takes the requested
width of bytes from the most-significant end of that sequence. BYTEPICK.W
sign-extends the selected 32-bit word; BYTEPICK.D returns all 64 selected
bits. Selector values 0–3 and 0–7 are all legal, so these encodings have no
reserved selector values. Unsigned shifts stay below the operand width, and
selector zero is handled without a width-sized shift.

The decoder and disassembler expose every register and selector field. The
production LA64 execution path implements the four operations without
changing checkpoint formats or existing architectural state layout.

## Focused qualification and workload

The byte-array oracle tests every EXT.W.B source byte and every EXT.W.H
source halfword, including positive and negative boundaries with varying
upper source bits. BYTEPICK tests use distinct source bytes, zero and all-one
values, alternating patterns, sign boundaries, every selector, r0, all
register fields, each pair of register aliases, and the all-three-register
alias. Invalid adjacent encodings fault without retiring, advancing PC or
changing GPRs. The fixed xorshift seed is
`0x8f3f73b5cf1c9ade`; each configuration reports 16,384 randomized cases
within **2,871,603 total checks**.

The production workload parses the byte sequence
`80 80 00 80 7f ff 01 55`, executes both extension instructions and both
byte-pick widths, combines the values into a checksum, stores and reloads it,
and branches using the computed values. The independent Python byte-array
model and the production VM agree:

| Placement | Retired | Final PC | Checksum |
|---:|---:|---:|---:|
| `0x10000` | 14 | `0x1003c` | `0x805501fffeff8100` |
| `0x20000` | 14 | `0x2003c` | `0x805501fffeff8100` |

The production VM captured all registers, PCs, instruction words,
disassembly and store bytes at each boundary. It passed snapshot replay at
15 boundaries, two disk-backed replays (after the dependent store and at a
boundary before the computed branch sequence), and historical LOONGARCH-7
disk checkpoint restore and continuation. The archived checkpoint restores at `PC=0x1007c`, 112 retired
instructions, and `r7=0x85ea`; one step reaches the archived final state at
`PC=0x10080`, 113 retired instructions. The checkpoint format was unchanged.

## Debug, Release and prior-phase evidence

MinGW GNU C++ 15.2.0 and Ninja built the new test target independently in
Debug and Release. `LoongArch64SignBytepickQualification` passed 1/1 in each
configuration. The modified LA64 implementation and test source compiled
without warnings. Release output contained existing warnings in unmodified
IA-64 and common sources.

The accepted LOONGARCH-7 report and evidence were reviewed. They record 96
qualified instructions before this phase, 9,912,204 checks per configuration,
a fresh LOONGARCH-7 bit suite with 2,377,530 checks per configuration, and
17/19 CTests with two authenticated IA-64 baseline failures. The failures are
`SyscallTests` at `dispatcher.IsSyscallInstruction(syscallBreak)` and
`DebuggerTests` at `controlFlow.currentSlot == 1`. Those older suites and
cross-architecture regressions were not reexecuted in this run; therefore the
9,912,204 aggregate was not freshly reconciled. The four new
instructions are implemented and pass the new focused suite, but the accepted
inventory remains 96 until all LOONGARCH-8 gates pass.

## Independent reference artifacts and open gates

Fixture source and reproduction scripts were added under
`tests/fixtures/loongarch64`: exhaustive register/selector assembly
generation, QEMU workload wrappers, a linker script that places writable
data at the workload’s `pcaddi` target, and an independently computed Python
expected result. Shell and Python syntax checks passed. The production VM
workload bytes and disassembly are retained in the evidence directory.

The authenticated GNU assembler, objdump, QEMU and GDB executables were not
available on PATH or under `C:\mingw64\bin`, so no GNU-produced LOONGARCH-8
machine-code fixture or QEMU/GDB run was produced. The prior fixture verifier
records these expected SHA-256 identities, but they were not rehashed in this
run:

| Tool | Recorded SHA-256 |
|---|---|
| GNU assembler | `e63587cf7170d78c2f86fac42863040bd3186c79cd7245ce9077347f660d1b9d` |
| GNU objdump | `ea4f19e7cfc36e852ac37381bc613862fe031184ecc44c17d4cd63bc3d8df5a5` |
| GNU linker | `098fe0c195d8af47c1ae3e5f8377daa9951add9b210a23468b317affaa896816` |
| GNU objcopy | `9811ffa924205bd153e092858dd5b018b85fdb3bccd5fd12ec61a48ea8a4e516` |
| GNU nm | `6e40f9b295cf3c5b200c4b6330449e01408aa120c5d67a4f3d287bb4f159b3f8` |
| QEMU 8.2.2 la464 | `4d9991b26e8639483a722168aae687c5743cea7b54373f5b627d80946c0ae596` |
| GDB 15.1 | `0baeb299d3aa39f40ca72c3cb8ae5b15a5bd01f1995583a52cfdd7527bfffe07` |

QEMU boundaries and mismatch counts are **not available**. The manual and
QEMU source inspection support the implementation decisions, but do not
replace assembled byte verification or runtime comparison.

| Gate | Result |
|---|---|
| A — Previous-phase preservation | PASS — accepted marker and archived evidence retained |
| B — Independent encoding and decoder verification | PARTIAL — manual/QEMU source reviewed; GNU assembly unavailable |
| C — EXT.W.B semantics | PASS — exhaustive byte values, aliases, boundaries and r0 |
| D — EXT.W.H semantics | PASS — exhaustive halfword values, aliases, boundaries and r0 |
| E — BYTEPICK.W semantics | PASS — all selectors, byte oracle and word sign extension |
| F — BYTEPICK.D semantics | PASS — all selectors and byte oracle |
| G — Boundaries, aliases, r0 and invalid encodings | PASS — focused Debug/Release suite |
| H — Production workload at two placements | PASS — 14 retirements and matching checksum at each placement |
| I — Independent QEMU agreement | PENDING — QEMU/GDB unavailable; no reference boundaries recorded |
| J — Checkpoint and disk replay | PASS — 15 snapshot boundaries, two new disk replays, historical continuation |
| K — Debug/Release and regression qualification | PARTIAL — new suite passed in both; prior/full regressions not rerun |
| L — Documentation and repository integrity | PASS — report committed locally; `git fsck --full` exited 0 with dangling objects only; clean worktree verified |

## Evidence and next scope

Fresh logs and workload artifacts are under
`E:/CodexArtifacts/guideXOS_Hypervisor/phase-loongarch8-d7cf04f-20261224`.
They include independent Debug and Release builds, CTest logs, final state
and per-instruction traces, the 60-byte workload image, two disk checkpoints
per build, and the reference fixture sources. Existing LOONGARCH-7 evidence
was left in its original phase directory.

Before accepting LOONGARCH-8, provide the authenticated reference tool root,
generate and inspect GNU machine-code/disassembly fixtures, compare QEMU and
production workload states at every boundary, and rerun LOONGARCH-1 through
LOONGARCH-7 plus applicable CTest and cross-architecture regressions in both
configurations. Then reconcile the baseline aggregate and update the marker.

For LOONGARCH-9, after closing those gates, a focused byte-order and bit
reversal phase covering REVB, REVH and BITREV variants would build naturally
on the byte-oracle and independent-reference infrastructure from this phase.
