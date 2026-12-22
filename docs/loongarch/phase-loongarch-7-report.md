# LOONGARCH-7 qualification report

## Scope and Git identity

Starting branch `LOONGARCH64`, HEAD
`c71f937a3240c276f275106bb20cd0995cfae90b`. The starting worktree was clean
and the LOONGARCH-6 marker was accepted. Implementation commit
`9cca535` adds 12 instructions to the previous 84. The documentation closure
commit records the ending identity in Git.

## Instruction behavior

The [Loongson reference manual](https://loongson.github.io/LoongArch-Documentation/LoongArch-Vol1-EN.html)
sections 2.2.3.2, 2.2.3.8 and 2.2.3.9 define the operations. The
[QEMU 8.2.2 decoder](https://github.com/qemu/qemu/blob/v8.2.2/target/loongarch/insns.decode)
and [translator](https://github.com/qemu/qemu/blob/v8.2.2/target/loongarch/insn_trans/trans_bit.c.inc)
provide an independent encoding and boundary check.

| Instructions | Match values in order | Mask |
|---|---|---|
| CLO.W, CLZ.W, CTO.W, CTZ.W | 00001000, 00001400, 00001800, 00001c00 | fffffc00 |
| CLO.D, CLZ.D, CTO.D, CTZ.D | 00002000, 00002400, 00002800, 00002c00 | fffffc00 |
| BSTRINS.W, BSTRPICK.W | 00600000, 00608000 | ffe08000 |
| BSTRINS.D, BSTRPICK.D | 00800000, 00c00000 | ffc00000 |

Counts return the operand width when every inspected bit matches. Word
counts ignore the upper 32 bits. The C++20 counting functions define the
zero-input result. Field bounds are inclusive, with `msb` at bits 20:16
and `lsb` at 14:10 for W or 15:10 for D. Register fields are at 4:0 and
9:5. The word opcode selector occupies bit 15.

Insertion reads the old destination and replaces only the selected field.
Extraction zero-extends the selected field. Both word forms sign-extend the
32-bit intermediate. Doubleword forms retain all unaffected bits or
zero-extend the extracted value. Full-width masks are handled explicitly.
Writes to r0 are discarded by the existing register file.

The manual describes ordered inclusive bounds. QEMU rejects reversed
bounds in its translator. The emulator classifies them as invalid or
unclassified and reports an invalid instruction fault without retiring.
No architectural exception delivery is claimed. Neighboring opcodes remain
outside this phase.

## Independent fixtures and reference tools

GNU Binutils 2.42 assembled 12 opcode probes, 768 register probes, and
5,216 legal field combinations. The generator retains assembly, object files
and disassembly in the selected evidence directory. The committed fixtures
contain the extracted instruction bytes.

| Tool | SHA-256 |
|---|---|
| GNU assembler | `e63587cf7170d78c2f86fac42863040bd3186c79cd7245ce9077347f660d1b9d` |
| GNU objdump | `ea4f19e7cfc36e852ac37381bc613862fe031184ecc44c17d4cd63bc3d8df5a5` |
| GNU ld | `098fe0c195d8af47c1ae3e5f8377daa9951add9b210a23468b317affaa896816` |
| GNU objcopy | `9811ffa924205bd153e092858dd5b018b85fdb3bccd5fd12ec61a48ea8a4e516` |
| GNU nm | `6e40f9b295cf3c5b200c4b6330449e01408aa120c5d67a4f3d287bb4f159b3f8` |
| QEMU 8.2.2 la464 | `4d9991b26e8639483a722168aae687c5743cea7b54373f5b627d80946c0ae596` |
| GDB 15.1 | `0baeb299d3aa39f40ca72c3cb8ae5b15a5bd01f1995583a52cfdd7527bfffe07` |

| Fixture | SHA-256 |
|---|---|
| ops | `7a06ba6f4164dc4eaf22f6fa5f1f095cabf87d47a2e58dd9924dcc5a7cebce11` |
| registers | `be525b2eb16e5f2e2c9b30f214422fc912829b1295a279ad5cefa9bed59be665` |
| bounds | `8626a3a89835a8dc3693cbbc02cd89f5a8ad66758684959166d871f51d0a0cb2` |
| probe | `560d766cd5a0256a8f60f5581422c0489f924dba4fe6904f3af640b89e699824` |
| workload | `f4a8da0760640f412a800f94de672790d3fdd25665ced77389edc1b96683bcc1` |

The tool verification and reproduction scripts are in
`tests/fixtures/loongarch64`. Set `TOOL_ROOT` to the extracted reference
tool root, run `build-bit-fixtures.sh` with a new output directory, then
run `run-bit-reference.sh` against that directory. The generator writes
the committed binary fixtures. Compare each configuration with
`compare-bit-reference.py`.

## Execution and replay

The bit-by-bit oracle covers exhaustive 16-bit input patterns, single-bit
and run boundaries, all legal field positions, six source/destination
patterns, aliases and r0. It also runs 24,576 deterministic full-width cases
with xorshift64 seed `0x6a09e667f3bcc909`. Every step checks the full register
file and retirement. Sentinel memory and invalid-bound fault behavior are
checked separately.

The freestanding workload stops at the host-observed `bit_done` boundary.
It counts bitmap bits, extracts and updates packed fields, performs an
aliased insertion, stores results and takes both branch outcomes. Both
placements, `0x10000` and `0x20000`, retire 113 instructions and yield
checksum `0x85ea`. The independent Python model yields the same checksum.

QEMU supplies 160 probe boundaries and 113 boundaries per placement.
Comparisons cover instruction words, all GPRs, PC, store bytes, initial
and final memory and state. The total is 386 boundaries per configuration.
The workload replays at 29 in-memory points, including count and field
operations, destination aliasing, stores and both branch outcomes. Two
new disk checkpoints and a LOONGARCH-6 disk checkpoint also replay.
Checkpoint formats remain unchanged.

## Build and regression qualification

MinGW GNU C++ 15.2.0 builds use C++20, `-O0 -g` for Debug and `-O3` for
Release. Test harnesses use `-UNDEBUG`, with `-Wall -Wextra -Wpedantic`.
The production backend, ISA registry and checkpoint source were compiled
afresh in both configurations. Each build reused 56 clean LOONGARCH-3
objects after checking their SHA-256 and current Git source blob identity.
The remaining three objects were rebuilt. The object manifests and commands
are retained with the build logs.

The six earlier LA64 suites and the new suite ran in both configurations.
The previous 7,534,674 checks were preserved. The new suite adds 2,377,530
checks, giving 9,912,204 per configuration. The new suite includes 1,147,072
exhaustive cases and 24,576 randomized cases.

Both full CTest runs passed 17 of 19 tests. SyscallTests and DebuggerTests
failed at the existing IA-64 assertions
`dispatcher.IsSyscallInstruction(syscallBreak)` and
`controlFlow.currentSlot == 1`. The accepted LOONGARCH-6 binaries reproduced
both failures in both configurations. No failures were suppressed.

The LA64 suites and VM checkpoint harness were rebuilt against the new
backend. Six other full-system test harnesses were relinked against the
same objects. Five further test harnesses were compiled with assertions
enabled and linked against the same objects for the final CTest runs.
Earlier CTest runs reused the five corresponding accepted binaries. The
standalone test rebuild emitted existing unused-parameter and unused-function
warnings in unmodified files. The modified production and test sources
compiled without warnings.

An intermediate CTest rerun also failed the control-flow suite because its
evidence directory had been moved during archival. The directory was
recreated and both configurations were rerun successfully with the two
documented baseline failures. The intermediate logs remain in the evidence
archive.

## Acceptance gates

| Gate | Result and evidence |
|---|---|
| A | PASS — LOONGARCH-1 through -6 suites rerun in both configurations |
| B | PASS — 12 GNU opcode probes, 768 register probes and 5,216 legal field encodings |
| C | PASS — leading counts, width boundaries and bit-by-bit oracle |
| D | PASS — trailing counts, width boundaries and bit-by-bit oracle |
| E | PASS — word insertion and extraction, including sign extension |
| F | PASS — doubleword insertion and extraction, including full-width fields |
| G | PASS — aliases, r0, reversed bounds and neighboring opcodes |
| H | PASS — 113 retirements and checksum `0x85ea` at both placements |
| I | PASS — 386 matching QEMU boundaries per configuration, zero differences |
| J | PASS — 29 snapshot points, two new disk replays and historical disk replay |
| K | PASS — Debug and Release, 17/19 CTests each with two reproduced baseline failures |
| L | PASS — fixture identities, build provenance, local commits and Git integrity recorded |

## Evidence and limits

Evidence is retained under
`E:/CodexArtifacts/guideXOS_Hypervisor/phase-loongarch7-c71f937-20261222`.
It includes GNU assembly, objects, disassembly, ELF files, QEMU and VM traces,
memory images, checkpoints, build manifests and regression logs. The first
CTest runs and their evidence are preserved separately from the final runs.
Reference tools match the recorded LOONGARCH-6 identities.

Privileged execution, architectural exception delivery, MMU/TLB, atomics,
floating point, vectors, devices, SMP, ELF loading and operating-system boot
remain outside this profile. The naturally aligned ordinary-RAM policy is
unchanged.

Recommend LOONGARCH-8 qualify EXT.W.B, EXT.W.H and BYTEPICK.W/D with
independent encodings, semantic tests and QEMU replay. REVB, REVH and BITREV
remain available for a later phase.

**Outcome A — LOONGARCH-7_ACCEPTED.** The closure commit and publication
result are recorded in the Git closure evidence.
